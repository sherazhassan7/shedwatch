"""Record-level validators: the synthetic set is clean, and each check fires on a crafted defect."""

from __future__ import annotations

import pandas as pd
import pytest

from shedwatch_analysis import validate


def checks(issues: pd.DataFrame) -> set[str]:
    return set(issues["check"])


def set_first(df: pd.DataFrame, **updates) -> pd.DataFrame:
    """Copy of df with the first row changed; a callable value receives the old value."""
    out = df.copy()
    i = out.index[0]
    for col, value in updates.items():
        out.loc[i, col] = value(out.at[i, col]) if callable(value) else value
    return out


def test_synthetic_dataset_has_no_issues(synthetic):
    issues = validate.run_all(synthetic)
    assert issues.empty, validate.summarise(issues).to_string()


def test_summarise_counts_by_check(synthetic):
    o = synthetic.outages.copy()
    o.loc[o.index[:2], "data_quality_flag"] = "BOGUS"
    s = validate.summarise(validate.validate_outages(o, synthetic.loggers))
    assert s.loc[s["check"] == "flag_vocabulary", "count"].iloc[0] == 2


@pytest.mark.parametrize(
    "mutate, expected",
    [
        (lambda o: o.assign(event_id=o["event_id"].iloc[0]), "duplicate_key"),
        (lambda o: o.assign(logger_id="SYN-L99"), "unknown_logger"),
        (lambda o: o.assign(feeder_id="SYN-F09"), "feeder_mismatch"),
        (lambda o: o.assign(duration_seconds=o["duration_seconds"] + 5), "duration_mismatch"),
        (lambda o: o.assign(minimum_voltage=50.0), "voltage_range"),
        (lambda o: o.assign(event_type="blackout"), "event_type_vocabulary"),
        (lambda o: o.assign(event_type="interruption_unknown_duration"), "event_type_consistency"),
        (lambda o: o.assign(data_quality_flag="SYNTHETIC|NOT_A_TOKEN"), "flag_vocabulary"),
        (lambda o: o.assign(data_quality_flag=None), "flag_missing"),
        (lambda o: o.assign(end_timestamp=pd.Series(pd.NaT, index=o.index, dtype=o["end_timestamp"].dtype)),
         "missing_end"),
        (lambda o: o.assign(start_timestamp=o["end_timestamp"] + pd.Timedelta(seconds=1)), "end_before_start"),
        (lambda o: o.assign(start_timestamp=o["start_timestamp"] - pd.Timedelta(days=60),
                            end_timestamp=o["end_timestamp"] - pd.Timedelta(days=60)), "outside_installation"),
    ],
)
def test_outage_checks(synthetic, mutate, expected):
    o = synthetic.outages.copy()
    bad = mutate(o.iloc[[5]].copy())
    o = pd.concat([o.drop(index=o.index[5]), bad]) if expected != "duplicate_key" else pd.concat([o, bad])
    assert expected in checks(validate.validate_outages(o, synthetic.loggers))


def test_overlapping_interruptions_on_one_logger(synthetic):
    o = synthetic.outages.copy()
    dup = o.iloc[[3]].copy()
    dup["event_id"] = dup["event_id"] + "X"
    dup["start_timestamp"] += pd.Timedelta(seconds=1)
    dup["end_timestamp"] += pd.Timedelta(seconds=1)
    assert "overlap_same_logger" in checks(validate.validate_outages(pd.concat([o, dup]), synthetic.loggers))


@pytest.mark.parametrize(
    "updates, expected",
    [
        ({"minimum_rms_voltage": 210.0, "sag_depth_percentage": 8.7}, "voltage_range"),
        ({"duration_ms": 5}, "duration_range"),
        ({"sag_depth_percentage": lambda v: v + 1}, "depth_consistency"),
        ({"minimum_rms_voltage": 10.0, "sag_depth_percentage": 95.65}, "below_interruption_threshold"),
    ],
)
def test_sag_checks(synthetic, updates, expected):
    s = set_first(synthetic.sags, **updates)
    assert expected in checks(validate.validate_sags(s, synthetic.loggers))


@pytest.mark.parametrize(
    "updates, expected",
    [
        ({"uptime_percentage": 120.0}, "uptime_range"),
        ({"status": "broken"}, "status_vocabulary"),
        ({"logger_id": "syn-l01"}, "id_format"),
        ({"removal_date": pd.Timestamp("2030-06-01T00:00:00Z")}, "removal_before_installation"),
        ({"status": "active"}, "status_consistency"),
    ],
)
def test_logger_checks(synthetic, updates, expected):
    r = set_first(synthetic.loggers, **updates)
    assert expected in checks(validate.validate_loggers(r))


@pytest.mark.parametrize(
    "column, value, expected",
    [
        ("source", None, "missing_source"),
        ("source_reference", None, "missing_source_reference"),
        ("publication_date", pd.NaT, "missing_publication_date"),
        ("retrieval_date", pd.Timestamp("2030-01-01"), "retrieval_order"),
        ("applicable_to", pd.Timestamp("2030-01-01"), "period_order"),
        ("window_start_local", "9:00", "time_format"),
        ("window_end_local", "09:00", "zero_length_window"),
        ("days_of_week", "MON-FUNDAY", "days_vocabulary"),
        ("timezone", "Mars/Olympus_Mons", "timezone"),
    ],
)
def test_schedule_checks(synthetic, column, value, expected):
    s = set_first(synthetic.schedules, **{column: value})
    assert expected in checks(validate.validate_schedules(s))


@pytest.mark.parametrize(
    "updates, expected",
    [
        ({"cause": "aliens"}, "cause_vocabulary"),
        ({"end_timestamp": pd.Timestamp("2030-06-01T00:00:00Z")}, "end_before_start"),
        ({"logger_id": "SYN-L99"}, "unknown_logger"),
    ],
)
def test_downtime_checks(synthetic, updates, expected):
    d = set_first(synthetic.downtime, **updates)
    assert expected in checks(validate.validate_downtime(d, synthetic.loggers))


def test_validation_does_not_modify_input(synthetic):
    before = synthetic.outages.copy()
    validate.validate_outages(synthetic.outages, synthetic.loggers)
    pd.testing.assert_frame_equal(before, synthetic.outages)
