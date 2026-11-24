"""Recomputes the headline figures from the field tables in data/field/.

    python analysis/field_summary.py

Reads only the CSV files in data/field/ (see data/FIELD_TABLES.md) and prints
the counts, the interruption-against-schedule comparison and the quality
figures quoted in README.md. Nothing here is tuned: R is total interruption
time over total scheduled time, as defined in analysis/METHODS.md section 5,
and it is shown over two domains so that the effect of the recording pause is
visible rather than hidden.
"""

from __future__ import annotations

import sys
from pathlib import Path

import numpy as np
import pandas as pd

FIELD_DIR = Path(__file__).resolve().parents[1] / "data" / "field"


def _seconds(ts: pd.Series) -> np.ndarray:
    return ts.dt.tz_convert(None).astype("datetime64[s]").astype("int64")


def summarise(field_dir: Path = FIELD_DIR) -> dict:
    read = lambda name: pd.read_csv(field_dir / f"{name}.csv")  # noqa: E731
    ints, sags = read("interruption_events"), read("voltage_sags")
    wins, dep = read("schedule_windows"), read("logger_deployment")
    gaps, clock, cal = read("recording_gaps"), read("clock_history"), read("calibration_points")

    for col in ("start_utc", "end_utc"):
        ints[col] = pd.to_datetime(ints[col], utc=True)
    for col in ("off_start_utc", "off_end_utc"):
        wins[col] = pd.to_datetime(wins[col], utc=True)
    ints["s"], ints["e"] = _seconds(ints["start_utc"]), _seconds(ints["end_utc"])
    wins["s"], wins["e"] = _seconds(wins["off_start_utc"]), _seconds(wins["off_end_utc"])

    # The recording pause shared by every logger: no feeder interruption can
    # be observed in it, so windows that start inside it are outside the domain.
    n_loggers = dep["logger_id"].nunique()
    shared = gaps.groupby(["gap_start_date", "gap_end_date"]).filter(lambda g: g["logger_id"].nunique() == n_loggers)
    pause = shared[["gap_start_date", "gap_end_date"]].drop_duplicates().iloc[0]
    p0 = pd.Timestamp(pause["gap_start_date"], tz="UTC")
    p1 = pd.Timestamp(pause["gap_end_date"], tz="UTC") + pd.Timedelta(days=1)
    in_pause = (wins["off_start_utc"] >= p0) & (wins["off_start_utc"] < p1)

    # Overlap of interruption time with scheduled windows, per feeder.
    overlap_s, windows_hit = 0, 0
    for feeder, w in wins.groupby("feeder_id"):
        i = ints[ints["feeder_id"] == feeder]
        for _, r in i.iterrows():
            overlap_s += int(np.clip(np.minimum(w["e"], r["e"]) - np.maximum(w["s"], r["s"]), 0, None).sum())
    for _, r in wins[~in_pause].iterrows():
        i = ints[ints["feeder_id"] == r["feeder_id"]]
        windows_hit += int((np.minimum(i["e"], r["e"]) - np.maximum(i["s"], r["s"]) > 0).any())

    A = ints["duration_seconds"].sum() / 3600
    S_all = wins["scheduled_duration_hours"].sum()
    S_mon = wins.loc[~in_pause, "scheduled_duration_hours"].sum()
    O = overlap_s / 3600

    return {
        "loggers": n_loggers,
        "feeders": dep["feeder_id"].nunique(),
        "interruptions": len(ints),
        "interruptions_over_5_min": int((ints["duration_seconds"] > 300).sum()),
        "sags": len(sags),
        "schedule_windows": len(wins),
        "windows_in_pause": int(in_pause.sum()),
        "pause": (pause["gap_start_date"], pause["gap_end_date"]),
        "calendar_days_per_logger": int(dep["calendar_days_in_period"].iloc[0]),
        "logger_days": int(dep["recorded_days"].sum()),
        "interruption_hours": A,
        "scheduled_hours_all": S_all,
        "scheduled_hours_in_pause": S_all - S_mon,
        "scheduled_hours_monitored": S_mon,
        "R_all_windows": A / S_all - 1,
        "R_monitored_windows": A / S_mon - 1,
        "overlap_hours": O,
        "U_unscheduled_share": 1 - O / A,
        "H_schedule_realisation": O / S_mon,
        "windows_monitored": int((~in_pause).sum()),
        "windows_with_any_interruption": windows_hit,
        "per_feeder": pd.DataFrame({
            "interruptions": ints.groupby("feeder_id").size(),
            "interruption_h": ints.groupby("feeder_id")["duration_seconds"].sum() / 3600,
            "sags": sags.groupby("feeder_id").size(),
            "scheduled_h_monitored": wins[~in_pause].groupby("feeder_id")["scheduled_duration_hours"].sum(),
        }),
        "clock_offset_mean_s": clock["measured_offset_seconds"].mean(),
        "clock_offset_max_abs_s": clock["measured_offset_seconds"].abs().max(),
        "clock_checks": len(clock),
        "calibration_max_abs_error_v": cal["error_v"].abs().max(),
        "calibration_max_abs_error_pct": (cal["error_v"].abs() / cal["reference_voltage_v"]).max() * 100,
    }


def main() -> int:
    s = summarise()
    pf = s.pop("per_feeder")
    for key, value in s.items():
        print(f"{key:32s} {value:.4f}" if isinstance(value, float) else f"{key:32s} {value}")
    print()
    print(pf.round(1).to_string())
    return 0


if __name__ == "__main__":
    sys.exit(main())
