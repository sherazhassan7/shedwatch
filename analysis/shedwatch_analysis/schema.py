"""Table schemas and controlled vocabularies for Shedwatch data.

The authoritative human-readable description is data/DATA_DICTIONARY.md;
this module is the machine-readable counterpart used by the loaders and
validators. Column order here is the column order on disk.
"""

from __future__ import annotations

NOMINAL_VOLTAGE_V = 230.0
LOCAL_TIMEZONE = "Asia/Karachi"  # PKT, UTC+05:00, no daylight saving time

# Event thresholds used by the firmware (per unit of nominal voltage).
SAG_START_PU = 0.90
INTERRUPTION_START_PU = 0.10
HYSTERESIS_PU = 0.02

# IEEE Std 1366 treats interruptions longer than 5 minutes as sustained for
# reliability indices; IEEE Std 1159 uses 1 minute for its power-quality
# categories. Schedule comparison uses the IEEE 1366 boundary.
SUSTAINED_INTERRUPTION_S = 300.0

LOGGER_COLUMNS = [
    "logger_id",
    "feeder_id",
    "installation_date",
    "removal_date",
    "uptime_percentage",
    "firmware_version",
    "status",
]

OUTAGE_COLUMNS = [
    "event_id",
    "logger_id",
    "feeder_id",
    "start_timestamp",
    "end_timestamp",
    "duration_seconds",
    "minimum_voltage",
    "event_type",
    "data_quality_flag",
]

OUTAGE_DETAIL_COLUMNS = [
    "event_id",
    "pre_event_sag_ms",
    "recovery_ms",
    "end_reason",
    "firmware_flags",
]

SAG_COLUMNS = [
    "event_id",
    "logger_id",
    "feeder_id",
    "start_timestamp",
    "duration_ms",
    "minimum_rms_voltage",
    "sag_depth_percentage",
    "data_quality_flag",
]

DOWNTIME_COLUMNS = [
    "logger_id",
    "start_timestamp",
    "end_timestamp",
    "cause",
    "data_quality_flag",
]

SCHEDULE_COLUMNS = [
    "schedule_id",
    "feeder_id",
    "source",
    "source_reference",
    "publication_date",
    "retrieval_date",
    "applicable_from",
    "applicable_to",
    "days_of_week",
    "window_start_local",
    "window_end_local",
    "timezone",
    "notes",
]

# Raw firmware log headers (firmware/src/logger.cpp, schema version 1).
FIRMWARE_EVENT_COLUMNS = [
    "logger_id",
    "boot",
    "seq",
    "event_type",
    "start_utc",
    "end_utc",
    "start_mono_ms",
    "duration_ms",
    "min_rms_v",
    "residual_pct",
    "pre_event_sag_ms",
    "recovery_ms",
    "duration_class",
    "end_reason",
    "flags",
]

FIRMWARE_STATUS_COLUMNS = [
    "logger_id",
    "boot",
    "utc",
    "mono_ms",
    "kind",
    "supply",
    "vbat_v",
    "clock",
    "frames_valid",
    "frames_invalid",
    "frames_dropped",
    "storage_errors",
    "records_dropped",
    "detail",
]

LOGGER_STATUSES = {"active", "completed", "removed_early", "failed", "unknown"}

OUTAGE_EVENT_TYPES = {
    "interruption_momentary",  # <= 3 s (IEEE 1159)
    "interruption_temporary",  # > 3 s and <= 60 s
    "interruption_sustained",  # > 60 s
    "interruption_unknown_duration",  # end not observed
}

DOWNTIME_CAUSES = {
    "unclean_reset",
    "clean_shutdown",
    "storage_failure",
    "maintenance",
    "unknown",
}

# Data-quality tokens. A record's data_quality_flag is "OK" or one or more
# tokens joined with "|".
QUALITY_TOKENS = {
    "OK",
    "SYNTHETIC",
    "CLOCK_UNVERIFIED",
    "CLOCK_RECONSTRUCTED",
    "END_INFERRED_FROM_BOOT",
    "END_UNKNOWN",
    "DATA_GAP",
    "INVALID_WINDOWS",
    "CLIPPING",
    "SUPPLY_MISMATCH",
    "RECOVERY_INCOMPLETE",
    "POST_INTERRUPTION",
    "RECLASSIFIED",
    "FEEDER_DERIVED",
}

# Firmware EventFlag bits (firmware/src/events.h) -> quality tokens.
FIRMWARE_FLAG_TOKENS = {
    1 << 0: "INVALID_WINDOWS",
    1 << 1: "DATA_GAP",
    1 << 2: "CLIPPING",
    1 << 3: "CLOCK_UNVERIFIED",
    1 << 4: None,  # truncated by shutdown: resolved during ingest
    1 << 5: "RECOVERY_INCOMPLETE",
    1 << 6: "POST_INTERRUPTION",
    1 << 7: "SUPPLY_MISMATCH",
    1 << 8: "RECLASSIFIED",
}

DAYS_OF_WEEK = ("MON", "TUE", "WED", "THU", "FRI", "SAT", "SUN")

SYNTHETIC_PREFIX = "SYN-"


def quality_tokens(flag: str) -> set[str]:
    """Splits a data_quality_flag value into its tokens."""
    if flag is None or (isinstance(flag, float) and flag != flag):
        return set()
    return {t for t in str(flag).split("|") if t}


def join_tokens(tokens: set[str] | list[str]) -> str:
    """Canonical flag string: sorted tokens, 'OK' when empty."""
    clean = sorted(t for t in set(tokens) if t and t != "OK")
    return "|".join(clean) if clean else "OK"
