"""Logger observation windows and feeder-level consensus."""

from __future__ import annotations

import numpy as np
import pandas as pd
import pytest

from shedwatch_analysis.coverage import (
    feeder_interruption_events,
    feeder_states,
    logger_interruptions,
    logger_observation,
)
from shedwatch_analysis.intervals import MS_PER_HOUR, IntervalSet, to_ms

T0 = pd.Timestamp("2030-01-01T00:00:00Z")
H = MS_PER_HOUR
T0_MS = int(to_ms([T0])[0])


def t(hours: float, seconds: float = 0.0) -> pd.Timestamp:
    return T0 + pd.Timedelta(hours=hours) + pd.Timedelta(seconds=seconds)


def ms(hours: float, seconds: float = 0.0) -> int:
    return T0_MS + int(hours * H) + int(seconds * 1000)


def loggers(*rows) -> pd.DataFrame:
    return pd.DataFrame(
        [{"logger_id": lid, "feeder_id": fid, "installation_date": t(a),
          "removal_date": t(b) if b is not None else pd.NaT} for lid, fid, a, b in rows]
    )


def downtime(*rows) -> pd.DataFrame:
    return pd.DataFrame(
        [{"logger_id": lid, "start_timestamp": t(a), "end_timestamp": t(b)} for lid, a, b in rows],
        columns=["logger_id", "start_timestamp", "end_timestamp"],
    )


def outages(*rows) -> pd.DataFrame:
    recs = []
    for lid, start, end in rows:
        recs.append({"logger_id": lid, "start_timestamp": start, "end_timestamp": end,
                     "duration_seconds": (end - start).total_seconds() if pd.notna(end) else np.nan})
    return pd.DataFrame(recs)


def test_observation_subtracts_downtime():
    obs = logger_observation(loggers(("L1", "F1", 0, 100)), downtime(("L1", 10, 12)))
    assert obs["L1"] == IntervalSet([ms(0), ms(12)], [ms(10), ms(100)])
    assert obs["L1"].total_hours() == pytest.approx(98)


def test_open_installation_requires_horizon():
    reg = loggers(("L1", "F1", 0, None))
    with pytest.raises(ValueError):
        logger_observation(reg, downtime())
    obs = logger_observation(reg, downtime(), horizon_end=t(24))
    assert obs["L1"].total_hours() == pytest.approx(24)


def test_interruptions_skip_unknown_ends_and_apply_minimum_duration():
    o = outages(("L1", t(1), t(1, 2)), ("L1", t(2), t(3)), ("L1", t(5), pd.NaT))
    assert logger_interruptions(o)["L1"].total_ms() == 2000 + H
    assert logger_interruptions(o, min_duration_s=300)["L1"] == IntervalSet([ms(2)], [ms(3)])


def test_consensus_partial_and_edge_tolerance():
    reg = loggers(("L1", "F1", 0, 100), ("L2", "F1", 0, 100))
    obs = logger_observation(reg, downtime())
    o = outages(
        ("L1", t(10), t(12)),                          # feeder-wide, seen by both ...
        ("L2", t(10, 30), t(12, -20)),                 # ... with 30 s / 20 s clock and restoration skew
        ("L2", t(50), t(51)),                          # local to L2
    )
    st = feeder_states(reg, obs, logger_interruptions(o))["F1"]
    assert st.n_loggers == 2
    assert st.off_consensus == IntervalSet([ms(10, 30)], [ms(12, -20)])
    assert st.off_any == IntervalSet([ms(10), ms(50)], [ms(12), ms(51)])
    # The 30 s and 20 s edge slivers are below the 60 s tolerance; the local hour is kept.
    assert st.off_partial == IntervalSet([ms(50)], [ms(51)])
    assert st.single_logger == IntervalSet.empty()
    table = feeder_interruption_events(st)
    assert list(table.columns) == ["feeder_id", "start", "end", "duration_s"]
    assert table["duration_s"].iloc[0] == pytest.approx(2 * 3600 - 50)


def test_single_logger_periods_are_identified_and_count_as_consensus():
    reg = loggers(("L1", "F1", 0, 100), ("L2", "F1", 0, 100))
    obs = logger_observation(reg, downtime(("L2", 20, 30)))
    o = outages(("L1", t(22), t(23)))
    st = feeder_states(reg, obs, logger_interruptions(o))["F1"]
    assert st.single_logger == IntervalSet([ms(20)], [ms(30)])
    # With only L1 observing, its interruption is the feeder state (consensus is untestable there).
    assert st.off_consensus == IntervalSet([ms(22)], [ms(23)])
    assert st.off_partial == IntervalSet.empty()


def test_interruptions_outside_observation_are_ignored():
    reg = loggers(("L1", "F1", 0, 10))
    obs = logger_observation(reg, downtime())
    o = outages(("L1", t(9), t(11)))
    st = feeder_states(reg, obs, logger_interruptions(o))["F1"]
    assert st.off_any == IntervalSet([ms(9)], [ms(10)])


def test_gaps_shorter_than_tolerance_are_merged_in_consensus():
    reg = loggers(("L1", "F1", 0, 10))
    obs = logger_observation(reg, downtime())
    o = outages(("L1", t(1), t(2)), ("L1", t(2, 30), t(3)))
    st = feeder_states(reg, obs, logger_interruptions(o), edge_tolerance_s=60)["F1"]
    assert st.off_consensus == IntervalSet([ms(1)], [ms(3)])
    st2 = feeder_states(reg, obs, logger_interruptions(o), edge_tolerance_s=10)["F1"]
    assert len(st2.off_consensus) == 2
