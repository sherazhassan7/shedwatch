"""Logger observation windows and feeder-level interruption states.

A logger observes its feeder between installation and removal, minus its
recorded downtime. An interruption recorded by one logger may be feeder-wide
(11 kV feeder tripped or switched off for load management) or local to the
logger's LV circuit (distribution-transformer fuse, service drop, the host
switching off the socket). With more than one logger on a feeder these can be
separated by coincidence:

  observed      at least one logger on the feeder is observing
  off_consensus every observing logger reports an interruption  (feeder-level)
  off_any       at least one observing logger reports an interruption
  off_partial   some, but not all, observing loggers report one (local)
  single_logger exactly one logger observing: consensus is not testable
"""

from __future__ import annotations

from dataclasses import dataclass

import pandas as pd

from .intervals import MS_PER_S, IntervalSet, coverage_counts, to_ms


@dataclass(frozen=True)
class FeederState:
    feeder_id: str
    observed: IntervalSet
    off_consensus: IntervalSet
    off_any: IntervalSet
    off_partial: IntervalSet
    single_logger: IntervalSet
    n_loggers: int


def logger_observation(loggers: pd.DataFrame, downtime: pd.DataFrame, horizon_end=None) -> dict[str, IntervalSet]:
    """Observation set per logger: [installation, removal) minus downtime.

    Loggers without a removal date are treated as observing until
    `horizon_end` (required in that case).
    """
    out: dict[str, IntervalSet] = {}
    for row in loggers.itertuples(index=False):
        start = to_ms([row.installation_date])[0]
        if pd.isna(row.removal_date):
            if horizon_end is None:
                raise ValueError(f"{row.logger_id}: no removal_date and no horizon_end given")
            end = to_ms([horizon_end])[0]
        else:
            end = to_ms([row.removal_date])[0]
        installed = IntervalSet([start], [end])
        dt = downtime[downtime["logger_id"] == row.logger_id]
        out[row.logger_id] = installed.difference(IntervalSet.from_frame(dt, "start_timestamp", "end_timestamp"))
    return out


def logger_interruptions(outages: pd.DataFrame, min_duration_s: float = 0.0) -> dict[str, IntervalSet]:
    """Interruption set per logger from outage records with a known end."""
    out: dict[str, IntervalSet] = {}
    known = outages.dropna(subset=["end_timestamp"])
    known = known[known["duration_seconds"] >= min_duration_s]
    for logger_id, grp in known.groupby("logger_id"):
        out[logger_id] = IntervalSet.from_frame(grp, "start_timestamp", "end_timestamp")
    return out


def feeder_states(
    loggers: pd.DataFrame,
    observation: dict[str, IntervalSet],
    interruptions: dict[str, IntervalSet],
    edge_tolerance_s: float = 60.0,
) -> dict[str, FeederState]:
    """Combines loggers on each feeder into feeder-level states.

    Loggers' clocks and restoration instants differ by seconds, which leaves
    short partial slivers at the edges of every feeder-wide interruption.
    Partial intervals shorter than `edge_tolerance_s` are therefore discarded,
    and consensus intervals separated by gaps shorter than it are merged.
    """
    tol_ms = int(edge_tolerance_s * MS_PER_S)
    result: dict[str, FeederState] = {}
    for feeder_id, grp in loggers.groupby("feeder_id"):
        ids = [i for i in grp["logger_id"] if i in observation]
        obs = [observation[i] for i in ids]
        off = [interruptions.get(i, IntervalSet.empty()).intersection(observation[i]) for i in ids]
        step = coverage_counts({"obs": obs, "off": off})
        n_obs = step.counts["obs"]
        n_off = step.counts["off"]
        bp = step.breakpoints
        result[feeder_id] = FeederState(
            feeder_id=feeder_id,
            observed=IntervalSet.from_mask(bp, n_obs >= 1),
            off_consensus=IntervalSet.from_mask(bp, (n_obs >= 1) & (n_off == n_obs)).close_gaps(tol_ms),
            off_any=IntervalSet.from_mask(bp, n_off >= 1).close_gaps(tol_ms),
            off_partial=IntervalSet.from_mask(bp, (n_off >= 1) & (n_off < n_obs)).drop_shorter(tol_ms),
            single_logger=IntervalSet.from_mask(bp, n_obs == 1),
            n_loggers=len(ids),
        )
    return result


def feeder_interruption_events(state: FeederState, which: str = "off_consensus") -> pd.DataFrame:
    """Feeder-level interruption intervals as a table."""
    df = getattr(state, which).to_frame()
    df.insert(0, "feeder_id", state.feeder_id)
    return df
