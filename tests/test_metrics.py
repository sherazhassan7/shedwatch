"""Sag clustering, sag-before-interruption association and exposure-normalised summaries."""

from __future__ import annotations

import numpy as np
import pandas as pd
import pytest
from scipy import stats

from shedwatch_analysis.coverage import feeder_states, logger_interruptions, logger_observation
from shedwatch_analysis.intervals import MS_PER_HOUR, IntervalSet, to_ms
from shedwatch_analysis.metrics import (
    cluster_labels,
    daily_counts,
    feeder_summary,
    sag_clusters,
    sag_interruption_association,
)

T0 = pd.Timestamp("2030-01-01T00:00:00Z")
H = MS_PER_HOUR


def t(hours: float, seconds: float = 0.0) -> pd.Timestamp:
    return T0 + pd.Timedelta(hours=hours) + pd.Timedelta(seconds=seconds)


def test_cluster_labels_single_linkage_and_input_order():
    times = np.array([5500, 0, 20000, 1000, 5000])
    labels = cluster_labels(times, tolerance_ms=2000)
    # sorted: 0, 1000 | 5000, 5500 | 20000
    assert list(labels) == [1, 0, 2, 0, 1]
    assert cluster_labels(np.array([]), 2000).size == 0


def _two_logger_feeder():
    reg = pd.DataFrame({
        "logger_id": ["L1", "L2"],
        "feeder_id": ["F1", "F1"],
        "installation_date": [t(0), t(0)],
        "removal_date": [t(100), t(100)],
    })
    down = pd.DataFrame({"logger_id": ["L2"], "start_timestamp": [t(50)], "end_timestamp": [t(60)]})
    return reg, logger_observation(reg, down)


def _sags(*rows) -> pd.DataFrame:
    return pd.DataFrame([
        {"event_id": f"S{i}", "logger_id": lid, "feeder_id": "F1", "start_timestamp": ts,
         "duration_ms": 100, "minimum_rms_voltage": v, "sag_depth_percentage": 100 * (230 - v) / 230}
        for i, (lid, ts, v) in enumerate(rows)
    ])


def test_sag_extent_classification():
    reg, obs = _two_logger_feeder()
    sags = _sags(
        ("L1", t(10), 180.0), ("L2", t(10, 0.8), 182.0),   # both loggers, 0.8 s apart
        ("L1", t(20), 190.0),                              # one of two observing loggers
        ("L1", t(55), 170.0),                              # L2 down: only L1 observing
    )
    cl = sag_clusters(sags, reg, obs, tolerance_s=2.0)
    assert list(cl["extent"]) == ["feeder_wide", "local", "single_logger_coverage"]
    assert cl.loc[0, "n_loggers_reporting"] == 2
    assert cl.loc[0, "minimum_rms_voltage"] == pytest.approx(180.0)
    assert cl.loc[2, "n_loggers_observing"] == 1


def test_association_counts_and_chance_probability():
    supply_on = IntervalSet([0], [100 * H])
    clusters = np.array([1 * H, 9.95 * H, 30 * H, 49.9 * H, 80 * H], dtype=np.int64)
    interruptions = IntervalSet([10 * H, 50 * H, 70 * H], [11 * H, 51 * H, 71 * H])
    res = sag_interruption_association(interruptions, clusters, supply_on, window_s=600)
    assert res["n"] == 3
    assert res["k"] == 2  # sags 3 min before 10 h and 6 min before 50 h; none before 70 h
    assert res["rate_per_h"] == pytest.approx(5 / 100)
    p0 = 1 - np.exp(-0.05 * 600 / 3600)
    assert res["p0"] == pytest.approx(p0)
    assert res["p_value"] == pytest.approx(stats.binomtest(2, 3, p0, alternative="greater").pvalue)


def test_association_without_interruptions():
    res = sag_interruption_association(IntervalSet.empty(), np.array([1, 2]), IntervalSet([0], [H]))
    assert res["n"] == 0 and np.isnan(res["fraction"])


def test_feeder_summary_normalises_by_observed_time():
    reg, obs = _two_logger_feeder()
    outages = pd.DataFrame({
        "logger_id": ["L1", "L2", "L1"],
        "start_timestamp": [t(10), t(10), t(30)],
        "end_timestamp": [t(11), t(11), t(30, 2)],
        "duration_seconds": [3600.0, 3600.0, 2.0],
    })
    sags = _sags(("L1", t(20), 190.0), ("L2", t(21), 200.0))
    states = feeder_states(reg, obs, logger_interruptions(outages))
    s = feeder_summary(states, outages, sags, reg, obs).iloc[0]
    assert s["loggers"] == 2
    assert s["observed_days"] == pytest.approx(100 / 24)
    assert s["multi_logger_share"] == pytest.approx(0.9)
    assert s["sustained_interruptions"] == 1              # the 2 s one is momentary
    assert s["interruptions_per_day"] == pytest.approx(1 / (100 / 24))
    assert s["logger_uptime_pct"] == pytest.approx(100 * 190 / 200)
    assert s["sags_per_logger_day"] == pytest.approx(2 / (190 / 24))
    assert s["local_interruption_hours"] == pytest.approx(0.0)


def test_daily_counts_use_local_days_and_observed_time():
    observed = IntervalSet(to_ms([t(0)]), to_ms([t(48)]))
    intervals = IntervalSet(to_ms([t(2), t(20)]), to_ms([t(3), t(21)]))
    d = daily_counts(intervals, observed, "Asia/Karachi")
    # Local (UTC+5) days: Jan 1 05:00 local onwards -> Jan 1 (19 h), Jan 2 (24 h), Jan 3 (5 h).
    assert list(d["observed_h"]) == pytest.approx([19.0, 24.0, 5.0])
    assert list(d["count"]) == [1, 1, 0]
    assert d["hours"].sum() == pytest.approx(2.0)
