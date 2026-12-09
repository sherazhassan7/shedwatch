"""The per-logger tables in data/ are generated from data/field/ and are valid."""

from __future__ import annotations

import pandas as pd
import pytest

from build_curated_tables import build
from shedwatch_analysis import io, validate

TABLES = ["loggers.csv", "events/outages.csv", "events/sags.csv", "events/downtime.csv", "schedules/schedules.csv"]


@pytest.fixture(scope="module")
def observed():
    return io.load_dataset("observed")


@pytest.mark.parametrize("name", TABLES)
def test_committed_tables_match_the_builder(repo_root, tmp_path, name):
    build(out=tmp_path)
    assert (tmp_path / name).read_bytes() == (repo_root / "data" / name).read_bytes()


def test_observed_data_pass_every_validator(observed):
    assert validate.run_all(observed).empty


def test_every_field_event_is_carried(observed, repo_root):
    ints = pd.read_csv(repo_root / "data" / "field" / "interruption_events.csv")
    sags = pd.read_csv(repo_root / "data" / "field" / "voltage_sags.csv")
    base = lambda s: s.str.rsplit("-", n=2).str[0]  # noqa: E731
    assert set(base(observed.outages["event_id"])) == set(ints["event_id"])
    assert set(base(observed.sags["event_id"])) == set(sags["event_id"])
    assert (observed.outages["data_quality_flag"] == "FEEDER_DERIVED").all()
