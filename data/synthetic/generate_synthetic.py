#!/usr/bin/env python3
"""Generate the Shedwatch synthetic demonstration dataset.

NOT FIELD DATA. Every value written by this script is invented from the
generative assumptions below, so that the ingest, validation and analysis
code can be exercised end to end. To prevent any confusion with field
observations:

* the dates (June 2030) lie outside the project period on purpose,
* every identifier starts with "SYN-",
* every curated record carries the SYNTHETIC data-quality token,
* the schedules are invented and are not official notices.

Results computed from these files describe this generator, not electricity
supply in Lahore. Run from the repository root:

    python data/synthetic/generate_synthetic.py            # rewrites data/synthetic/
    python data/synthetic/generate_synthetic.py --out DIR  # writes elsewhere

The output is deterministic for a given SEED.
"""

from __future__ import annotations

import sys
from dataclasses import dataclass
from pathlib import Path

import numpy as np
import pandas as pd

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(ROOT / "analysis"))

from shedwatch_analysis import schema  # noqa: E402
from shedwatch_analysis.ingest import ingest, iso, read_firmware_log, uptime_percentage  # noqa: E402
from shedwatch_analysis.intervals import from_ms, to_ms  # noqa: E402
from shedwatch_analysis.io import load_loggers, load_schedules  # noqa: E402
from shedwatch_analysis.schedule import expand_schedules  # noqa: E402

SEED = 20300603
TZ = schema.LOCAL_TIMEZONE
S, MIN, H = 1_000, 60_000, 3_600_000
rng = np.random.default_rng(SEED)

# Relative likelihood of an unscheduled interruption or sag starting in each
# local hour: higher in the afternoon and evening demand peaks (assumption).
HOUR_WEIGHTS = np.array([0.6] * 6 + [1.0] * 7 + [1.8] * 5 + [1.0] + [2.2] * 4 + [1.0], dtype=float)
HOUR_WEIGHTS /= HOUR_WEIGHTS.sum()


@dataclass(frozen=True)
class FeederParams:
    loggers: tuple[str, ...]
    p_occur: float            # probability that a scheduled window is realised
    delay_mu_min: float       # onset delay relative to the scheduled start
    delay_sd_min: float
    overrun_median: float     # realised/scheduled duration ratio (median)
    overrun_sd: float         # lognormal sigma of that ratio
    unscheduled_per_day: float
    momentary_per_day: float
    sag_local_per_logger_day: float
    sag_shared_per_day: float
    long_sag_per_day: float


FEEDERS = {
    "SYN-F01": FeederParams(("SYN-L01", "SYN-L02"), 0.92, 3, 5, 1.10, 0.15, 0.30, 0.15, 0.5, 0.40, 0.00),
    "SYN-F02": FeederParams(("SYN-L03", "SYN-L04"), 0.85, 6, 8, 1.20, 0.25, 0.45, 0.10, 0.7, 0.60, 0.00),
    "SYN-F03": FeederParams(("SYN-L05",), 0.95, 5, 6, 1.30, 0.25, 0.70, 0.20, 1.0, 0.90, 0.15),
}

INSTALL = {  # local (PKT) installation and removal times
    "SYN-L01": ("2030-06-02 10:15", "2030-06-17 10:40"),
    "SYN-L02": ("2030-06-02 11:40", "2030-06-17 11:05"),
    "SYN-L03": ("2030-06-02 13:05", "2030-06-17 12:30"),
    "SYN-L04": ("2030-06-02 14:30", "2030-06-17 13:10"),
    "SYN-L05": ("2030-06-02 16:10", "2030-06-17 14:45"),
}

SCHEDULE_SOURCE = "SYNTHETIC - illustrative schedule, not an official notice"
SCHEDULE_REF = "data/synthetic/generate_synthetic.py"
SCHEDULES = [
    # id, feeder, published, retrieved, from, to, days, start, end, notes
    ("SYN-S01", "SYN-F01", "2030-05-30", "2030-05-31", "2030-06-01", "2030-06-16", "DAILY", "09:00", "11:00",
     "superseded from 2030-06-10 by SYN-S02"),
    ("SYN-S02", "SYN-F01", "2030-06-08", "2030-06-08", "2030-06-10", "2030-06-16", "DAILY", "10:00", "12:00",
     "revised notice"),
    ("SYN-S03", "SYN-F02", "2030-05-30", "2030-05-31", "2030-06-01", "2030-06-11", "MON-SAT", "14:00", "16:00",
     "no window on Sundays"),
    ("SYN-S04", "SYN-F02", "2030-06-13", "2030-06-13", "2030-06-14", "2030-06-16", "DAILY", "14:00", "16:00",
     "2030-06-12 and 2030-06-13 deliberately left without a schedule"),
    ("SYN-S05", "SYN-F03", "2030-05-30", "2030-05-31", "2030-06-01", "2030-06-16", "DAILY", "23:30", "00:30",
     "window crosses midnight"),
]

# Scenario events that exercise specific code paths (local times).
LONG_OUTAGE_F02 = ("2030-06-11 21:40", "2030-06-12 06:55")       # exhausts SYN-L04's degraded cell
RECOVERY_TIMEOUT_F03 = ("2030-06-05 18:10", "2030-06-05 18:52")  # followed by 75 s at ~195 V
LOCAL_OUTAGES = {  # LV-local interruptions seen by one logger only
    "SYN-L02": [("2030-06-06 15:20", "2030-06-06 17:05")],
    "SYN-L03": [("2030-06-14 11:05", "2030-06-14 11:45")],
}
L01_RESET_UTC = "2030-06-05T11:47:10Z"        # watchdog reset, 8 s down
L03_RESET_UTC = "2030-06-09T03:59:50Z"        # reset with RTC oscillator-stop flag set
L03_CLOCK_SET_UTC = "2030-06-10T06:30:00Z"    # technician re-sets the clock
L04_BATTERY_RUNTIME_H = 6.0                   # degraded cell (assumption for the scenario)
L05_STORAGE_FAIL = ("2030-06-07T20:00:00Z", "2030-06-13T09:00:00Z")  # card contact fault, re-seated
EVENT_BUFFER_ROWS = 15                        # ~2 KiB event buffer / ~130 B per row
STATUS_BUFFER_ROWS = 18                       # ~2 KiB status buffer / ~110 B per row


def local_ms(text: str) -> int:
    return int(to_ms([pd.Timestamp(text, tz=TZ)])[0])


def utc_ms(text: str) -> int:
    return int(to_ms([pd.Timestamp(text)])[0])


def iso_ms(ms) -> str:
    return iso(pd.Series(from_ms([int(ms)])))[0]


def local_days(lo: int, hi: int) -> pd.DatetimeIndex:
    first = pd.Timestamp(lo, unit="ms", tz="UTC").tz_convert(TZ).normalize()
    last = pd.Timestamp(hi, unit="ms", tz="UTC").tz_convert(TZ).normalize()
    return pd.date_range(first, last, freq="D")


def random_time_in_day(day: pd.Timestamp) -> int:
    hour = rng.choice(24, p=HOUR_WEIGHTS)
    return int(to_ms([day])[0] + hour * H + rng.uniform(0, H))


# --------------------------------------------------------------- schedules
def write_schedules(out: Path) -> pd.DataFrame:
    df = pd.DataFrame(SCHEDULES, columns=["schedule_id", "feeder_id", "publication_date", "retrieval_date",
                                          "applicable_from", "applicable_to", "days_of_week",
                                          "window_start_local", "window_end_local", "notes"])
    df["source"] = SCHEDULE_SOURCE
    df["source_reference"] = SCHEDULE_REF
    df["timezone"] = TZ
    df = df[schema.SCHEDULE_COLUMNS]
    df.to_csv(out / "schedules.csv", index=False)
    return load_schedules(out / "schedules.csv")


# ----------------------------------------------------------- feeder truth
def feeder_truth(fid: str, windows: pd.DataFrame, lo: int, hi: int) -> pd.DataFrame:
    p = FEEDERS[fid]
    items: list[tuple[int, int, str]] = []
    for w in windows.itertuples(index=False):
        if rng.random() >= p.p_occur:
            continue
        ws, we = int(to_ms([w.window_start])[0]), int(to_ms([w.window_end])[0])
        delay = max(rng.normal(p.delay_mu_min, p.delay_sd_min), -10.0) * MIN
        dur = (we - ws) * rng.lognormal(np.log(p.overrun_median), p.overrun_sd)
        items.append((int(ws + delay), int(ws + delay + dur), "scheduled"))
    # Load management continues on days without a published schedule (F02).
    if fid == "SYN-F02":
        for day in ("2030-06-12", "2030-06-13"):
            s = local_ms(f"{day} 14:00") + int(rng.normal(6, 8) * MIN)
            items.append((s, s + int(2 * H * rng.lognormal(np.log(1.2), 0.2)), "unpublished_regime"))
        items.append((local_ms(LONG_OUTAGE_F02[0]), local_ms(LONG_OUTAGE_F02[1]), "unscheduled"))
    if fid == "SYN-F03":
        items.append((local_ms(RECOVERY_TIMEOUT_F03[0]), local_ms(RECOVERY_TIMEOUT_F03[1]), "unscheduled"))
    for day in local_days(lo, hi):
        for _ in range(rng.poisson(p.unscheduled_per_day)):
            s = random_time_in_day(day)
            dur = float(np.clip(rng.lognormal(np.log(35 * MIN), 0.7), 6 * MIN, 4 * H))
            items.append((s, int(s + dur), "unscheduled"))
    items.sort()
    merged: list[list] = []
    for s, e, origin in items:
        if merged and s <= merged[-1][1]:
            merged[-1][1] = max(merged[-1][1], e)
            if origin == "scheduled":
                merged[-1][2] = "scheduled"
        else:
            merged.append([s, e, origin])
    for day in local_days(lo, hi):
        for _ in range(rng.poisson(p.momentary_per_day)):
            s = random_time_in_day(day)
            e = s + int(rng.uniform(0.3, 2.5) * S)
            if not any(ms <= e and s <= me for ms, me, _ in merged):
                merged.append([s, e, "momentary"])
    df = pd.DataFrame(merged, columns=["start_ms", "end_ms", "origin"])
    df = df[(df["end_ms"] > lo) & (df["start_ms"] < hi)].copy()
    df["start_ms"] = df["start_ms"].clip(lower=lo)
    df["end_ms"] = df["end_ms"].clip(upper=hi)
    df.insert(0, "feeder_id", fid)
    return df.sort_values("start_ms").reset_index(drop=True)


# ------------------------------------------------------------- logger view
def overlaps(s: int, e: int, intervals: list[tuple[int, int]]) -> bool:
    return any(a < e and s < b for a, b in intervals)


def logger_events(lid: str, fid: str, truth: pd.DataFrame, offset: int) -> tuple[list[dict], list[tuple[int, int]]]:
    """Interruptions and sags as the firmware on logger `lid` would report them (true times + clock offset)."""
    events: list[dict] = []
    off_intervals: list[tuple[int, int]] = []
    for r in truth.itertuples(index=False):
        s = r.start_ms + offset + int(rng.normal(0, 300))
        e = r.end_ms + offset + int(rng.normal(0, 300))
        if r.origin == "momentary":
            pre, rec = 10, 10
        elif r.origin == "unscheduled" and rng.random() < 0.5:
            pre, rec = int(rng.uniform(2, 40)) * 10, 10   # fault: voltage collapses over a few cycles
        else:
            pre, rec = 10, 10                              # switching: step change
        if r.origin != "momentary" and rng.random() < 0.25:
            rec = int(rng.uniform(80, 900)) * 10           # depressed voltage after restoration (cold-load pickup)
        events.append({"type": "INTERRUPTION", "start": s, "end": e, "vmin": round(float(rng.uniform(0.0, 2.5)), 1),
                       "pre": pre, "rec": rec, "end_reason": "RECOVERED", "flags": 0})
        off_intervals.append((s, e))
    for a, b in LOCAL_OUTAGES.get(lid, []):
        s, e = local_ms(a) + offset, local_ms(b) + offset
        events.append({"type": "INTERRUPTION", "start": s, "end": e, "vmin": 0.4, "pre": 10, "rec": 10,
                       "end_reason": "RECOVERED", "flags": 0})
        off_intervals.append((s, e))
    if fid == "SYN-F03":
        restored = local_ms(RECOVERY_TIMEOUT_F03[1]) + offset
        for ev in events:
            if abs(ev["end"] - restored) < 5 * S:
                ev.update(rec=-1, end_reason="RECOVERY_TIMEOUT", flags=32)
                events.append({"type": "SAG", "start": ev["end"], "end": ev["end"] + 75 * S, "vmin": 194.6,
                               "pre": 0, "rec": -1, "end_reason": "RECOVERED", "flags": 64})
                break
    return events, off_intervals


def sag_record(start: int, vmin: float, dur_ms: int, flags: int = 0) -> dict:
    return {"type": "SAG", "start": start, "end": start + dur_ms, "vmin": round(vmin, 1), "pre": 0, "rec": -1,
            "end_reason": "RECOVERED", "flags": flags}


def draw_sag() -> tuple[float, int]:
    if rng.random() < 0.06:
        vmin = 230.0 * rng.uniform(0.12, 0.5)           # deep sag (e.g. close-in fault)
    else:
        vmin = 230.0 * (0.895 - 0.30 * rng.beta(1.4, 3.2))
    dur = int(np.clip(rng.lognormal(np.log(90), 0.9), 20, 30_000) // 10 * 10)
    return float(vmin), dur


def feeder_sags(fid: str, lo: int, hi: int, truth: pd.DataFrame, offsets: dict[str, int],
                logger_off: dict[str, list]) -> dict[str, list[dict]]:
    p = FEEDERS[fid]
    out: dict[str, list[dict]] = {lid: [] for lid in p.loggers}
    shared_times: list[int] = []
    for day in local_days(lo, hi):
        shared_times += [random_time_in_day(day) for _ in range(rng.poisson(p.sag_shared_per_day))]
    # Sags shortly before some unscheduled interruptions (assumption: faults
    # often announce themselves with disturbances on the same feeder).
    for r in truth[truth["origin"] == "unscheduled"].itertuples(index=False):
        if rng.random() < 0.4:
            shared_times += [int(r.start_ms - rng.uniform(30, 540) * S) for _ in range(rng.integers(1, 3))]
    for t in shared_times:
        vmin, dur = draw_sag()
        for lid in p.loggers:
            s = t + offsets[lid] + int(rng.normal(0, 40))
            out[lid].append(sag_record(s, vmin + rng.normal(0, 1.5), max(20, dur + int(rng.normal(0, 10)) // 10 * 10)))
    for lid in p.loggers:
        for day in local_days(lo, hi):
            for _ in range(rng.poisson(p.sag_local_per_logger_day)):
                vmin, dur = draw_sag()
                out[lid].append(sag_record(random_time_in_day(day) + offsets[lid], vmin, dur))
            for _ in range(rng.poisson(p.long_sag_per_day)):
                out[lid].append(sag_record(random_time_in_day(day) + offsets[lid], 230 * rng.uniform(0.82, 0.89),
                                           int(rng.uniform(70, 480)) * S))
        # A sag cannot be recorded while the supply is off.
        out[lid] = [x for x in out[lid] if not overlaps(x["start"], x["end"], logger_off[lid])]
    return out


# ------------------------------------------------------------ firmware rows
def duration_class(etype: str, ms: int) -> str:
    if ms < 10:
        return "below_half_cycle"
    if etype == "SAG":
        return "instantaneous" if ms <= 600 else "momentary" if ms <= 3000 else "temporary" if ms <= 60000 else "long_duration"
    return "momentary" if ms <= 3000 else "temporary" if ms <= 60000 else "sustained"


@dataclass
class Boot:
    number: int
    start: int                     # true-UTC ms of BOOT record (logger clock)
    reset: str
    clock_valid_from: int | None   # logger-clock ms from which UTC is valid; None = valid throughout
    unclean_last_utc_s: int | None = None


def build_logger_logs(lid: str, fid: str, events: list[dict], install: int, removal: int,
                      offset: int) -> tuple[list[list], list[list]]:
    boots = [Boot(1, install + offset, "POWERON", None)]
    shutdowns: list[tuple[int, int]] = []          # (boot number, time)
    storage_recovered: list[list] = []
    events = sorted(events, key=lambda e: e["start"])

    if lid == "SYN-L01":
        t = utc_ms(L01_RESET_UTC) + offset
        boots.append(Boot(2, t + 8 * S, "TASK_WDT", None, unclean_last_utc_s=(t - 30 * S) // 1000))
    if lid == "SYN-L03":
        t = utc_ms(L03_RESET_UTC) + offset
        boots.append(Boot(2, t + 10 * S, "BROWNOUT", utc_ms(L03_CLOCK_SET_UTC), unclean_last_utc_s=(t - 30 * S) // 1000))
    if lid == "SYN-L04":
        s_true = local_ms(LONG_OUTAGE_F02[0]) + offset
        e_true = local_ms(LONG_OUTAGE_F02[1]) + offset
        shutdown = s_true + int(L04_BATTERY_RUNTIME_H * H) + int(rng.normal(0, 2 * MIN))
        for ev in events:
            if ev["type"] == "INTERRUPTION" and abs(ev["start"] - s_true) < 5 * S:
                ev.update(end=shutdown, rec=-1, end_reason="SHUTDOWN", flags=16)
        shutdowns.append((1, shutdown))
        boots.append(Boot(2, e_true + 1800, "DEEPSLEEP", None))
    # Events cannot be produced while the logger is off.
    down = [(b.unclean_last_utc_s * 1000 if b.unclean_last_utc_s else None, b.start) for b in boots[1:]]
    for i, ev in enumerate(events):
        for a, b in down:
            if a is not None and a < ev["end"] and ev["start"] < b:
                ev["drop"] = "off"

    def boot_of(t: int) -> Boot:
        return [b for b in boots if b.start <= t][-1]

    # Storage failure on SYN-L05: records buffered until the event buffer is full.
    first_drop = None
    if lid == "SYN-L05":
        fail_s, fail_e = utc_ms(L05_STORAGE_FAIL[0]) + offset, utc_ms(L05_STORAGE_FAIL[1]) + offset
        inside = [ev for ev in events if fail_s <= ev["end"] + S < fail_e and not ev.get("drop")]
        for k, ev in enumerate(sorted(inside, key=lambda e: e["end"])):
            if k >= EVENT_BUFFER_ROWS:
                ev["drop"] = "storage"
                if first_drop is None:
                    first_drop = ev["end"] + S
        n_dropped = sum(1 for ev in inside if ev.get("drop"))
        minutes = (fail_e - fail_s) // MIN
        storage_recovered.append([fail_e, f"unavailable_since_utc={iso_ms(fail_s)} first_event_drop_utc="
                                  f"{iso_ms(first_drop) if first_drop else ''} records_dropped={n_dropped + minutes}"])

    # A logger installed while the supply is already off boots on its battery
    # and detects the interruption about 0.6 s after boot (ADC start-up).
    first_valid = install + offset + 600
    for ev in events:
        if ev["start"] < first_valid < ev["end"]:
            ev["start"] = first_valid

    ev_rows: list[list] = []
    seq: dict[int, int] = {}
    for ev in sorted(events, key=lambda e: e["end"]):
        if ev.get("drop") == "off" or ev["start"] < install + offset or ev["end"] > removal + offset:
            continue
        b = boot_of(ev["start"])
        seq[b.number] = seq.get(b.number, 0) + 1  # numbered when released by the detector ...
        if ev.get("drop") == "storage":
            continue                              # ... so a record lost to the card leaves a gap
        dur = int(ev["end"] - ev["start"])
        flags = ev["flags"]
        clock_ok = b.clock_valid_from is None or ev["end"] + S >= b.clock_valid_from
        if not clock_ok:
            flags |= 8
        ev_rows.append([
            lid, b.number, seq[b.number], ev["type"],
            iso_ms(ev["start"]) if clock_ok else "", iso_ms(ev["end"]) if clock_ok else "",
            ev["start"] - b.start + 350, dur, f"{ev['vmin']:.1f}", f"{100 * ev['vmin'] / 230:.2f}",
            ev["pre"], "" if ev["rec"] < 0 or ev["type"] == "SAG" else ev["rec"],
            duration_class(ev["type"], dur), ev["end_reason"], flags,
        ])

    st_rows: list[list] = []

    def status(t: int, kind: str, supply: str, detail: str, vbat: float = 4.05) -> None:
        b = boot_of(t)
        valid = b.clock_valid_from is None or t >= b.clock_valid_from
        st_rows.append([lid, b.number, iso_ms(t) if valid else "", t - b.start + 350, kind, supply, f"{vbat:.3f}",
                        "VALID" if valid else "NOT_SET", 0, 0, 0, 0, 0, detail])

    for b in boots:
        clock = "VALID" if b.clock_valid_from is None else "NOT_SET"
        status(b.start, "BOOT", "UNKNOWN",
               f"fw=0.1.0 schema=1 reset={b.reset} clock={clock} gain=0.5{rng.integers(7850, 8090)}")
        if b.unclean_last_utc_s is not None:
            status(b.start + 40, "UNCLEAN_PREVIOUS", "UNKNOWN",
                   f"boot {b.number - 1} ended without clean shutdown; last_utc_s={b.unclean_last_utc_s}")
        if b.clock_valid_from is not None:
            status(b.clock_valid_from, "CLOCK_SET", "EXTERNAL", "source=SERIAL previous_valid=0 offset_ms=0")
    for ev in events:
        if ev["type"] != "INTERRUPTION" or ev.get("drop") == "off" or ev["end"] - ev["start"] < 1000:
            continue
        status(ev["start"] + 250, "SUPPLY", "BATTERY", "from EXTERNAL", vbat=3.95)
        if ev["end_reason"] != "SHUTDOWN":
            status(ev["end"] + 250, "SUPPLY", "EXTERNAL", "from BATTERY", vbat=3.85)
    for number, t in shutdowns:
        status(t - 50 * MIN, "SUPPLY", "BATTERY_LOW", "from BATTERY", vbat=3.49)
        status(t - 5 * S, "SUPPLY", "BATTERY_CRITICAL", "from BATTERY_LOW", vbat=3.29)
        status(t, "SHUTDOWN", "BATTERY_CRITICAL", "battery critical", vbat=3.28)
    for t, detail in storage_recovered:
        status(t, "STORAGE_RECOVERED", "EXTERNAL", detail)
    # Heartbeats thinned to one per 6 h to keep the example small (firmware: one per minute).
    for t in range(install + offset + 6 * H, removal + offset, 6 * H):
        if not any(a is not None and a <= t < bstart for a, bstart in down) and not (
                lid == "SYN-L04" and shutdowns and shutdowns[0][1] <= t < boots[-1].start):
            status(t, "HEARTBEAT", "EXTERNAL", "state=NORMAL")
    st_rows.sort(key=lambda r: (r[1], r[3]))
    if lid == "SYN-L05":
        # Status records produced during the storage fault share the same fate
        # as events: the first STATUS_BUFFER_ROWS are kept in RAM, later ones dropped.
        fail_s, fail_e = utc_ms(L05_STORAGE_FAIL[0]) + offset, utc_ms(L05_STORAGE_FAIL[1]) + offset
        kept, inside = [], 0
        for row in st_rows:
            t = utc_ms(row[2]) if row[2] else None
            if t is not None and fail_s <= t < fail_e and row[4] != "STORAGE_RECOVERED":
                inside += 1
                if inside > STATUS_BUFFER_ROWS:
                    continue
            kept.append(row)
        st_rows = kept
    return ev_rows, st_rows


# -------------------------------------------------------------------- main
def main(out: Path = HERE) -> None:
    out.mkdir(parents=True, exist_ok=True)
    schedules = write_schedules(out)
    offsets = {lid: int(rng.uniform(-1500, 1500)) for p in FEEDERS.values() for lid in p.loggers}
    registry_rows, truth_frames, all_ev, all_st = [], [], [], []
    for fid, p in FEEDERS.items():
        lo = min(local_ms(INSTALL[l][0]) for l in p.loggers)
        hi = max(local_ms(INSTALL[l][1]) for l in p.loggers)
        windows = expand_schedules(schedules[schedules["feeder_id"] == fid])
        truth = feeder_truth(fid, windows, lo, hi)
        truth_frames.append(truth)
        per_logger_events, per_logger_off = {}, {}
        for lid in p.loggers:
            inst, rem = local_ms(INSTALL[lid][0]), local_ms(INSTALL[lid][1])
            t = truth[(truth["end_ms"] > inst) & (truth["start_ms"] < rem)]
            per_logger_events[lid], per_logger_off[lid] = logger_events(lid, fid, t, offsets[lid])
        sags = feeder_sags(fid, lo, hi, truth, offsets, per_logger_off)
        for lid in p.loggers:
            inst, rem = local_ms(INSTALL[lid][0]), local_ms(INSTALL[lid][1])
            ev_rows, st_rows = build_logger_logs(lid, fid, per_logger_events[lid] + sags[lid], inst, rem, offsets[lid])
            all_ev += ev_rows
            all_st += st_rows
            registry_rows.append({"logger_id": lid, "feeder_id": fid, "installation_date": iso_ms(inst + offsets[lid]),
                                  "removal_date": iso_ms(rem + offsets[lid]), "firmware_version": "0.1.0",
                                  "status": "completed"})

    events = pd.DataFrame(all_ev, columns=schema.FIRMWARE_EVENT_COLUMNS)
    status = pd.DataFrame(all_st, columns=schema.FIRMWARE_STATUS_COLUMNS)
    events.to_csv(out / "example_events.csv", index=False)
    status.to_csv(out / "example_status.csv", index=False)

    registry = pd.DataFrame(registry_rows)
    registry["uptime_percentage"] = ""
    registry = registry[schema.LOGGER_COLUMNS]
    registry.to_csv(out / "loggers.csv", index=False)

    ev_raw, bad_e = read_firmware_log(out / "example_events.csv", schema.FIRMWARE_EVENT_COLUMNS)
    st_raw, bad_s = read_firmware_log(out / "example_status.csv", schema.FIRMWARE_STATUS_COLUMNS)
    result = ingest(ev_raw, st_raw, load_loggers(out / "loggers.csv"), synthetic=True, malformed=bad_e + bad_s)
    result.outages.to_csv(out / "outages.csv", index=False)
    result.outage_details.to_csv(out / "outage_details.csv", index=False)
    result.sags.to_csv(out / "sags.csv", index=False)
    result.downtime.to_csv(out / "downtime.csv", index=False)

    reg = load_loggers(out / "loggers.csv")
    dt = pd.read_csv(out / "downtime.csv")
    for c in ("start_timestamp", "end_timestamp"):
        dt[c] = pd.to_datetime(dt[c], utc=True, format="ISO8601")
    registry["uptime_percentage"] = uptime_percentage(reg, dt).to_numpy()
    registry.to_csv(out / "loggers.csv", index=False)

    truth = pd.concat(truth_frames, ignore_index=True)
    truth_out = pd.DataFrame({
        "feeder_id": truth["feeder_id"],
        "start_timestamp": iso(pd.Series(from_ms(truth["start_ms"]))),
        "end_timestamp": iso(pd.Series(from_ms(truth["end_ms"]))),
        "duration_seconds": ((truth["end_ms"] - truth["start_ms"]) / 1000).round(3),
        "origin": truth["origin"],
    })
    truth_out.to_csv(out / "truth_feeder_interruptions.csv", index=False)

    r = result.report
    print(f"synthetic outages: {len(result.outages)}, sags: {len(result.sags)}, downtime intervals: {len(result.downtime)}")
    print(f"ingest: events={r.event_rows} status={r.status_rows} malformed={r.malformed_lines} "
          f"reconstructed={r.clock_reconstructed} end_inferred={r.end_inferred} end_unknown={r.end_unknown} "
          f"unplaceable={r.unplaceable_events}")


if __name__ == "__main__":
    import argparse

    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--out", type=Path, default=HERE,
                        help="output directory (default: data/synthetic/, next to this script)")
    main(parser.parse_args().out)
