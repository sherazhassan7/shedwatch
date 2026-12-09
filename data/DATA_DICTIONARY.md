# Data dictionary

This file is the authoritative description of every table in `data/`. The machine-readable counterpart is `analysis/shedwatch_analysis/schema.py`. The loaders reject any table whose header differs from the one given here.

## Conventions

| Item | Convention |
|---|---|
| Encoding | UTF-8, comma-separated, one header row, `\n` line endings |
| Instants | ISO 8601 in UTC with millisecond precision and a `Z` suffix, e.g. `2030-06-03T09:12:44.120Z` |
| Calendar dates | ISO 8601 `YYYY-MM-DD` |
| Local clock times | `HH:MM`, 24-hour, in the zone named by the row (schedules only; normally `Asia/Karachi`, PKT, UTC+05:00, no daylight saving time) |
| Units | SI: voltage in volts (V), durations in seconds (s) or milliseconds (ms) as the column name states, percentages of the 230 V nominal |
| Missing values | empty field |
| Intervals | half-open, [start, end) |

## Identifiers

| Identifier | Format | Example | Notes |
|---|---|---|---|
| `logger_id` | `[A-Z0-9-]{1,15}` | `SW-L07` | Written by the firmware from `/CONFIG.TXT`. Field loggers use `SW-L01` … `SW-L14`. |
| `feeder_id` | `[A-Z0-9-]{1,15}` | `F03` | Anonymised feeder label (`F01` … `F06`). The mapping to utility feeder names is not published (data/README.md, *Privacy*). |
| `event_id` | `<logger_id>-B<boot:4>-E<seq:5>` | `SW-L07-B0012-E00341` | `boot` is the logger's boot counter (kept in ESP32 flash, so it survives SD-card swaps); `seq` numbers events within a boot session, starting at 1. Unique across the dataset. |
| `schedule_id` | `[A-Z0-9-]{1,15}` | `S0042` | One row per schedule rule. |

Every synthetic identifier starts with `SYN-`; no field identifier does.

## Curated tables

### `loggers.csv` (logger registry)

| Column | Type | Unit | Constraints | Meaning |
|---|---|---|---|---|
| `logger_id` | string | | unique | Logger identifier. |
| `feeder_id` | string | | required | Feeder the logger's socket is supplied from, as established at installation (docs/INSTALLATION.md). |
| `installation_date` | instant or date | UTC | required | Start of observation: when the logger was first left recording. |
| `removal_date` | instant or date | UTC | ≥ installation; empty while active | End of observation. |
| `uptime_percentage` | float | % | 0–100 | Observed share of the installation period (installation to removal minus downtime), computed by `ingest.uptime_percentage`. |
| `firmware_version` | string | | | Firmware version reported in the logger's `BOOT` records. |
| `status` | enum | | `active`, `completed`, `removed_early`, `failed`, `unknown` | Deployment outcome. |

### `events/outages.csv` (interruption records)

One row per interruption recorded by one logger.

| Column | Type | Unit | Constraints | Meaning |
|---|---|---|---|---|
| `event_id` | string | | unique | See *Identifiers*. |
| `logger_id` | string | | in registry | Recording logger. |
| `feeder_id` | string | | equals registry value | Feeder of the recording logger. |
| `start_timestamp` | instant | UTC | required | First half-cycle with RMS voltage below the interruption threshold (10 % of 230 V = 23 V). |
| `end_timestamp` | instant | UTC | ≥ start; empty only with `END_UNKNOWN` | Restoration: first half-cycle back above 12 % (27.6 V), or the inferred end (see `END_INFERRED_FROM_BOOT`). |
| `duration_seconds` | float | s | = end − start (±1 s) | Interruption duration. |
| `minimum_voltage` | float | V | 0 ≤ v < 27.6 | Lowest one-cycle RMS voltage during the interruption. |
| `event_type` | enum | | see below | Duration category, IEEE Std 1159-2019. |
| `data_quality_flag` | string | | `OK` or tokens | See *Data-quality flags*. |

`event_type` values:

| Value | Duration |
|---|---|
| `interruption_momentary` | ≤ 3 s |
| `interruption_temporary` | > 3 s and ≤ 60 s |
| `interruption_sustained` | > 60 s |
| `interruption_unknown_duration` | end not observed |

IEEE Std 1366 counts an interruption as sustained only when it lasts more than 5 min. The schedule comparison uses that boundary (`schema.SUSTAINED_INTERRUPTION_S = 300`), and the analysis always states which convention applies.

### `events/outage_details.csv` (firmware detail per interruption)

| Column | Type | Unit | Meaning |
|---|---|---|---|
| `event_id` | string | | Key into `outages.csv` (one-to-one). |
| `pre_event_sag_ms` | integer | ms | Time between the voltage falling below the sag threshold and falling below the interruption threshold. About one cycle (≤ 20 ms) for a step change. |
| `recovery_ms` | integer | ms | Time from restoration (above 27.6 V) to recovery above the sag-end threshold (211.6 V). Empty when recovery was not observed (`RECOVERY_TIMEOUT`, `SHUTDOWN`). |
| `end_reason` | enum | | `RECOVERED`, `RECOVERY_TIMEOUT`, `SUPERSEDED`, `SHUTDOWN` (firmware/src/events.h). |
| `firmware_flags` | integer | | Raw firmware event-flag bit field (see *Firmware flag bits*). |

### `events/sags.csv` (voltage sag records)

| Column | Type | Unit | Constraints | Meaning |
|---|---|---|---|---|
| `event_id` | string | | unique | See *Identifiers*. |
| `logger_id` | string | | in registry | Recording logger. |
| `feeder_id` | string | | equals registry value | Feeder of the recording logger. |
| `start_timestamp` | instant | UTC | required | First half-cycle with RMS voltage below 90 % of 230 V (207 V). |
| `duration_ms` | integer | ms | ≥ 10 | Until the voltage recovers above 92 % (211.6 V). Sags shorter than 20 ms are not recorded. |
| `minimum_rms_voltage` | float | V | 0 ≤ v < 207 | Lowest one-cycle RMS voltage (residual voltage). Below 23 V only with `RECLASSIFIED`. |
| `sag_depth_percentage` | float | % | = 100 × (230 − v) / 230 (±0.1) | Depth below nominal. Residual voltage in % is 100 − depth. |
| `data_quality_flag` | string | | `OK` or tokens | See *Data-quality flags*. |

### `events/downtime.csv` (logger not observing)

| Column | Type | Constraints | Meaning |
|---|---|---|---|
| `logger_id` | string | in registry | Logger. |
| `start_timestamp` | instant (UTC) | required | Start of the period without observation. |
| `end_timestamp` | instant (UTC) | > start | End of the period. |
| `cause` | enum | see below | Why the logger was not observing. |
| `data_quality_flag` | string | `OK` or tokens | See *Data-quality flags*. |

`cause` values:

| Value | Meaning | Start of the period |
|---|---|---|
| `unclean_reset` | watchdog, brown-out or power-on reset without clean shutdown | last heartbeat recorded in the session file |
| `clean_shutdown` | shutdown while the supply was present | the `SHUTDOWN` record |
| `storage_failure` | SD card unavailable and buffers full | first dropped event record |
| `maintenance` | removed or serviced on purpose | field log |
| `unknown` | overlapping or undetermined causes | not determined |

A battery shutdown during an interruption is **not** downtime: the supply state is known (off) until the next boot.

### `schedules/schedules.csv` (posted load-shedding schedules)

One row per schedule rule. A row is admissible only with complete provenance; see `schedules/README.md`.

| Column | Type | Constraints | Meaning |
|---|---|---|---|
| `schedule_id` | string | unique | Rule identifier. |
| `feeder_id` | string | required | Feeder the rule applies to (anonymised as in `loggers.csv`). |
| `source` | string | required | Publisher and channel, e.g. distribution company website or official social-media account. |
| `source_reference` | string | required | URL, archive URL, or the file name of the archived capture. |
| `publication_date` | date | required | Date the notice was published. |
| `retrieval_date` | date | ≥ publication | Date the notice was captured for this project. |
| `applicable_from` | date | required | First local date the rule applies to. |
| `applicable_to` | date | ≥ from | Last local date the rule applies to. |
| `days_of_week` | string | `DAILY`, a range (`MON-SAT`), or a list (`MON\|WED\|FRI`) | Days within the period on which the window applies. On other days of the period the notice schedules no interruption. |
| `window_start_local` | `HH:MM` | | Scheduled start, local time. |
| `window_end_local` | `HH:MM` | ≠ start | Scheduled end, local time. An end not after the start means the window ends on the next day. |
| `timezone` | IANA name | valid zone | Normally `Asia/Karachi`. |
| `notes` | string | | Free text, e.g. "superseded from 2030-06-10 by SYN-S02". |

Where two rules for the same feeder cover the same local date, the rule with the later `publication_date` applies to that date.

## Data-quality flags

`data_quality_flag` holds `OK`, or one or more of the following tokens joined with `|`, sorted alphabetically.

| Token | Meaning |
|---|---|
| `OK` | No known issue. Never combined with other tokens. |
| `SYNTHETIC` | Generated by `data/synthetic/generate_synthetic.py`; not a field observation. |
| `CLOCK_UNVERIFIED` | Logged while the real-time clock was not trusted; the timestamp may be wrong. |
| `CLOCK_RECONSTRUCTED` | Timestamp reconstructed from monotonic time and a later `CLOCK_SET` record in the same boot session. |
| `END_INFERRED_FROM_BOOT` | The logger shut down on low battery during the interruption; the end is the next boot (supply restored). |
| `END_UNKNOWN` | The end was not observed and could not be inferred. |
| `DATA_GAP` | The sample stream was interrupted while the event was open. |
| `INVALID_WINDOWS` | Some measurement windows during the event were invalid (front-end or ADC fault). |
| `CLIPPING` | The ADC input left its linear range during the event. |
| `SUPPLY_MISMATCH` | The logger's own adapter stayed powered for more than 1 s while an interruption was measured: the sensor and the adapter may be on different circuits, or the sensing path failed. |
| `RECOVERY_INCOMPLETE` | After the interruption the voltage did not recover above 211.6 V within 60 s. |
| `POST_INTERRUPTION` | A sag that continues an incomplete recovery. It starts at the end of the interruption. |
| `RECLASSIFIED` | A below-threshold period shorter than the 20 ms minimum interruption, reported as a sag. |
| `FEEDER_DERIVED` | Written from a feeder-level field record, once for each logger that was recording on the feeder, with the feeder's timestamps (`analysis/build_curated_tables.py`). |

## Firmware flag bits

`outage_details.firmware_flags` keeps the firmware's bit field. Ingest maps the bits to tokens as follows (firmware/src/events.h):

| Bit | Firmware name | Token |
|---|---|---|
| 0 | `kEventInvalidData` | `INVALID_WINDOWS` |
| 1 | `kEventDataGap` | `DATA_GAP` |
| 2 | `kEventClipping` | `CLIPPING` |
| 3 | `kEventClockInvalid` | `CLOCK_UNVERIFIED` (replaced by `CLOCK_RECONSTRUCTED` where reconstruction succeeds) |
| 4 | `kEventTruncated` | resolved during ingest into `END_INFERRED_FROM_BOOT` or `END_UNKNOWN` |
| 5 | `kEventRecoveryIncomplete` | `RECOVERY_INCOMPLETE` |
| 6 | `kEventPostInterruption` | `POST_INTERRUPTION` |
| 7 | `kEventSupplyMismatch` | `SUPPLY_MISMATCH` |
| 8 | `kEventReclassified` | `RECLASSIFIED` |

## Raw firmware logs (log schema version 1)

The logger writes three CSV streams to `/SWLOG/` on its microSD card. Files are named `<stream><YYMMDD><part>.CSV` by UTC date (e.g. `E2503140.CSV`), or `<stream>B<boot:5><part>.CSV` (e.g. `EB000420.CSV`) while the clock is invalid. Each file starts with its header row; a new part begins at 4 MiB.

### Event stream (`E…CSV`)

`logger_id,boot,seq,event_type,start_utc,end_utc,start_mono_ms,duration_ms,min_rms_v,residual_pct,pre_event_sag_ms,recovery_ms,duration_class,end_reason,flags`

* `event_type`: `SAG` or `INTERRUPTION`.
* `start_utc`, `end_utc`: empty while the clock is invalid.
* `start_mono_ms`: milliseconds since boot, from the 64-bit `esp_timer`.
* `residual_pct`: minimum RMS voltage as a percentage of 230 V.
* `duration_class`: IEEE 1159 category. Sags are `instantaneous` (≤ 600 ms), `momentary` (≤ 3 s), `temporary` (≤ 60 s) or `long_duration`; interruptions are `momentary`, `temporary` or `sustained`.

### Status stream (`S…CSV`)

`logger_id,boot,utc,mono_ms,kind,supply,vbat_v,clock,frames_valid,frames_invalid,frames_dropped,storage_errors,records_dropped,detail`

| `kind` | Written when | `detail` |
|---|---|---|
| `BOOT` | every start | `fw=<version> schema=<n> reset=<reason> clock=<status> gain=<V/mV>` |
| `UNCLEAN_PREVIOUS` | the previous session did not end with a clean shutdown | `boot <n> ended without clean shutdown; last_utc_s=<epoch>` |
| `SESSION_NEW` | the card has no session file (new or replaced card) | |
| `SESSION_MISMATCH` | the card's session belongs to another boot sequence | |
| `CONFIG_WARNING` | `/CONFIG.TXT` missing or invalid | reason |
| `CALIBRATION_DEFAULT` | no calibration in `/CONFIG.TXT` | readings use the nominal design gain |
| `FAULT` | NVS unavailable, or the ADC sampler failed to start | reason |
| `SUPPLY` | the logger's own supply state changed | `from <previous state>` |
| `HEARTBEAT` | every 60 s | `state=… urms=… valid=… suppressed=… missed_ticks=…` |
| `CLOCK_SET` / `CLOCK_SET_REJECTED` | serial `T<epoch>` command | `source=SERIAL previous_valid=<0/1> offset_ms=<step>` |
| `CLOCK_ALIGN` | hourly RTC comparison stepped the clock by more than 50 ms | `step_ms=<n>` |
| `CLOCK_STATUS` | clock status changed | new status |
| `STORAGE_RECOVERED` | the card is usable again after a failure | `unavailable_since_utc=… first_event_drop_utc=… records_dropped=<n>` |
| `SHUTDOWN` | graceful shutdown on critical battery | reason |

* `supply`: `UNKNOWN`, `EXTERNAL`, `BATTERY`, `BATTERY_LOW` or `BATTERY_CRITICAL`.
* `clock`: `VALID`, `NOT_SET`, `OUT_OF_RANGE`, `DEVICE_ERROR`, `NOT_TICKING` or `UNKNOWN`.

### Minute-summary stream (`M…CSV`)

`logger_id,boot,start_utc,start_mono_ms,windows_valid,windows_invalid,vrms_min,vrms_mean,vrms_max,freq_hz,flags`

One row per 60 s, built from 300 ten-cycle (200 ms) RMS values: minimum, mean and maximum in volts, and the mean frequency estimate in hertz. Flag bits: 0 clipping, 1 data gap, 2 partial (emitted early at shutdown). The curated tables do not yet use this stream; it is kept for steady-state voltage analysis.

### `/CONFIG.TXT` (per-logger configuration, read at boot)

```
logger_id=SW-L07
gain_v_per_mv=0.406600
quadratic_v_per_mv2=0.000000000
noise_floor_mv=3.00
```

Keys other than these four are rejected; lines starting with `#` are comments. See firmware/docs/CALIBRATION.md.
