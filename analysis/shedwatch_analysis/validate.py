"""Record-level validation of curated tables.

Each check returns issues as rows of a DataFrame with columns
(table, check, severity, key, detail). Severity "error" marks records that
must be fixed or excluded before analysis; "warning" marks records that are
usable with care. Validation never modifies data.
"""

from __future__ import annotations

import re
import zoneinfo

import pandas as pd

from . import schema

ISSUE_COLUMNS = ["table", "check", "severity", "key", "detail"]
_TIME_RE = re.compile(r"^([01]\d|2[0-3]):[0-5]\d$")
_ID_RE = re.compile(r"^[A-Z0-9-]{1,15}$")


class _Collector:
    def __init__(self, table: str):
        self.table = table
        self.rows: list[dict] = []

    def add(self, check: str, severity: str, key, detail: str) -> None:
        self.rows.append({"table": self.table, "check": check, "severity": severity, "key": str(key), "detail": detail})

    def add_mask(self, df: pd.DataFrame, mask, key_col: str, check: str, severity: str, detail) -> None:
        mask = pd.Series(mask, index=df.index).fillna(False).astype(bool)
        for idx in df.index[mask]:
            text = detail(df.loc[idx]) if callable(detail) else detail
            self.add(check, severity, df.at[idx, key_col], text)

    def frame(self) -> pd.DataFrame:
        return pd.DataFrame(self.rows, columns=ISSUE_COLUMNS)


def _check_flags(c: _Collector, df: pd.DataFrame, key: str) -> None:
    for idx, flag in df["data_quality_flag"].items():
        tokens = schema.quality_tokens(flag)
        if not tokens:
            c.add("flag_missing", "error", df.at[idx, key], "data_quality_flag is empty")
            continue
        unknown = tokens - schema.QUALITY_TOKENS
        if unknown:
            c.add("flag_vocabulary", "error", df.at[idx, key], f"unknown tokens {sorted(unknown)}")
        if "OK" in tokens and len(tokens) > 1:
            c.add("flag_vocabulary", "warning", df.at[idx, key], "'OK' combined with other tokens")


def _check_ids(c: _Collector, df: pd.DataFrame, key: str, loggers: pd.DataFrame | None) -> None:
    c.add_mask(df, df[key].isna(), key, "missing_key", "error", f"{key} is empty")
    dup = df[key].duplicated(keep=False) & df[key].notna()
    c.add_mask(df, dup, key, "duplicate_key", "error", f"duplicate {key}")
    if loggers is not None and not loggers.empty and "logger_id" in df.columns:
        reg = loggers.set_index("logger_id")["feeder_id"]
        unknown = ~df["logger_id"].isin(reg.index)
        c.add_mask(df, unknown, key, "unknown_logger", "error", lambda r: f"logger {r['logger_id']} not in registry")
        if "feeder_id" in df.columns:
            expected = df["logger_id"].map(reg)
            mismatch = (~unknown) & (expected != df["feeder_id"])
            c.add_mask(df, mismatch, key, "feeder_mismatch", "error",
                       lambda r: f"feeder {r['feeder_id']} != registry {reg.get(r['logger_id'])}")


def _check_installation_window(c: _Collector, df: pd.DataFrame, key: str, loggers: pd.DataFrame | None,
                               ts_col: str) -> None:
    if loggers is None or loggers.empty:
        return
    reg = loggers.set_index("logger_id")
    inst = df["logger_id"].map(reg["installation_date"])
    rem = df["logger_id"].map(reg["removal_date"])
    outside = (df[ts_col] < inst) | (rem.notna() & (df[ts_col] > rem))
    c.add_mask(df, outside, key, "outside_installation", "error", f"{ts_col} outside installation period")


def validate_loggers(loggers: pd.DataFrame) -> pd.DataFrame:
    c = _Collector("loggers")
    _check_ids(c, loggers, "logger_id", None)
    bad_id = ~loggers["logger_id"].fillna("").str.match(_ID_RE)
    c.add_mask(loggers, bad_id, "logger_id", "id_format", "error", "logger_id must match [A-Z0-9-]{1,15}")
    c.add_mask(loggers, loggers["feeder_id"].isna(), "logger_id", "missing_feeder", "error", "feeder_id is empty")
    c.add_mask(loggers, loggers["installation_date"].isna(), "logger_id", "missing_installation", "error",
               "installation_date missing or unparseable")
    order = loggers["removal_date"].notna() & (loggers["removal_date"] <= loggers["installation_date"])
    c.add_mask(loggers, order, "logger_id", "removal_before_installation", "error", "removal_date <= installation_date")
    up = loggers["uptime_percentage"]
    c.add_mask(loggers, up.notna() & ((up < 0) | (up > 100)), "logger_id", "uptime_range", "error",
               "uptime_percentage outside [0, 100]")
    status = ~loggers["status"].isin(schema.LOGGER_STATUSES)
    c.add_mask(loggers, status, "logger_id", "status_vocabulary", "error",
               lambda r: f"status {r['status']!r} not in {sorted(schema.LOGGER_STATUSES)}")
    active_removed = (loggers["status"] == "active") & loggers["removal_date"].notna()
    c.add_mask(loggers, active_removed, "logger_id", "status_consistency", "warning", "active logger has removal_date")
    return c.frame()


def validate_outages(outages: pd.DataFrame, loggers: pd.DataFrame | None = None) -> pd.DataFrame:
    c = _Collector("outages")
    key = "event_id"
    _check_ids(c, outages, key, loggers)
    c.add_mask(outages, outages["start_timestamp"].isna(), key, "timestamp_parse", "error",
               "start_timestamp missing or not ISO 8601")
    tokens = outages["data_quality_flag"].map(schema.quality_tokens)
    end_unknown = tokens.map(lambda t: "END_UNKNOWN" in t)
    c.add_mask(outages, outages["end_timestamp"].isna() & ~end_unknown, key, "missing_end", "error",
               "end_timestamp empty without END_UNKNOWN flag")
    negative = outages["end_timestamp"] < outages["start_timestamp"]
    c.add_mask(outages, negative, key, "end_before_start", "error", "end_timestamp before start_timestamp")
    span = (outages["end_timestamp"] - outages["start_timestamp"]).dt.total_seconds()
    mismatch = span.notna() & ((span - outages["duration_seconds"]).abs() > 1.0)
    c.add_mask(outages, mismatch, key, "duration_mismatch", "error",
               lambda r: f"duration_seconds {r['duration_seconds']} != end - start")
    vmax = schema.NOMINAL_VOLTAGE_V * (schema.INTERRUPTION_START_PU + schema.HYSTERESIS_PU)
    v = outages["minimum_voltage"]
    c.add_mask(outages, v.notna() & ((v < 0) | (v >= vmax)), key, "voltage_range", "error",
               f"minimum_voltage outside [0, {vmax:.1f}) V for an interruption")
    etype = ~outages["event_type"].isin(schema.OUTAGE_EVENT_TYPES)
    c.add_mask(outages, etype, key, "event_type_vocabulary", "error", lambda r: f"event_type {r['event_type']!r}")
    expected = outages["duration_seconds"].map(_interruption_type)
    inconsistent = (~etype) & expected.notna() & (expected != outages["event_type"])
    c.add_mask(outages, inconsistent, key, "event_type_consistency", "warning",
               lambda r: f"{r['event_type']} inconsistent with {r['duration_seconds']} s")
    _check_flags(c, outages, key)
    _check_installation_window(c, outages, key, loggers, "start_timestamp")
    # Overlapping interruptions on one logger indicate duplicated ingest.
    known = outages.dropna(subset=["start_timestamp", "end_timestamp"]).sort_values(["logger_id", "start_timestamp"])
    prev_end = known.groupby("logger_id")["end_timestamp"].shift()
    overlap = prev_end.notna() & (known["start_timestamp"] < prev_end)
    c.add_mask(known, overlap, key, "overlap_same_logger", "error", "overlaps previous interruption on same logger")
    return c.frame()


def _interruption_type(seconds: float):
    if seconds is None or pd.isna(seconds):
        return "interruption_unknown_duration"
    if seconds <= 3:
        return "interruption_momentary"
    if seconds <= 60:
        return "interruption_temporary"
    return "interruption_sustained"


def validate_sags(sags: pd.DataFrame, loggers: pd.DataFrame | None = None) -> pd.DataFrame:
    c = _Collector("sags")
    key = "event_id"
    _check_ids(c, sags, key, loggers)
    c.add_mask(sags, sags["start_timestamp"].isna(), key, "timestamp_parse", "error",
               "start_timestamp missing or not ISO 8601")
    d = sags["duration_ms"]
    c.add_mask(sags, d.isna() | (d < 10), key, "duration_range", "error", "duration_ms missing or < 10 ms (half cycle)")
    v = sags["minimum_rms_voltage"]
    lo = schema.NOMINAL_VOLTAGE_V * schema.INTERRUPTION_START_PU
    hi = schema.NOMINAL_VOLTAGE_V * schema.SAG_START_PU
    c.add_mask(sags, v.isna() | (v < 0) | (v >= hi), key, "voltage_range", "error",
               f"minimum_rms_voltage outside [0, {hi:.0f}) V")
    tokens = sags["data_quality_flag"].map(schema.quality_tokens)
    deep = v.notna() & (v < lo) & ~tokens.map(lambda t: "RECLASSIFIED" in t)
    c.add_mask(sags, deep, key, "below_interruption_threshold", "warning",
               "sag below interruption threshold without RECLASSIFIED flag")
    depth = 100.0 * (schema.NOMINAL_VOLTAGE_V - v) / schema.NOMINAL_VOLTAGE_V
    inconsistent = (depth - sags["sag_depth_percentage"]).abs() > 0.1
    c.add_mask(sags, inconsistent, key, "depth_consistency", "error",
               "sag_depth_percentage != 100 * (230 - minimum_rms_voltage) / 230")
    _check_flags(c, sags, key)
    _check_installation_window(c, sags, key, loggers, "start_timestamp")
    return c.frame()


def validate_downtime(downtime: pd.DataFrame, loggers: pd.DataFrame | None = None) -> pd.DataFrame:
    c = _Collector("downtime")
    df = downtime.copy()
    df["_key"] = df["logger_id"].astype(str) + "@" + df["start_timestamp"].astype(str)
    c.add_mask(df, df["start_timestamp"].isna() | df["end_timestamp"].isna(), "_key", "timestamp_parse", "error",
               "downtime interval must have start and end")
    c.add_mask(df, df["end_timestamp"] <= df["start_timestamp"], "_key", "end_before_start", "error",
               "end_timestamp <= start_timestamp")
    c.add_mask(df, ~df["cause"].isin(schema.DOWNTIME_CAUSES), "_key", "cause_vocabulary", "error",
               lambda r: f"cause {r['cause']!r}")
    if loggers is not None and not loggers.empty:
        c.add_mask(df, ~df["logger_id"].isin(loggers["logger_id"]), "_key", "unknown_logger", "error",
                   "logger not in registry")
    _check_flags(c, df, "_key")
    return c.frame()


def validate_schedules(schedules: pd.DataFrame) -> pd.DataFrame:
    """Schedules must carry provenance; rows without it cannot be compared."""
    c = _Collector("schedules")
    key = "schedule_id"
    _check_ids(c, schedules, key, None)
    for col in ("feeder_id", "source", "source_reference"):
        c.add_mask(schedules, schedules[col].isna(), key, f"missing_{col}", "error", f"{col} is required")
    for col in ("publication_date", "retrieval_date", "applicable_from", "applicable_to"):
        c.add_mask(schedules, schedules[col].isna(), key, f"missing_{col}", "error", f"{col} missing or not YYYY-MM-DD")
    c.add_mask(schedules, schedules["applicable_to"] < schedules["applicable_from"], key, "period_order", "error",
               "applicable_to before applicable_from")
    c.add_mask(schedules, schedules["retrieval_date"] < schedules["publication_date"], key, "retrieval_order", "error",
               "retrieved before publication")
    for col in ("window_start_local", "window_end_local"):
        bad = ~schedules[col].fillna("").str.match(_TIME_RE)
        c.add_mask(schedules, bad, key, "time_format", "error", f"{col} must be HH:MM")
    same = schedules["window_start_local"] == schedules["window_end_local"]
    c.add_mask(schedules, same, key, "zero_length_window", "error", "window start equals end")

    def _days_ok(spec) -> bool:
        from .schedule import parse_days
        try:
            return bool(parse_days(spec))
        except (KeyError, ValueError):
            return False

    c.add_mask(schedules, ~schedules["days_of_week"].map(_days_ok), key, "days_vocabulary", "error",
               "days_of_week must be DAILY, a range (MON-FRI) or a list (MON|WED)")

    def _tz_ok(tz) -> bool:
        try:
            zoneinfo.ZoneInfo(str(tz))
            return True
        except (zoneinfo.ZoneInfoNotFoundError, ValueError):
            return False

    c.add_mask(schedules, ~schedules["timezone"].map(_tz_ok), key, "timezone", "error", "unknown IANA timezone")
    return c.frame()


def run_all(ds) -> pd.DataFrame:
    """Runs every validator on a Dataset and concatenates the issues."""
    parts = [
        validate_loggers(ds.loggers),
        validate_outages(ds.outages, ds.loggers),
        validate_sags(ds.sags, ds.loggers),
        validate_downtime(ds.downtime, ds.loggers),
        validate_schedules(ds.schedules),
    ]
    parts = [p for p in parts if not p.empty]
    if not parts:
        return pd.DataFrame(columns=ISSUE_COLUMNS)
    return pd.concat(parts, ignore_index=True)


def summarise(issues: pd.DataFrame) -> pd.DataFrame:
    if issues.empty:
        return pd.DataFrame(columns=["table", "check", "severity", "count"])
    return (issues.groupby(["table", "check", "severity"]).size().rename("count").reset_index()
            .sort_values(["severity", "count"], ascending=[True, False]))


__all__ = [
    "ISSUE_COLUMNS",
    "run_all",
    "summarise",
    "validate_downtime",
    "validate_loggers",
    "validate_outages",
    "validate_sags",
    "validate_schedules",
]
