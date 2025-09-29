"""Raw firmware logs -> curated tables, including every inference rule in ingest.py.

The fixture below is a hand-written log of one logger (T-L01) over one day:

  boot 1  powered on 00:00Z; an interruption starts 02:00Z; the battery runs
          out and the logger shuts down cleanly at 06:00Z while the supply is
          still off.
  boot 2  deep-sleep wake when the supply returns at 08:00Z; a sag at 09:00Z.
  boot 3  brown-out reset; the last heartbeat before it was at 11:59:30Z; the
          RTC is invalid after the reset until a technician sets the clock at
          12:30Z. An interruption at 12:10Z is logged with monotonic time only.
          The SD card fails; event records are dropped from 19:00Z until the
          card recovers at 20:00Z.
"""

from __future__ import annotations

import pandas as pd
import pytest

from shedwatch_analysis import schema
from shedwatch_analysis.ingest import ingest, read_firmware_log, uptime_percentage

EVENT_HEADER = ",".join(schema.FIRMWARE_EVENT_COLUMNS)
STATUS_HEADER = ",".join(schema.FIRMWARE_STATUS_COLUMNS)

# CLOCK_SET in boot 3 at mono 1 790 350 ms = 12:30:00Z, so boot 3 started
# (mono 350) at 12:00:10Z and mono 590 350 is 12:10:00Z.
STATUS_LOG = f"""{STATUS_HEADER}
T-L01,1,2030-01-01T00:00:00.000Z,350,BOOT,UNKNOWN,4.050,VALID,0,0,0,0,0,fw=0.1.0 schema=1 reset=POWERON clock=VALID gain=0.57980
T-L01,1,2030-01-01T02:00:00.250Z,7200600,SUPPLY,BATTERY,3.950,VALID,0,0,0,0,0,from EXTERNAL
T-L01,1,2030-01-01T06:00:00.000Z,21600350,SHUTDOWN,BATTERY_CRITICAL,3.280,VALID,0,0,0,0,0,battery critical
{STATUS_HEADER}
T-L01,2,2030-01-01T08:00:00.000Z,350,BOOT,UNKNOWN,4.000,VALID,0,0,0,0,0,fw=0.1.0 schema=1 reset=DEEPSLEEP clock=VALID gain=0.57980
T-L01,2,2030-01-01T11:59:30.000Z,14370350,HEARTBEAT,EXTERNAL,4.050,VALID,0,0,0,0,0,state=NORMAL
T-L01,3,,350,BOOT,UNKNOWN,4.050,NOT_SET,0,0,0,0,0,fw=0.1.0 schema=1 reset=BROWNOUT clock=NOT_SET gain=0.57980
T-L01,3,,390,UNCLEAN_PREVIOUS,UNKNOWN,4.050,NOT_SET,0,0,0,0,0,boot 2 ended without clean shutdown; last_utc_s=1893499170
T-L01,3,2030-01-01T12:30:00.000Z,1790350,CLOCK_SET,EXTERNAL,4.050,VALID,0,0,0,0,0,source=SERIAL previous_valid=0 offset_ms=0
T-L01,3,2030-01-01T20:00:00.000Z,28790350,STORAGE_RECOVERED,EXTERNAL,4.050,VALID,0,0,0,1,0,unavailable_since_utc=2030-01-01T18:00:00.000Z first_event_drop_utc=2030-01-01T19:00:00.000Z records_dropped=5
T-L01,3,2030-01-01T20:00:00.5
"""

EVENT_LOG = f"""{EVENT_HEADER}
T-L01,1,1,INTERRUPTION,2030-01-01T02:00:00.000Z,2030-01-01T06:00:00.000Z,7200350,14400000,0.4,0.17,10,,sustained,SHUTDOWN,16
{EVENT_HEADER}
T-L01,2,1,SAG,2030-01-01T09:00:00.000Z,2030-01-01T09:00:00.120Z,3600350,120,180.0,78.26,0,,instantaneous,RECOVERED,0
T-L01,3,1,INTERRUPTION,,,590350,300000,1.1,0.48,10,40,sustained,RECOVERED,8
"""


@pytest.fixture()
def registry() -> pd.DataFrame:
    return pd.DataFrame({
        "logger_id": ["T-L01"],
        "feeder_id": ["T-F01"],
        "installation_date": [pd.Timestamp("2030-01-01T00:00:00Z")],
        "removal_date": [pd.Timestamp("2030-01-02T00:00:00Z")],
    })


@pytest.fixture()
def result(registry):
    ev, bad_e = read_firmware_log(EVENT_LOG, schema.FIRMWARE_EVENT_COLUMNS)
    st, bad_s = read_firmware_log(STATUS_LOG, schema.FIRMWARE_STATUS_COLUMNS)
    return ingest(ev, st, registry, malformed=bad_e + bad_s)


def test_reader_skips_repeated_headers_and_counts_truncated_lines():
    st, bad = read_firmware_log(STATUS_LOG, schema.FIRMWARE_STATUS_COLUMNS)
    assert len(st) == 9
    assert bad == 1  # the record cut off by power loss
    assert st["utc"].isna().sum() == 2


def test_reader_accepts_a_file_path(tmp_path):
    path = tmp_path / "E2501010.CSV"
    path.write_text(EVENT_LOG, encoding="utf-8")
    ev, bad = read_firmware_log(path, schema.FIRMWARE_EVENT_COLUMNS)
    assert len(ev) == 3 and bad == 0


def test_report_counts(result):
    r = result.report
    assert (r.event_rows, r.status_rows, r.malformed_lines) == (3, 9, 1)
    assert r.clock_reconstructed == 1
    assert r.end_inferred == 1
    assert r.end_unknown == 0
    assert r.unplaceable_events == 0
    assert r.unknown_loggers == []


def test_event_ids_and_feeder_mapping(result):
    assert list(result.outages["event_id"]) == ["T-L01-B0001-E00001", "T-L01-B0003-E00001"]
    assert list(result.sags["event_id"]) == ["T-L01-B0002-E00001"]
    assert set(result.outages["feeder_id"]) == {"T-F01"}
    assert list(result.outages.columns) == schema.OUTAGE_COLUMNS
    assert list(result.sags.columns) == schema.SAG_COLUMNS
    assert list(result.outage_details.columns) == schema.OUTAGE_DETAIL_COLUMNS
    assert list(result.downtime.columns) == schema.DOWNTIME_COLUMNS


def test_end_inferred_from_next_boot_after_battery_shutdown(result):
    o = result.outages.set_index("event_id").loc["T-L01-B0001-E00001"]
    assert o["start_timestamp"] == "2030-01-01T02:00:00.000Z"
    assert o["end_timestamp"] == "2030-01-01T08:00:00.000Z"
    assert o["duration_seconds"] == pytest.approx(6 * 3600)
    assert o["event_type"] == "interruption_sustained"
    assert o["data_quality_flag"] == "END_INFERRED_FROM_BOOT"
    d = result.outage_details.set_index("event_id").loc["T-L01-B0001-E00001"]
    assert d["end_reason"] == "SHUTDOWN"
    assert d["firmware_flags"] == 16


def test_clock_reconstructed_from_clock_set(result):
    o = result.outages.set_index("event_id").loc["T-L01-B0003-E00001"]
    assert o["start_timestamp"] == "2030-01-01T12:10:00.000Z"
    assert o["end_timestamp"] == "2030-01-01T12:15:00.000Z"
    assert o["data_quality_flag"] == "CLOCK_RECONSTRUCTED"  # replaces CLOCK_UNVERIFIED


def test_sag_depth_is_derived_from_minimum_voltage(result):
    s = result.sags.iloc[0]
    assert s["minimum_rms_voltage"] == pytest.approx(180.0)
    assert s["sag_depth_percentage"] == pytest.approx(21.74)
    assert s["duration_ms"] == 120
    assert s["data_quality_flag"] == "OK"


def test_downtime_rules(result):
    dt = result.downtime
    # Sleep between boot 1 and 2 is an interruption, not downtime.
    assert list(dt["cause"]) == ["unclean_reset", "storage_failure"]
    assert list(dt["start_timestamp"]) == ["2030-01-01T11:59:30.000Z", "2030-01-01T19:00:00.000Z"]
    assert list(dt["end_timestamp"]) == ["2030-01-01T12:00:10.000Z", "2030-01-01T20:00:00.000Z"]
    assert set(dt["data_quality_flag"]) == {"OK"}


def test_synthetic_token_is_added_to_every_record(registry):
    ev, _ = read_firmware_log(EVENT_LOG, schema.FIRMWARE_EVENT_COLUMNS)
    st, _ = read_firmware_log(STATUS_LOG, schema.FIRMWARE_STATUS_COLUMNS)
    res = ingest(ev, st, registry, synthetic=True)
    for table in (res.outages, res.sags, res.downtime):
        assert table["data_quality_flag"].map(lambda f: "SYNTHETIC" in schema.quality_tokens(f)).all()


def test_end_unknown_without_later_boot(registry):
    status = f"""{STATUS_HEADER}
T-L01,1,2030-01-01T00:00:00.000Z,350,BOOT,UNKNOWN,4.050,VALID,0,0,0,0,0,fw=0.1.0 schema=1 reset=POWERON clock=VALID gain=0.57980
T-L01,1,2030-01-01T06:00:00.000Z,21600350,SHUTDOWN,BATTERY_CRITICAL,3.280,VALID,0,0,0,0,0,battery critical
"""
    events = f"""{EVENT_HEADER}
T-L01,1,1,INTERRUPTION,2030-01-01T02:00:00.000Z,2030-01-01T06:00:00.000Z,7200350,14400000,0.4,0.17,10,,sustained,SHUTDOWN,16
"""
    ev, _ = read_firmware_log(events, schema.FIRMWARE_EVENT_COLUMNS)
    st, _ = read_firmware_log(status, schema.FIRMWARE_STATUS_COLUMNS)
    res = ingest(ev, st, registry)
    o = res.outages.iloc[0]
    assert o["end_timestamp"] == ""
    assert pd.isna(o["duration_seconds"])
    assert o["event_type"] == "interruption_unknown_duration"
    assert o["data_quality_flag"] == "END_UNKNOWN"
    assert res.report.end_unknown == 1


def test_events_without_any_clock_reference_are_dropped_and_counted(registry):
    status = f"""{STATUS_HEADER}
T-L01,1,,350,BOOT,UNKNOWN,4.050,NOT_SET,0,0,0,0,0,fw=0.1.0 schema=1 reset=POWERON clock=NOT_SET gain=0.57980
"""
    events = f"""{EVENT_HEADER}
T-L01,1,1,SAG,,,5000,80,190.0,82.61,0,,instantaneous,RECOVERED,8
X-L99,1,1,SAG,2030-01-01T09:00:00.000Z,2030-01-01T09:00:00.080Z,5000,80,190.0,82.61,0,,instantaneous,RECOVERED,0
"""
    ev, _ = read_firmware_log(events, schema.FIRMWARE_EVENT_COLUMNS)
    st, _ = read_firmware_log(status, schema.FIRMWARE_STATUS_COLUMNS)
    res = ingest(ev, st, registry)
    assert res.sags.empty
    assert res.report.unplaceable_events == 1
    assert res.report.unknown_loggers == ["X-L99"]


def test_storage_outage_without_dropped_events_is_not_downtime(registry):
    status = f"""{STATUS_HEADER}
T-L01,1,2030-01-01T00:00:00.000Z,350,BOOT,UNKNOWN,4.050,VALID,0,0,0,0,0,fw=0.1.0 schema=1 reset=POWERON clock=VALID gain=0.57980
T-L01,1,2030-01-01T20:00:00.000Z,72000350,STORAGE_RECOVERED,EXTERNAL,4.050,VALID,0,0,0,1,0,unavailable_since_utc=2030-01-01T18:00:00.000Z first_event_drop_utc= records_dropped=12
"""
    ev, _ = read_firmware_log(EVENT_HEADER + "\n", schema.FIRMWARE_EVENT_COLUMNS)
    st, _ = read_firmware_log(status, schema.FIRMWARE_STATUS_COLUMNS)
    res = ingest(ev, st, registry)
    assert res.downtime.empty


def test_uptime_percentage(registry):
    dt = pd.DataFrame({
        "logger_id": ["T-L01"],
        "start_timestamp": [pd.Timestamp("2030-01-01T06:00:00Z")],
        "end_timestamp": [pd.Timestamp("2030-01-01T09:00:00Z")],
    })
    assert uptime_percentage(registry, dt).iloc[0] == pytest.approx(87.5)
    empty = dt.iloc[0:0]
    assert uptime_percentage(registry, empty).iloc[0] == pytest.approx(100.0)
