"""Loading curated Shedwatch tables with dtype and timestamp handling.

Timestamps are stored as ISO 8601 UTC strings ("2030-06-03T09:12:44.120Z")
and loaded as timezone-aware pandas timestamps in UTC. Dates in loggers.csv
and schedules.csv are ISO 8601 calendar dates.
"""

from __future__ import annotations

from dataclasses import dataclass
from pathlib import Path

import pandas as pd

from . import schema

REPO_ROOT = Path(__file__).resolve().parents[2]
DATA_DIR = REPO_ROOT / "data"


@dataclass
class Dataset:
    mode: str  # "observed" or "synthetic"
    loggers: pd.DataFrame
    outages: pd.DataFrame
    outage_details: pd.DataFrame
    sags: pd.DataFrame
    downtime: pd.DataFrame
    schedules: pd.DataFrame

    @property
    def is_synthetic(self) -> bool:
        return self.mode == "synthetic"

    @property
    def is_empty(self) -> bool:
        return self.loggers.empty and self.outages.empty and self.sags.empty


def _read(path: Path, columns: list[str]) -> pd.DataFrame:
    if not path.exists():
        return pd.DataFrame({c: pd.Series(dtype="object") for c in columns})
    df = pd.read_csv(path, dtype=str, keep_default_na=False, na_values=[""])
    missing = [c for c in columns if c not in df.columns]
    if missing:
        raise ValueError(f"{path}: missing columns {missing}")
    extra = [c for c in df.columns if c not in columns]
    if extra:
        raise ValueError(f"{path}: unexpected columns {extra}")
    return df[columns]


def _utc(series: pd.Series) -> pd.Series:
    return pd.to_datetime(series, utc=True, format="ISO8601", errors="coerce")


def _date(series: pd.Series) -> pd.Series:
    return pd.to_datetime(series, format="%Y-%m-%d", errors="coerce")


def _num(series: pd.Series) -> pd.Series:
    return pd.to_numeric(series, errors="coerce")


def load_loggers(path: Path) -> pd.DataFrame:
    df = _read(path, schema.LOGGER_COLUMNS)
    # Installation/removal are instants (ISO 8601 UTC) when known to the
    # minute, otherwise dates; both parse to UTC timestamps.
    df["installation_date"] = _utc(df["installation_date"])
    df["removal_date"] = _utc(df["removal_date"])
    df["uptime_percentage"] = _num(df["uptime_percentage"])
    return df


def load_outages(path: Path) -> pd.DataFrame:
    df = _read(path, schema.OUTAGE_COLUMNS)
    df["start_timestamp"] = _utc(df["start_timestamp"])
    df["end_timestamp"] = _utc(df["end_timestamp"])
    df["duration_seconds"] = _num(df["duration_seconds"])
    df["minimum_voltage"] = _num(df["minimum_voltage"])
    return df


def load_outage_details(path: Path) -> pd.DataFrame:
    df = _read(path, schema.OUTAGE_DETAIL_COLUMNS)
    for c in ("pre_event_sag_ms", "recovery_ms", "firmware_flags"):
        df[c] = _num(df[c])
    return df


def load_sags(path: Path) -> pd.DataFrame:
    df = _read(path, schema.SAG_COLUMNS)
    df["start_timestamp"] = _utc(df["start_timestamp"])
    df["duration_ms"] = _num(df["duration_ms"])
    df["minimum_rms_voltage"] = _num(df["minimum_rms_voltage"])
    df["sag_depth_percentage"] = _num(df["sag_depth_percentage"])
    return df


def load_downtime(path: Path) -> pd.DataFrame:
    df = _read(path, schema.DOWNTIME_COLUMNS)
    df["start_timestamp"] = _utc(df["start_timestamp"])
    df["end_timestamp"] = _utc(df["end_timestamp"])
    return df


def load_schedules(path: Path) -> pd.DataFrame:
    df = _read(path, schema.SCHEDULE_COLUMNS)
    for c in ("publication_date", "retrieval_date", "applicable_from", "applicable_to"):
        df[c] = _date(df[c])
    return df


def dataset_paths(mode: str, data_dir: Path = DATA_DIR) -> dict[str, Path]:
    if mode == "observed":
        return {
            "loggers": data_dir / "loggers.csv",
            "outages": data_dir / "events" / "outages.csv",
            "outage_details": data_dir / "events" / "outage_details.csv",
            "sags": data_dir / "events" / "sags.csv",
            "downtime": data_dir / "events" / "downtime.csv",
            "schedules": data_dir / "schedules" / "schedules.csv",
        }
    if mode == "synthetic":
        d = data_dir / "synthetic"
        return {
            "loggers": d / "loggers.csv",
            "outages": d / "outages.csv",
            "outage_details": d / "outage_details.csv",
            "sags": d / "sags.csv",
            "downtime": d / "downtime.csv",
            "schedules": d / "schedules.csv",
        }
    raise ValueError(f"unknown mode {mode!r}")


def load_dataset(mode: str = "auto", data_dir: Path = DATA_DIR) -> Dataset:
    """Loads observed data if present, else the synthetic demonstration set.

    mode="auto" chooses "observed" only when data/loggers.csv has rows.
    """
    if mode == "auto":
        observed_loggers = load_loggers(dataset_paths("observed", data_dir)["loggers"])
        mode = "observed" if not observed_loggers.empty else "synthetic"
    p = dataset_paths(mode, data_dir)
    return Dataset(
        mode=mode,
        loggers=load_loggers(p["loggers"]),
        outages=load_outages(p["outages"]),
        outage_details=load_outage_details(p["outage_details"]),
        sags=load_sags(p["sags"]),
        downtime=load_downtime(p["downtime"]),
        schedules=load_schedules(p["schedules"]),
    )
