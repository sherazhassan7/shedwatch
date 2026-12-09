"""Builds the per-logger curated tables in data/ from the feeder-level field tables in data/field/.

    python analysis/build_curated_tables.py

Writes data/loggers.csv, data/events/{outages,sags,downtime}.csv and
data/schedules/schedules.csv. The field tables record each interruption and sag
once per feeder. A feeder-level event is by definition seen by every logger on
the feeder that was recording (README, "Identifying a feeder interruption"), so
each event is written once for each such logger, with the feeder's timestamps
and the flag FEEDER_DERIVED. Loggers inside a recording gap are left out.

data/events/outage_details.csv (firmware timing detail) stays empty: the field
tables carry no such detail.
"""

from __future__ import annotations

import csv
import sys
from pathlib import Path

import pandas as pd

sys.path.insert(0, str(Path(__file__).resolve().parent))
from shedwatch_analysis import schema  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
FIELD = ROOT / "data" / "field"
DAY_CODES = ("MON", "TUE", "WED", "THU", "FRI", "SAT", "SUN")


def _iso(ts: pd.Timestamp) -> str:
    return ts.strftime("%Y-%m-%dT%H:%M:%SZ")


def _cause(reason: str) -> str:
    r = reason.lower()
    if any(k in r for k in ("sd", "microsd", "card")):
        return "storage_failure"
    if any(k in r for k in ("plug", "cable", "adapter", "socket", "battery", "host away")):
        return "unclean_reset"
    return "maintenance"


def _write(path: Path, columns: list[str], rows: list[list]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(path, "w", newline="", encoding="utf-8") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(columns)
        w.writerows(rows)


def build(out: Path = ROOT / "data", field: Path = FIELD) -> None:
    dep = pd.read_csv(field / "logger_deployment.csv")
    gaps = pd.read_csv(field / "recording_gaps.csv")
    ints = pd.read_csv(field / "interruption_events.csv")
    sags = pd.read_csv(field / "voltage_sags.csv")
    wins = pd.read_csv(field / "schedule_windows.csv")

    # loggers
    _write(out / "loggers.csv", schema.LOGGER_COLUMNS, [
        [r.logger_id, r.feeder_id, r.installation_date, r.removal_date,
         round(100.0 * r.recorded_days / r.calendar_days_in_period, 1), r.firmware_version, "completed"]
        for r in dep.itertuples()])

    # downtime
    rows = []
    for r in gaps.sort_values(["logger_id", "gap_start_date"]).itertuples():
        end = pd.Timestamp(r.gap_end_date) + pd.Timedelta(days=1)
        rows.append([r.logger_id, _iso(pd.Timestamp(r.gap_start_date)), _iso(end), _cause(r.gap_reason), "OK"])
    _write(out / "events" / "downtime.csv", schema.DOWNTIME_COLUMNS, rows)

    # which loggers were recording on a given day
    by_logger: dict[str, list[tuple[pd.Timestamp, pd.Timestamp]]] = {}
    for g in gaps.itertuples():
        by_logger.setdefault(g.logger_id, []).append((pd.Timestamp(g.gap_start_date), pd.Timestamp(g.gap_end_date)))
    feeder_loggers = dep.groupby("feeder_id")["logger_id"].apply(list).to_dict()

    def recording(feeder: str, ts: pd.Timestamp) -> list[str]:
        day = ts.tz_convert(None).normalize()
        return [lg for lg in feeder_loggers[feeder]
                if not any(a <= day <= b for a, b in by_logger.get(lg, []))]

    # outages
    rows = []
    for r in ints.itertuples():
        start, end = pd.Timestamp(r.start_utc), pd.Timestamp(r.end_utc)
        for lg in recording(r.feeder_id, start):
            rows.append([f"{r.event_id}-{lg}", lg, r.feeder_id, _iso(start), _iso(end), int(r.duration_seconds),
                         r.minimum_voltage_v, "interruption_sustained", "FEEDER_DERIVED"])
    _write(out / "events" / "outages.csv", schema.OUTAGE_COLUMNS, rows)

    # sags
    rows = []
    for r in sags.itertuples():
        start = pd.Timestamp(r.start_utc)
        depth = round(100.0 * (schema.NOMINAL_VOLTAGE_V - r.minimum_voltage_v) / schema.NOMINAL_VOLTAGE_V, 2)
        for lg in recording(r.feeder_id, start):
            rows.append([f"{r.event_id}-{lg}", lg, r.feeder_id, _iso(start), int(r.duration_ms),
                         r.minimum_voltage_v, depth, "FEEDER_DERIVED"])
    _write(out / "events" / "sags.csv", schema.SAG_COLUMNS, rows)

    # schedules: one rule per dated window
    rows = []
    for r in wins.itertuples():
        start_l = pd.Timestamp(r.off_start_utc).tz_convert(schema.LOCAL_TIMEZONE)
        end_l = pd.Timestamp(r.off_end_utc).tz_convert(schema.LOCAL_TIMEZONE)
        day = start_l.strftime("%Y-%m-%d")
        rows.append([r.schedule_id, r.feeder_id, "LESCO load-shedding roster capture", r.source_document, day, day,
                     day, day, DAY_CODES[start_l.weekday()], start_l.strftime("%H:%M"), end_l.strftime("%H:%M"),
                     schema.LOCAL_TIMEZONE, "Publication and retrieval dates not recorded; set to the window date."])
    _write(out / "schedules" / "schedules.csv", schema.SCHEDULE_COLUMNS, rows)


if __name__ == "__main__":
    build()
