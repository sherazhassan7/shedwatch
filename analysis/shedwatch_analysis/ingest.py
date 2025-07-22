"""Conversion of raw firmware logs into the curated event tables.

Input: concatenated firmware event logs (E*.CSV) and status logs (S*.CSV) for
any number of loggers, plus the logger registry (loggers.csv), which maps
loggers to feeders. Output: outages, outage_details, sags and downtime
tables in the curated schema (data/DATA_DICTIONARY.md).

Inference rules (documented in analysis/METHODS.md):

* Clock reconstruction. Events logged while the RTC was invalid carry only
  monotonic time. If the same boot session later contains a CLOCK_SET status
  record, UTC = utc(CLOCK_SET) - mono(CLOCK_SET) + mono(event); such records
  get CLOCK_RECONSTRUCTED. Otherwise they cannot be placed in time and are
  dropped (counted in the report).
* End inferred from boot. A logger that exhausts its battery during an
  interruption closes the event (end_reason SHUTDOWN) and deep-sleeps until
  the external supply returns, which reboots it. The interruption end is
  then taken as the next BOOT time (END_INFERRED_FROM_BOOT), and the sleep
  period is not counted as downtime because the supply state is known (off).
  With no later boot the end is unknown (END_UNKNOWN).
* Downtime. Between consecutive boots, the logger was not observing from
  its SHUTDOWN record (clean shutdown) or from the last heartbeat recorded
  in its session file (UNCLEAN_PREVIOUS, last_utc_s; resolution about one
  heartbeat interval, so downtime is slightly over-estimated). For storage
  outages reported by STORAGE_RECOVERED, downtime runs from the first
  dropped event record (first_event_drop_utc) to recovery; an outage in
  which nothing was dropped is not downtime, because the RAM buffer held
  every record until the card returned.
"""

from __future__ import annotations

import csv
import io as _io
import re
from dataclasses import dataclass, field
from pathlib import Path

import numpy as np
import pandas as pd

from . import schema
from .intervals import IntervalSet, from_ms, to_ms


@dataclass
class IngestReport:
    event_rows: int = 0
    status_rows: int = 0
    malformed_lines: int = 0
    unplaceable_events: int = 0
    clock_reconstructed: int = 0
    end_inferred: int = 0
    end_unknown: int = 0
    unknown_loggers: list[str] = field(default_factory=list)


@dataclass
class IngestResult:
    outages: pd.DataFrame
    outage_details: pd.DataFrame
    sags: pd.DataFrame
    downtime: pd.DataFrame
    report: IngestReport


def read_firmware_log(source, columns: list[str]) -> tuple[pd.DataFrame, int]:
    """Reads one or more concatenated firmware CSV files.

    Repeated header lines (each rotated file starts with one) are skipped.
    Lines with the wrong number of fields, such as a record truncated by
    power loss, are counted as malformed and dropped.
    """
    if isinstance(source, (str, Path)) and Path(source).exists():
        text = Path(source).read_text(encoding="utf-8")
    else:
        text = str(source)
    rows, malformed = [], 0
    for fields in csv.reader(_io.StringIO(text)):
        if not fields or fields == columns:
            continue
        if len(fields) != len(columns):
            malformed += 1
            continue
        rows.append(fields)
    df = pd.DataFrame(rows, columns=columns)
    return df.replace({"": np.nan}), malformed


def iso(ts: pd.Series) -> pd.Series:
    """UTC timestamps -> 'YYYY-MM-DDTHH:MM:SS.mmmZ' (empty for NaT)."""
    ts = pd.to_datetime(ts, utc=True)
    out = ts.dt.strftime("%Y-%m-%dT%H:%M:%S.%f").str[:-3] + "Z"
    return out.where(ts.notna(), "")


_DETAIL_RE = {
    "reset": re.compile(r"reset=(\w+)"),
    "last_utc_s": re.compile(r"last_utc_s=(-?\d+)"),
    "previous_valid": re.compile(r"previous_valid=(\d)"),
    "since": re.compile(r"unavailable_since_utc=(\S*)"),
    "first_drop": re.compile(r"first_event_drop_utc=(\S*)"),
    "dropped": re.compile(r"records_dropped=(\d+)"),
}


def _detail(series: pd.Series, key: str) -> pd.Series:
    return series.fillna("").str.extract(_DETAIL_RE[key], expand=False)


def _flag_tokens(bits: int) -> set[str]:
    tokens = set()
    for bit, token in schema.FIRMWARE_FLAG_TOKENS.items():
        if bits & bit and token:
            tokens.add(token)
    return tokens


def _prepare_status(status: pd.DataFrame) -> pd.DataFrame:
    st = status.copy()
    st["boot"] = st["boot"].astype(int)
    st["mono_ms"] = st["mono_ms"].astype(np.int64)
    st["utc"] = pd.to_datetime(st["utc"], utc=True, format="ISO8601", errors="coerce")
    # Per-boot clock offset from a CLOCK_SET record, for reconstruction.
    sets = st[st["kind"] == "CLOCK_SET"].copy()
    sets["offset_ms"] = to_ms(sets["utc"]) - sets["mono_ms"].to_numpy() if not sets.empty else []
    offsets = sets.groupby(["logger_id", "boot"])["offset_ms"].first()
    st = st.join(offsets, on=["logger_id", "boot"])
    missing = st["utc"].isna() & st["offset_ms"].notna()
    st.loc[missing, "utc"] = from_ms((st.loc[missing, "offset_ms"] + st.loc[missing, "mono_ms"]).astype(np.int64))
    return st.sort_values(["logger_id", "boot", "mono_ms"]).reset_index(drop=True)


def _boot_table(st: pd.DataFrame) -> pd.DataFrame:
    boots = st[st["kind"] == "BOOT"][["logger_id", "boot", "utc", "detail"]].rename(columns={"utc": "boot_utc"})
    boots["reset"] = _detail(boots["detail"], "reset")
    unclean = st[st["kind"] == "UNCLEAN_PREVIOUS"][["logger_id", "boot", "detail"]].copy()
    unclean["last_utc_s"] = pd.to_numeric(_detail(unclean["detail"], "last_utc_s"), errors="coerce")
    boots = boots.merge(unclean[["logger_id", "boot", "last_utc_s"]], on=["logger_id", "boot"], how="left")
    shut = st[st["kind"] == "SHUTDOWN"].groupby(["logger_id", "boot"])["utc"].last().rename("shutdown_utc")
    last = st.groupby(["logger_id", "boot"])["utc"].max().rename("last_record_utc")
    boots = boots.join(shut, on=["logger_id", "boot"]).join(last, on=["logger_id", "boot"])
    return boots.drop(columns="detail").sort_values(["logger_id", "boot"]).reset_index(drop=True)


def ingest(events_raw: pd.DataFrame, status_raw: pd.DataFrame, registry: pd.DataFrame,
           synthetic: bool = False, malformed: int = 0) -> IngestResult:
    rep = IngestReport(event_rows=len(events_raw), status_rows=len(status_raw), malformed_lines=malformed)
    feeder_of = registry.set_index("logger_id")["feeder_id"]
    extra_tokens = {"SYNTHETIC"} if synthetic else set()

    st = _prepare_status(status_raw)
    boots = _boot_table(st)
    next_boot = boots.copy()
    next_boot["boot"] -= 1  # row for boot b describes boot b+1
    next_boot = next_boot.set_index(["logger_id", "boot"])

    ev = events_raw.copy()
    for c in ("boot", "seq", "duration_ms", "pre_event_sag_ms", "flags"):
        ev[c] = pd.to_numeric(ev[c]).astype(np.int64)
    ev["start_mono_ms"] = ev["start_mono_ms"].astype(np.int64)
    ev["min_rms_v"] = pd.to_numeric(ev["min_rms_v"])
    ev["recovery_ms"] = pd.to_numeric(ev["recovery_ms"])
    ev["start"] = pd.to_datetime(ev["start_utc"], utc=True, format="ISO8601", errors="coerce")
    ev["end"] = pd.to_datetime(ev["end_utc"], utc=True, format="ISO8601", errors="coerce")

    unknown = sorted(set(ev["logger_id"]) - set(feeder_of.index))
    rep.unknown_loggers = unknown
    ev = ev[ev["logger_id"].isin(feeder_of.index)].copy()
    # Quality tokens per event, keyed by row label (kept outside the frame:
    # set-valued cells are fragile across pandas versions).
    tokens = {i: _flag_tokens(int(b)) | extra_tokens for i, b in ev["flags"].items()}

    # Clock reconstruction.
    offsets = st.dropna(subset=["offset_ms"]).groupby(["logger_id", "boot"])["offset_ms"].first()
    ev = ev.join(offsets, on=["logger_id", "boot"])
    fix = ev["start"].isna() & ev["offset_ms"].notna()
    if fix.any():
        start_ms = (ev.loc[fix, "offset_ms"] + ev.loc[fix, "start_mono_ms"]).astype(np.int64)
        ev.loc[fix, "start"] = from_ms(start_ms)
        ev.loc[fix, "end"] = from_ms(start_ms + ev.loc[fix, "duration_ms"])
        for i in ev.index[fix]:
            tokens[i] = (tokens[i] - {"CLOCK_UNVERIFIED"}) | {"CLOCK_RECONSTRUCTED"}
        rep.clock_reconstructed = int(fix.sum())
    rep.unplaceable_events = int(ev["start"].isna().sum())
    ev = ev[ev["start"].notna()].copy()

    # End inference for interruptions truncated by a battery shutdown.
    inferred_sleep: list[tuple[str, int]] = []
    ev["end_final"] = ev["end"]
    for i in ev.index[(ev["event_type"] == "INTERRUPTION") & (ev["end_reason"] == "SHUTDOWN")]:
        key = (ev.at[i, "logger_id"], int(ev.at[i, "boot"]))
        nb = next_boot["boot_utc"].get(key, pd.NaT) if key in next_boot.index else pd.NaT
        if pd.notna(nb):
            ev.at[i, "end_final"] = nb
            tokens[i] = tokens[i] | {"END_INFERRED_FROM_BOOT"}
            inferred_sleep.append(key)
            rep.end_inferred += 1
        else:
            ev.at[i, "end_final"] = pd.NaT
            tokens[i] = tokens[i] | {"END_UNKNOWN"}
            rep.end_unknown += 1
    truncated_sag = (ev["event_type"] == "SAG") & (ev["end_reason"] == "SHUTDOWN")
    for i in ev.index[truncated_sag]:
        tokens[i] = tokens[i] | {"END_UNKNOWN"}

    ev["event_id"] = (ev["logger_id"] + "-B" + ev["boot"].map("{:04d}".format)
                      + "-E" + ev["seq"].map("{:05d}".format))
    ev["feeder_id"] = ev["logger_id"].map(feeder_of)
    ev["flag"] = [schema.join_tokens(tokens[i]) for i in ev.index]

    intr = ev[ev["event_type"] == "INTERRUPTION"].sort_values(["logger_id", "start"])
    dur_s = (intr["end_final"] - intr["start"]).dt.total_seconds()
    outages = pd.DataFrame({
        "event_id": intr["event_id"],
        "logger_id": intr["logger_id"],
        "feeder_id": intr["feeder_id"],
        "start_timestamp": iso(intr["start"]),
        "end_timestamp": iso(intr["end_final"]),
        "duration_seconds": dur_s.round(3),
        "minimum_voltage": intr["min_rms_v"].round(1),
        "event_type": dur_s.map(_interruption_type),
        "data_quality_flag": intr["flag"],
    })[schema.OUTAGE_COLUMNS]
    details = pd.DataFrame({
        "event_id": intr["event_id"],
        "pre_event_sag_ms": intr["pre_event_sag_ms"],
        "recovery_ms": intr["recovery_ms"],
        "end_reason": intr["end_reason"],
        "firmware_flags": intr["flags"],
    })[schema.OUTAGE_DETAIL_COLUMNS]

    sg = ev[ev["event_type"] == "SAG"].sort_values(["logger_id", "start"])
    vmin = sg["min_rms_v"].round(1)
    sags = pd.DataFrame({
        "event_id": sg["event_id"],
        "logger_id": sg["logger_id"],
        "feeder_id": sg["feeder_id"],
        "start_timestamp": iso(sg["start"]),
        "duration_ms": sg["duration_ms"],
        "minimum_rms_voltage": vmin,
        "sag_depth_percentage": (100.0 * (schema.NOMINAL_VOLTAGE_V - vmin) / schema.NOMINAL_VOLTAGE_V).round(2),
        "data_quality_flag": sg["flag"],
    })[schema.SAG_COLUMNS]

    downtime = _downtime(st, boots, set(inferred_sleep), extra_tokens)
    return IngestResult(outages.reset_index(drop=True), details.reset_index(drop=True),
                        sags.reset_index(drop=True), downtime, rep)


def _interruption_type(seconds: float) -> str:
    if pd.isna(seconds):
        return "interruption_unknown_duration"
    if seconds <= 3:
        return "interruption_momentary"
    if seconds <= 60:
        return "interruption_temporary"
    return "interruption_sustained"


def _downtime(st: pd.DataFrame, boots: pd.DataFrame, inferred_sleep: set, extra_tokens: set) -> pd.DataFrame:
    rows = []
    for logger_id, grp in boots.groupby("logger_id"):
        grp = grp.sort_values("boot").reset_index(drop=True)
        for k in range(len(grp) - 1):
            cur, nxt = grp.iloc[k], grp.iloc[k + 1]
            end = nxt["boot_utc"]
            if pd.isna(end):
                continue
            if (logger_id, int(cur["boot"])) in inferred_sleep:
                continue  # asleep with the supply off: interruption, not downtime
            if pd.notna(cur["shutdown_utc"]):
                start, cause = cur["shutdown_utc"], "clean_shutdown"
            elif pd.notna(nxt["last_utc_s"]) and nxt["last_utc_s"] > 0:
                start, cause = pd.Timestamp(int(nxt["last_utc_s"]), unit="s", tz="UTC"), "unclean_reset"
            else:
                start, cause = cur["last_record_utc"], "unknown"
            if pd.notna(start) and end > start:
                rows.append((logger_id, start, end, cause))
    # Storage outages: records were buffered in RAM while the card was
    # unavailable; only from the first dropped *event* record onwards is the
    # event record incomplete, so that is where downtime starts.
    rec = st[st["kind"] == "STORAGE_RECOVERED"]
    first_drop = pd.to_datetime(_detail(rec["detail"], "first_drop").replace("", np.nan), utc=True,
                                format="ISO8601", errors="coerce")
    for logger_id, end, start in zip(rec["logger_id"], rec["utc"], first_drop):
        if pd.notna(start) and pd.notna(end) and end > start:
            rows.append((logger_id, start, end, "storage_failure"))

    out_rows = []
    for logger_id in sorted({r[0] for r in rows}):
        mine = [r for r in rows if r[0] == logger_id]
        merged = IntervalSet(to_ms([r[1] for r in mine]), to_ms([r[2] for r in mine]))
        for s, e in zip(merged.starts, merged.ends):
            causes = sorted({r[3] for r in mine if to_ms([r[1]])[0] < e and to_ms([r[2]])[0] > s})
            out_rows.append({
                "logger_id": logger_id,
                "start_timestamp": from_ms([s])[0],
                "end_timestamp": from_ms([e])[0],
                "cause": causes[0] if len(causes) == 1 else "unknown",
                "data_quality_flag": schema.join_tokens(extra_tokens),
            })
    df = pd.DataFrame(out_rows, columns=schema.DOWNTIME_COLUMNS)
    if not df.empty:
        df["start_timestamp"] = iso(df["start_timestamp"])
        df["end_timestamp"] = iso(df["end_timestamp"])
    return df


def uptime_percentage(registry: pd.DataFrame, downtime: pd.DataFrame) -> pd.Series:
    """Observed share of each logger's installation period, in percent."""
    values = {}
    for r in registry.itertuples(index=False):
        if pd.isna(r.installation_date) or pd.isna(r.removal_date):
            values[r.logger_id] = np.nan
            continue
        installed = IntervalSet(to_ms([r.installation_date]), to_ms([r.removal_date]))
        dt = downtime[downtime["logger_id"] == r.logger_id]
        down = IntervalSet.from_frame(dt, "start_timestamp", "end_timestamp") if not dt.empty else IntervalSet.empty()
        observed = installed.difference(down)
        values[r.logger_id] = round(100.0 * observed.total_ms() / installed.total_ms(), 2)
    return registry["logger_id"].map(values)
