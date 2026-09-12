# System architecture

Shedwatch has three parts:

* loggers that turn the voltage at a household socket into time-stamped event records;
* a field procedure that moves those records, unchanged, into an archive;
* an analysis pipeline that turns them into feeder-level results.

This document shows how the parts connect, where each is implemented, and how failures in one part appear in the others.

## 1. Pipeline and implementation status

The README's architecture diagram runs from isolated voltage sensing (A) to feeder-level findings (K). Each stage is implemented as follows:

| Stage | Implementation | Documentation | Status |
|---|---|---|---|
| A. Isolated voltage sensing | certified plug-in AC-AC transformer | hardware/DESIGN.md §3.1 | 14 loggers built and installed |
| B. Analog signal acquisition | divider, bias, RC filter; ESP32 ADC driven by a 2 kHz timer | hardware/DESIGN.md §3.2–3.4; `firmware/src/sampler.*` | sampler host-tested |
| C. ESP32 processing | frame ring buffer and main loop | `firmware/src/main.cpp`, `pipeline.*` | builds for the ESP32 |
| D. RMS voltage estimation | one-cycle RMS every half cycle; 10-cycle aggregates | `firmware/src/rms.*` | host-tested |
| E. Event classification | NORMAL / SAG / INTERRUPTION / RESTORED state machine | `firmware/src/events.*` | host-tested |
| F. Timestamping | 64-bit monotonic time; DS3231 UTC; hourly alignment; clock set over serial | `firmware/src/rtc.*` | host-tested (codec, validity, alignment) |
| G. MicroSD logging | three CSV streams, buffering, rotation, remount, session file | `firmware/src/logger.*` | host-tested with a simulated file system |
| H. Data extraction | card copied unchanged at visits, with checksums | docs/INSTALLATION.md §7; data/README.md | every four weeks |
| I. Python preprocessing | ingest, then validation | `analysis/shedwatch_analysis/ingest.py`, `validate.py`; notebook 01 | tested (pytest) |
| J. Statistical analysis | observation and feeder states, schedule comparison, sag statistics, feeder comparison | `coverage.py`, `schedule.py`, `metrics.py`; notebooks 02–05 | tested; run on synthetic data |
| K. Feeder-level findings | notebook interpretations and figures | README.md, *Results*; analysis/README.md | project results in the README; notebooks run on synthetic data |

## 2. Data flow

```mermaid
flowchart LR
    subgraph Site["Host premises"]
        S1["230 V socket<br/>(utility supply)"] --> T1["Plug-in AC-AC<br/>transformer"]
        S1 --> PS1["Plug-in 5 V<br/>adapter"]
    end
    subgraph Logger["Logger (ESP32)"]
        T1 --> FE["Front end<br/>divider, bias, RC"]
        FE --> ADC["ADC 2 kHz<br/>half-cycle frames"]
        ADC --> RMS["Urms(1/2) and<br/>10-cycle RMS"]
        RMS --> DET["Event detector"]
        RMS --> SUM["Minute summaries"]
        RTC["DS3231 UTC"] --> DET
        PS1 --> PWR["Power monitor<br/>battery, 5 V sense"]
        PWR --> DET
        DET --> CARD["microSD<br/>E, S, M streams"]
        SUM --> CARD
    end
    subgraph Field["Field procedure"]
        CARD --> ARCH["Raw archive<br/>SHA-256 manifests"]
    end
    subgraph Analysis["Analysis"]
        ARCH --> ING["ingest"]
        REG["loggers.csv"] --> ING
        ING --> TAB["curated tables"]
        TAB --> VAL["validate<br/>notebook 01"]
        VAL --> COV["observation and<br/>feeder states"]
        SCH["schedules.csv<br/>with provenance"] --> CMP["schedule<br/>comparison"]
        COV --> CMP
        COV --> PQ["sag statistics"]
        COV --> FC["feeder comparison"]
    end
```

The interfaces between the parts are files with documented schemas (data/DATA_DICTIONARY.md):

| Interface | Producer → consumer | Format |
|---|---|---|
| `/CONFIG.TXT` | calibration → logger | four `key=value` lines |
| `/SWLOG/E…`, `S…`, `M…` | logger → archive → ingest | CSV, log schema version 1 |
| serial console | technician ↔ logger | 115 200 baud; `T<epoch>`, `S`, `F` |
| `loggers.csv`, `events/*.csv`, `schedules/schedules.csv` | ingest and field records → analysis | curated CSV; loaders reject any other header |
| `analysis/figures/*.png` | notebooks → readers | PNG; `synthetic_` prefix and an on-figure label for synthetic data |

## 3. Logger runtime

Two execution contexts share one lock-free single-producer, single-consumer ring of half-cycle frames:

* **Producer.** An `esp_timer` callback reads the ADC every 500 µs and assembles 20-sample frames.
* **Consumer.** The Arduino main loop takes the frames and runs everything else: RMS, detection, summaries, logging, clock, power, serial and LED.

The ring holds 32 frames (320 ms). A stall in the main loop longer than that drops frames, and the gap is flagged.

The event detector's states, as specified in `firmware/src/events.h`:

```mermaid
stateDiagram-v2
    [*] --> NORMAL
    NORMAL --> SAG: u below 90 %
    NORMAL --> INTERRUPTION: u below 10 %
    SAG --> INTERRUPTION: u below 10 % (one event, sag phase kept)
    SAG --> RESTORED: u at or above 92 %
    SAG --> NORMAL: ended before 20 ms (suppressed)
    INTERRUPTION --> RESTORED: u at or above 12 % (recovery to 92 % then timed)
    RESTORED --> NORMAL: stable for 1 s (event released)
    RESTORED --> SAG: new disturbance (previous event released first)
    RESTORED --> INTERRUPTION: new disturbance (previous event released first)
```

Interruptions shorter than 20 ms are reported as sags flagged `RECLASSIFIED`. If the voltage stays below 92 % for 60 s after an interruption, the interruption closes with `RECOVERY_TIMEOUT` and a `POST_INTERRUPTION` sag continues it. A shutdown closes any open event with `SHUTDOWN`.

## 4. Time

| Clock | Source | Used for | Failure handling |
|---|---|---|---|
| monotonic | 64-bit `esp_timer`, from boot | durations; event ordering within a session | does not wrap; restarts at each boot (sessions are identified by the boot counter) |
| UTC | DS3231, read at boot and compared hourly; set over serial | event start and end times, file names | outside 2024–2035, or with the oscillator stopped: invalid. Events are then flagged and files named by boot, and ingest reconstructs UTC from a later `CLOCK_SET` in the same session. |
| local time (PKT, UTC+05:00) | derived in analysis only | schedule windows, local days, hour of day | none needed (no daylight saving time) |

Clock agreement between loggers matters wherever records are combined: consensus edges (τ = 60 s) and sag grouping (2 s). It is measured in notebook 01, section 7, and bounded in analysis/METHODS.md §3.

## 5. Failure modes and how they reach the analysis

| Failure | Detected by | Appears in the data as | Analysis treatment |
|---|---|---|---|
| reset (watchdog, brown-out) | session file, boot counter | `UNCLEAN_PREVIOUS`; downtime `unclean_reset` | removed from observation |
| battery exhausted during an interruption | power monitor | `SHUTDOWN`; `END_INFERRED_FROM_BOOT` or `END_UNKNOWN` | end inferred from the next boot, or the interruption excluded from interval analyses |
| card unavailable | write errors | `STORAGE_RECOVERED`; downtime `storage_failure`; sequence gaps | removed from observation from the first dropped event record |
| clock invalid | RTC checks | `CLOCK_UNVERIFIED`, then `CLOCK_RECONSTRUCTED`; files named by boot | reconstructed, or dropped and counted |
| front-end bias lost | window mean outside 1000–1650 mV | invalid windows; no events | flagged, never read as an interruption |
| sampling disturbed | missed ticks, ring overflow | `DATA_GAP`, `INVALID_WINDOWS`; heartbeat counters | flags carried into the curated tables |
| sensing transformer unplugged | 5 V sense, when both adapters share a socket | interruption flagged `SUPPLY_MISMATCH` | treated as local; excluded by consensus |
| socket fed by a UPS or inverter | not detectable by the logger | interruptions missing | found only through consensus with other loggers and field checks |

## 6. Repository map

| Directory | Part |
|---|---|
| `hardware/` | hardware design, bill of materials, enclosure notes |
| `firmware/` | logger firmware, host unit tests, calibration procedure |
| `data/` | field tables, schemas, synthetic demonstration set and its generator |
| `analysis/` | analysis package, notebooks, methods, figures |
| `tests/` | Python tests of the analysis package and the data files |
| `docs/` | architecture, safety, installation, field log template, troubleshooting, limitations |
