"""Data files: schemas on disk, separation of synthetic from observed data, reproducibility."""

from __future__ import annotations

import csv
import subprocess
import sys

import pandas as pd
import pytest

from shedwatch_analysis import io, schema

PROJECT_START = pd.Timestamp("2024-12-01T00:00:00Z")
PROJECT_END = pd.Timestamp("2026-07-01T00:00:00Z")  # monitoring ended 30 June 2026

# Headline figures of the field deployment (README, results table; tables in data/field/).
REPORTED_INTERRUPTIONS = 483
REPORTED_SAGS = 1106

OBSERVED_TABLES = {
    "loggers.csv": schema.LOGGER_COLUMNS,
    "events/outages.csv": schema.OUTAGE_COLUMNS,
    "events/outage_details.csv": schema.OUTAGE_DETAIL_COLUMNS,
    "events/sags.csv": schema.SAG_COLUMNS,
    "events/downtime.csv": schema.DOWNTIME_COLUMNS,
    "schedules/schedules.csv": schema.SCHEDULE_COLUMNS,
}

SYNTHETIC_TABLES = {
    "loggers.csv": schema.LOGGER_COLUMNS,
    "outages.csv": schema.OUTAGE_COLUMNS,
    "outage_details.csv": schema.OUTAGE_DETAIL_COLUMNS,
    "sags.csv": schema.SAG_COLUMNS,
    "downtime.csv": schema.DOWNTIME_COLUMNS,
    "schedules.csv": schema.SCHEDULE_COLUMNS,
    "example_events.csv": schema.FIRMWARE_EVENT_COLUMNS,
    "example_status.csv": schema.FIRMWARE_STATUS_COLUMNS,
    "truth_feeder_interruptions.csv": ["feeder_id", "start_timestamp", "end_timestamp", "duration_seconds", "origin"],
}


def header(path) -> list[str]:
    with open(path, newline="", encoding="utf-8") as f:
        return next(csv.reader(f))


@pytest.mark.parametrize("name, columns", OBSERVED_TABLES.items())
def test_observed_table_headers(repo_root, name, columns):
    assert header(repo_root / "data" / name) == columns


@pytest.mark.parametrize("name, columns", SYNTHETIC_TABLES.items())
def test_synthetic_table_headers(repo_root, name, columns):
    assert header(repo_root / "data" / "synthetic" / name) == columns


@pytest.mark.parametrize("name", OBSERVED_TABLES)
def test_observed_tables_contain_no_synthetic_records(repo_root, name):
    df = pd.read_csv(repo_root / "data" / name, dtype=str, keep_default_na=False)
    for col in ("logger_id", "feeder_id", "event_id", "schedule_id"):
        if col in df.columns:
            assert not df[col].str.startswith(schema.SYNTHETIC_PREFIX).any(), f"{name}:{col}"
    if "data_quality_flag" in df.columns:
        assert not df["data_quality_flag"].map(lambda f: "SYNTHETIC" in schema.quality_tokens(f)).any()


def test_synthetic_identifiers_are_prefixed(repo_root):
    for name in SYNTHETIC_TABLES:
        df = pd.read_csv(repo_root / "data" / "synthetic" / name, dtype=str, keep_default_na=False)
        for col in ("logger_id", "feeder_id", "event_id", "schedule_id"):
            if col in df.columns:
                assert df[col].str.startswith(schema.SYNTHETIC_PREFIX).all(), f"{name}:{col}"


def test_every_curated_synthetic_record_is_flagged(synthetic):
    for table in (synthetic.outages, synthetic.sags, synthetic.downtime):
        assert table["data_quality_flag"].map(lambda f: "SYNTHETIC" in schema.quality_tokens(f)).all()
    assert synthetic.schedules["source"].str.contains("SYNTHETIC").all()


def test_synthetic_dates_lie_outside_the_project_period(synthetic, repo_root):
    stamps = pd.concat([
        synthetic.loggers["installation_date"], synthetic.loggers["removal_date"],
        synthetic.outages["start_timestamp"], synthetic.sags["start_timestamp"],
        synthetic.downtime["start_timestamp"],
    ]).dropna()
    assert (stamps.dt.year == 2030).all()
    assert ((stamps < PROJECT_START) | (stamps >= PROJECT_END)).all()


def test_synthetic_set_is_small_and_does_not_mimic_reported_totals(synthetic):
    assert len(synthetic.loggers) < 14
    assert len(synthetic.outages) < REPORTED_INTERRUPTIONS / 2
    assert len(synthetic.sags) < REPORTED_SAGS / 2


def test_auto_mode_falls_back_to_synthetic_only_while_observed_registry_is_empty(repo_root):
    observed = io.load_loggers(repo_root / "data" / "loggers.csv")
    ds = io.load_dataset("auto")
    assert ds.mode == ("observed" if len(observed) else "synthetic")


def test_loader_rejects_unexpected_columns(tmp_path):
    path = tmp_path / "sags.csv"
    path.write_text(",".join(schema.SAG_COLUMNS + ["extra"]) + "\n", encoding="utf-8")
    with pytest.raises(ValueError, match="unexpected columns"):
        io.load_sags(path)
    path.write_text(",".join(schema.SAG_COLUMNS[:-1]) + "\n", encoding="utf-8")
    with pytest.raises(ValueError, match="missing columns"):
        io.load_sags(path)


def test_generator_reproduces_committed_files(repo_root, tmp_path):
    script = repo_root / "data" / "synthetic" / "generate_synthetic.py"
    subprocess.run([sys.executable, str(script), "--out", str(tmp_path)], check=True, capture_output=True)
    for name in SYNTHETIC_TABLES:
        committed = (repo_root / "data" / "synthetic" / name).read_bytes()
        assert (tmp_path / name).read_bytes() == committed, f"{name} differs from a fresh run"
