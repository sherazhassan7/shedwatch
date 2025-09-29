"""The analysis code and the firmware must agree on thresholds, log formats and flag bits.

These checks read the C++ sources as text; they do not build the firmware.
"""

from __future__ import annotations

import re

import pandas as pd
import pytest

from shedwatch_analysis import schema


@pytest.fixture(scope="module")
def config_h(repo_root) -> str:
    return (repo_root / "firmware" / "include" / "config.h").read_text(encoding="utf-8")


def constant(source: str, name: str) -> float:
    m = re.search(rf"\b{name}\s*=\s*([0-9.]+)[fFuUlL]*\s*;", source)
    assert m, f"{name} not found"
    return float(m.group(1))


def test_event_thresholds_match(config_h):
    assert constant(config_h, "kNominalVoltageV") == schema.NOMINAL_VOLTAGE_V
    assert constant(config_h, "kSagStartPu") == pytest.approx(schema.SAG_START_PU)
    assert constant(config_h, "kInterruptionStartPu") == pytest.approx(schema.INTERRUPTION_START_PU)
    assert constant(config_h, "kHysteresisPu") == pytest.approx(schema.HYSTERESIS_PU)


def test_valid_clock_range_starts_before_project_period(config_h):
    start = pd.Timestamp(int(constant(config_h, "kMinValidEpochS")), unit="s", tz="UTC")
    assert start == pd.Timestamp("2024-01-01T00:00:00Z")
    assert start <= pd.Timestamp("2024-12-01T00:00:00Z")  # monitoring began 1 Dec 2024


def test_log_headers_match_schema(repo_root):
    source = (repo_root / "firmware" / "src" / "logger.cpp").read_text(encoding="utf-8")
    block = re.search(r"kHeaders\[kLogStreamCount\]\s*=\s*\{(.*?)\};", source, re.S).group(1)
    literals = re.findall(r'"([^"]*)"', block)
    event_header, status_header = literals[0] + literals[1], literals[2] + literals[3]
    assert event_header.split(",") == schema.FIRMWARE_EVENT_COLUMNS
    assert status_header.split(",") == schema.FIRMWARE_STATUS_COLUMNS


def test_event_flag_bits_match(repo_root):
    source = (repo_root / "firmware" / "src" / "events.h").read_text(encoding="utf-8")
    bits = {name: 1 << int(shift) for name, shift in re.findall(r"(kEvent\w+)\s*=\s*1u\s*<<\s*(\d+)", source)}
    expected = {
        "kEventInvalidData": "INVALID_WINDOWS",
        "kEventDataGap": "DATA_GAP",
        "kEventClipping": "CLIPPING",
        "kEventClockInvalid": "CLOCK_UNVERIFIED",
        "kEventTruncated": None,
        "kEventRecoveryIncomplete": "RECOVERY_INCOMPLETE",
        "kEventPostInterruption": "POST_INTERRUPTION",
        "kEventSupplyMismatch": "SUPPLY_MISMATCH",
        "kEventReclassified": "RECLASSIFIED",
    }
    assert set(bits) == set(expected)
    for name, token in expected.items():
        assert schema.FIRMWARE_FLAG_TOKENS[bits[name]] == token, name
    assert all(t in schema.QUALITY_TOKENS for t in expected.values() if t)


def test_duration_category_boundaries_match(repo_root):
    source = (repo_root / "firmware" / "src" / "events.cpp").read_text(encoding="utf-8")
    body = re.search(r"const char\* durationCategory\(.*?\n\}", source, re.S).group(0)
    limits = [int(x) for x in re.findall(r"ms <= (\d+)", body)]
    # Sags: 600 ms / 3 s / 60 s; interruptions: 3 s / 60 s (IEEE Std 1159-2019, Table 2).
    assert limits == [600, 3000, 60000, 3000, 60000]
    from shedwatch_analysis.ingest import _interruption_type

    assert _interruption_type(3.0) == "interruption_momentary"
    assert _interruption_type(3.001) == "interruption_temporary"
    assert _interruption_type(60.0) == "interruption_temporary"
    assert _interruption_type(60.001) == "interruption_sustained"
