"""Feeder-level metrics, sag clustering and sag-interruption association."""

from __future__ import annotations

import numpy as np
import pandas as pd
from scipy import stats

from .coverage import FeederState
from .intervals import MS_PER_HOUR, MS_PER_S, IntervalSet, from_ms, to_ms

MS_PER_DAY = 24 * MS_PER_HOUR


def cluster_labels(times_ms: np.ndarray, tolerance_ms: int) -> np.ndarray:
    """Labels sorted event times so that events closer than `tolerance_ms` to
    the previous one share a cluster (single-linkage in time)."""
    t = np.asarray(times_ms, dtype=np.int64)
    if t.size == 0:
        return np.empty(0, dtype=np.int64)
    order = np.argsort(t, kind="stable")
    gaps = np.diff(t[order])
    labels_sorted = np.concatenate([[0], np.cumsum(gaps > tolerance_ms)])
    labels = np.empty_like(labels_sorted)
    labels[order] = labels_sorted
    return labels


def sag_clusters(sags: pd.DataFrame, loggers: pd.DataFrame, observation: dict[str, IntervalSet],
                 tolerance_s: float = 2.0) -> pd.DataFrame:
    """Groups sags on the same feeder that start within `tolerance_s` of each other.

    A disturbance seen by every observing logger on the feeder is likely to
    originate upstream (MV network or transmission); one seen by a single
    logger of several is more likely local (LV circuit, nearby motor start).
    """
    feeders = loggers.set_index("logger_id")["feeder_id"]
    rows = []
    for feeder_id, grp in sags.dropna(subset=["start_timestamp"]).groupby("feeder_id"):
        t = to_ms(grp["start_timestamp"])
        labels = cluster_labels(t, int(tolerance_s * MS_PER_S))
        g = grp.assign(_t=t, _c=labels)
        feeder_loggers = [lid for lid, f in feeders.items() if f == feeder_id and lid in observation]
        for _, c in g.groupby("_c"):
            t0 = int(c["_t"].min())
            n_obs = sum(bool(observation[lid].contains([t0])[0]) for lid in feeder_loggers)
            n_rep = c["logger_id"].nunique()
            rows.append({
                "feeder_id": feeder_id,
                "start_timestamp": from_ms([t0])[0],
                "n_loggers_reporting": n_rep,
                "n_loggers_observing": max(n_obs, n_rep),
                "minimum_rms_voltage": c["minimum_rms_voltage"].min(),
                "max_depth_percentage": c["sag_depth_percentage"].max(),
                "max_duration_ms": c["duration_ms"].max(),
            })
    df = pd.DataFrame(rows)
    if df.empty:
        return df
    df["extent"] = np.select(
        [df["n_loggers_observing"] < 2, df["n_loggers_reporting"] >= df["n_loggers_observing"]],
        ["single_logger_coverage", "feeder_wide"],
        default="local",
    )
    return df.sort_values(["feeder_id", "start_timestamp"]).reset_index(drop=True)


def sag_interruption_association(interruptions: IntervalSet, clusters_ms: np.ndarray, supply_on: IntervalSet,
                                 window_s: float = 600.0) -> dict:
    """Do sags precede interruptions more often than chance?

    k of n interruptions have at least one sag cluster in the `window_s`
    before onset. Under a homogeneous Poisson model with the feeder's sag
    rate during supply-on time, the chance probability is
    p0 = 1 - exp(-rate * window). A one-sided binomial test compares k/n with
    p0. Sag occurrence is in reality clustered in time (weather, load), so
    the test is indicative, not confirmatory.
    """
    w = int(window_s * MS_PER_S)
    c = np.sort(np.asarray(clusters_ms, dtype=np.int64))
    starts = interruptions.starts
    n = int(starts.size)
    on_hours = supply_on.total_ms() / MS_PER_HOUR
    in_on = supply_on.contains(c)
    rate_per_h = float(in_on.sum() / on_hours) if on_hours > 0 else float("nan")
    if n == 0 or not np.isfinite(rate_per_h):
        return {"n": n, "k": 0, "fraction": float("nan"), "p0": float("nan"), "p_value": float("nan"),
                "rate_per_h": rate_per_h}
    lo = np.searchsorted(c, starts - w, side="left")
    hi = np.searchsorted(c, starts, side="left")
    k = int(np.sum(hi > lo))
    p0 = 1.0 - np.exp(-rate_per_h * window_s / 3600.0)
    p_value = float(stats.binomtest(k, n, p0, alternative="greater").pvalue)
    return {"n": n, "k": k, "fraction": k / n, "p0": float(p0), "p_value": p_value, "rate_per_h": rate_per_h}


def feeder_summary(states: dict[str, FeederState], outages: pd.DataFrame, sags: pd.DataFrame,
                   loggers: pd.DataFrame, observation: dict[str, IntervalSet],
                   sustained_s: float = 300.0) -> pd.DataFrame:
    """One row per feeder with exposure-normalised metrics.

    Rates are normalised by observed time, never by calendar time, so that
    feeders with more logger downtime are not credited with fewer events.
    """
    rows = []
    for feeder_id, st in sorted(states.items()):
        obs_days = st.observed.total_ms() / MS_PER_DAY
        consensus = st.off_consensus
        sustained = consensus.drop_shorter(int(sustained_s * MS_PER_S))
        ids = loggers.loc[loggers["feeder_id"] == feeder_id, "logger_id"]
        logger_days = sum(observation[i].total_ms() for i in ids if i in observation) / MS_PER_DAY
        installed_ms = 0
        for r in loggers[loggers["feeder_id"] == feeder_id].itertuples(index=False):
            if pd.notna(r.removal_date):
                installed_ms += to_ms([r.removal_date])[0] - to_ms([r.installation_date])[0]
        f_sags = sags[sags["feeder_id"] == feeder_id]
        durations_min = sustained.durations_ms() / 60000.0
        rows.append({
            "feeder_id": feeder_id,
            "loggers": st.n_loggers,
            "observed_days": obs_days,
            "multi_logger_share": 1 - st.single_logger.total_ms() / st.observed.total_ms() if st.observed else np.nan,
            "logger_uptime_pct": 100.0 * logger_days * MS_PER_DAY / installed_ms if installed_ms else np.nan,
            "sustained_interruptions": len(sustained),
            "interruptions_per_day": len(sustained) / obs_days if obs_days else np.nan,
            "interruption_hours_per_day": sustained.total_hours() / obs_days if obs_days else np.nan,
            "availability_pct": 100.0 * (1 - consensus.total_ms() / st.observed.total_ms()) if st.observed else np.nan,
            "median_interruption_min": float(np.median(durations_min)) if durations_min.size else np.nan,
            "local_interruption_hours": st.off_partial.total_hours(),
            "sags_per_logger_day": len(f_sags) / logger_days if logger_days else np.nan,
            "median_sag_depth_pct": f_sags["sag_depth_percentage"].median(),
            "median_sag_duration_ms": f_sags["duration_ms"].median(),
        })
    return pd.DataFrame(rows)


def daily_counts(intervals: IntervalSet, observed: IntervalSet, tz: str) -> pd.DataFrame:
    """Interruption count and duration per local day, for observed days only."""
    if not observed:
        return pd.DataFrame(columns=["local_date", "observed_h", "count", "hours"])
    lo, hi = observed.bounds()
    first = pd.Timestamp(lo, unit="ms", tz="UTC").tz_convert(tz).normalize()
    last = pd.Timestamp(hi, unit="ms", tz="UTC").tz_convert(tz).normalize()
    rows = []
    for day in pd.date_range(first, last, freq="D"):
        d = IntervalSet(to_ms([day]), to_ms([day + pd.Timedelta(days=1)])).intersection(observed)
        if not d:
            continue
        inside = d.contains(intervals.starts)
        rows.append({
            "local_date": day.date(),
            "observed_h": d.total_hours(),
            "count": int(inside.sum()),
            "hours": intervals.intersection(d).total_hours(),
        })
    return pd.DataFrame(rows)
