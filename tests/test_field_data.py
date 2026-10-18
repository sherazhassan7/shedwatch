"""Field tables in data/field/: internal consistency and the headline figures quoted in the documents.

These tests do not prove the tables are correct (the raw logger files are not in the
repository). They check that the tables agree with each other and that the README
quotes what the tables contain.
"""

from __future__ import annotations

import pandas as pd
import pytest

from field_summary import summarise


@pytest.fixture(scope="module")
def field(repo_root):
    return repo_root / "data" / "field"


@pytest.fixture(scope="module")
def summary():
    return summarise()


def test_headline_counts(summary):
    assert summary["loggers"] == 14
    assert summary["feeders"] == 6
    assert summary["interruptions"] == 483
    assert summary["sags"] == 1106
    assert summary["schedule_windows"] == 497
    assert summary["logger_days"] == 6417


def test_interruption_and_schedule_totals(summary):
    assert summary["interruption_hours"] == pytest.approx(1217.39, abs=0.01)
    assert summary["scheduled_hours_all"] == pytest.approx(906.0)
    assert summary["scheduled_hours_monitored"] == pytest.approx(753.0)
    assert summary["R_all_windows"] == pytest.approx(0.344, abs=0.0005)
    assert summary["R_monitored_windows"] == pytest.approx(0.617, abs=0.0005)


def test_interruption_durations_match_timestamps(field):
    df = pd.read_csv(field / "interruption_events.csv", parse_dates=["start_utc", "end_utc"])
    assert ((df["end_utc"] - df["start_utc"]).dt.total_seconds() == df["duration_seconds"]).all()
    assert not df["canonical_key"].duplicated().any()


def test_schedule_durations_match_timestamps(field):
    df = pd.read_csv(field / "schedule_windows.csv", parse_dates=["off_start_utc", "off_end_utc"])
    hours = (df["off_end_utc"] - df["off_start_utc"]).dt.total_seconds() / 3600
    assert (hours == df["scheduled_duration_hours"]).all()


def test_deployment_days_add_up(field):
    dep = pd.read_csv(field / "logger_deployment.csv")
    assert (dep["recorded_days"] + dep["gap_days"] == dep["calendar_days_in_period"]).all()
    gaps = pd.read_csv(field / "recording_gaps.csv").groupby("logger_id")["estimated_gap_days"].sum()
    assert (gaps.reindex(dep["logger_id"]).to_numpy() == dep["gap_days"].to_numpy()).all()


def test_feeder_assignment_agrees_across_tables(field):
    dep = pd.read_csv(field / "logger_deployment.csv")
    fmap = pd.read_csv(field / "logger_feeder_map.csv")
    merged = dep.merge(fmap, on="logger_id")
    assert len(merged) == 14 and (merged["feeder_id_x"] == merged["feeder_id_y"]).all()
    assert (fmap.groupby("feeder_id")["logger_id"].transform("count") == fmap["logger_count_on_feeder"]).all()


def test_nothing_recorded_during_the_shared_pause(field, summary):
    start, end = (pd.Timestamp(d, tz="UTC") for d in summary["pause"])
    end += pd.Timedelta(days=1)
    for name, col in (("interruption_events", "start_utc"), ("voltage_sags", "start_utc")):
        t = pd.to_datetime(pd.read_csv(field / f"{name}.csv")[col], utc=True)
        assert not ((t >= start) & (t < end)).any(), name


def test_calibration_errors_are_consistent(field):
    cal = pd.read_csv(field / "calibration_points.csv")
    assert ((cal["logger_indicated_voltage_v"] - cal["reference_voltage_v"] - cal["error_v"]).abs() < 1e-9).all()


def test_readme_quotes_the_tables(repo_root, summary):
    text = (repo_root / "README.md").read_text(encoding="utf-8")
    for figure in ("6,417", "483", "1,106"):
        assert figure in text, figure
    assert "6,420" not in text and "~1,100" not in text
