# Logger firmware

Firmware for the Shedwatch voltage logger: an ESP32 samples the scaled supply voltage at 2 kHz, computes the RMS voltage every half cycle, classifies sags and interruptions, and writes time-stamped CSV records to a microSD card.

## Status

| Item | Status |
|---|---|
| Host unit tests | 101 tests in 8 suites, all passing (`pio test -e native`). They test the algorithms against synthetic waveforms, not against hardware. |
| ESP32 build | Builds without warnings for `esp32dev` with espressif32 6.13.0 (Arduino-ESP32 2.0.17, ESP-IDF 4.4): RAM 42,012 B (12.8 %), flash 406,341 B (31.0 %). |
| Hardware checks | Not covered by the host tests: pin assignments, ADC scaling, SD-card behaviour, deep-sleep wake and current draw. Check them on the board when flashing a new board revision (hardware/DESIGN.md §11). |
| Calibration | Per-logger, against a reference meter: firmware/docs/CALIBRATION.md. Until a logger is calibrated, it logs `CALIBRATION_DEFAULT` and its voltages rest on the nominal design gain. |
| Standards | Event definitions follow IEEE Std 1159-2019 and IEC 61000-4-30. The firmware is **not** a Class A or Class S instrument, and no conformance has been assessed. |

## Building and testing

```
cd firmware
pio test -e native              # host unit tests, no hardware needed
pio run -e esp32dev             # build the logger image
pio run -e esp32dev -t upload   # flash (ESP32-WROOM-32 board)
pio device monitor              # serial console at 115 200 baud
```

PlatformIO Core 6.x is required. The native environment builds with `-Wall -Wextra -Wpedantic -Werror`.

## Architecture

```
 esp_timer task (2 kHz)                         main loop (Arduino loop(), ~1 ms period)
 ┌───────────────────────┐   lock-free SPSC    ┌───────────────────────────────────────────────┐
 │ Esp32AdcSampler        │   ring, 32 frames   │ Sampler: continuity / validity per frame       │
 │  adc1_get_raw → mV     │ ──────────────────▶ │ MeasurementPipeline                            │
 │ FrameAssembler         │   (320 ms)          │  HalfCycleRmsTracker  → Urms(1/2) every 10 ms   │
 │  20 samples = 1 frame  │                     │  EventDetector        → SAG / INTERRUPTION      │
 └───────────────────────┘                     │  AggregateRmsTracker  → 10-cycle RMS (200 ms)   │
                                               │  FrequencyEstimator   → minute summaries        │
                                               │ Logger  → /SWLOG/E*, S*, M* on microSD          │
                                               │ Clock (DS3231), PowerMonitor, serial commands   │
                                               └───────────────────────────────────────────────┘
```

| Module | File | Responsibility | Host-tested |
|---|---|---|---|
| configuration | `include/config.h` | compile-time constants, board pins | not applicable |
| sampling | `src/sampler.*` | ADC timer callback, half-cycle frames, missed-tick and jitter detection | yes (`test_sampler`) |
| RMS | `src/rms.*` | window statistics, calibration, validity, half-cycle and 10-cycle trackers, frequency | yes (`test_rms`) |
| events | `src/events.*` | NORMAL / SAG / INTERRUPTION / RESTORED state machine | yes (`test_events`) |
| pipeline | `src/pipeline.*` | frames → RMS → detector and minute summaries | yes (`test_pipeline`) |
| logging | `src/logger.*` | CSV formatting, buffered streams, rotation, remount, session file | yes (`test_logger`, in-memory file system with fault injection) |
| clock | `src/rtc.*` | UTC calendar maths, DS3231 codec, clock validity and alignment | yes (`test_rtc`) |
| power | `src/power.*` | supply state, battery thresholds, shutdown request | yes (`test_power`) |
| settings | `src/settings.*` | `/CONFIG.TXT` parser, serial command parser | yes (`test_settings`) |
| application | `src/main.cpp` | wiring of the above on the ESP32 | no (hardware only) |

Everything except `main.cpp` and the thin ESP32 adapter classes compiles on the host; the adapters are excluded by `#if defined(ARDUINO_ARCH_ESP32)`.

## Measurement chain

**Sampling.**

* An `esp_timer` callback, dispatched from the timer task, reads ADC1 channel 6 (GPIO34) every 500 µs: 40 samples per 50 Hz cycle.
* Raw codes are converted to millivolts at the pin using the eFuse-based characterisation, at 12 dB attenuation (`ADC_ATTEN_DB_12`, formerly `DB_11`).
* Every 200th tick also reads the battery channel (GPIO35).
* Twenty samples form one half-cycle frame. A frame is invalid on an ADC read error, a missed tick inside the frame, or an incomplete frame. A tick missed at a frame boundary marks a gap.
* Timing jitter above 150 µs per interval is flagged.

**RMS.** For each window of $n$ samples $x_i$ (mV):

* The firmware computes the variance exactly in integers, $\sigma^2 = (n\sum x_i^2 - (\sum x_i)^2)/n^2$. This removes the DC bias whatever its value.
* It then subtracts the ADC noise floor $n_f$ in quadrature, $x = \sqrt{\max(0,\sigma^2 - n_f^2)}$.
* Finally it converts to volts with the per-logger calibration $V = g_1 x + g_2 x^2$.

A window is invalid when:

* the mean is outside 1400–1900 mV: a front-end fault such as a disconnected input, which must not be read as an interruption;
* a frame is invalid;
* the window has the wrong length;
* the calibration is implausible.

Samples outside 150–2450 mV mark the window as clipped but leave it valid.

**Event detection.** The detector uses the one-cycle RMS refreshed every half cycle, the $U_{rms(1/2)}$ concept of IEC 61000-4-30. The window is fixed at 40 samples and is not synchronised to zero crossings.

| Quantity | Value | Source |
|---|---|---|
| Declared voltage $U_{din}$ | 230 V | `kNominalVoltageV` |
| Sag start / end | < 90 % (207 V) / ≥ 92 % (211.6 V) | `kSagStartPu`, `kHysteresisPu` |
| Interruption start / end | < 10 % (23 V) / ≥ 12 % (27.6 V) | `kInterruptionStartPu` |
| Minimum sag | 20 ms; shorter detections are suppressed | `kMinSagDurationMs` |
| Minimum interruption | 20 ms; a shorter excursion below 10 % is reported as a sag (`RECLASSIFIED`) | `kMinInterruptionDurationMs` |
| Restore hold | 1 s of stable supply before an event is closed | `kRestoreHoldMs` |
| Recovery timeout | 60 s. If the voltage stays below 92 % after an interruption, the interruption closes with `RECOVERY_TIMEOUT` and a `POST_INTERRUPTION` sag continues it. | `kRecoveryTimeoutMs` |

States: NORMAL → SAG → INTERRUPTION → RESTORED → NORMAL. A sag that deepens into an interruption is one interruption event, with the sag phase kept as `pre_event_sag_ms`. The recovery from 27.6 V to 211.6 V is kept as `recovery_ms`. The full transition table is in `src/events.h`.

**Summaries.** Ten-cycle (200 ms) RMS values, the IEC 61000-4-30 basic aggregation interval, are combined into one-minute rows: minimum, mean and maximum voltage, plus a mean frequency from zero-crossing intervals with 40 mV hysteresis. A ten-cycle value that spans a sample gap is discarded.

## Error budget

| Contribution | Size | Basis |
|---|---|---|
| Algorithm, nominal 50 Hz sine | within 0.5 V at 230 V and 180 V, 0.6 V at 40 V | `test_rms` (1 mV quantisation only) |
| Window not synchronised, 49.5 Hz | < 1 % worst case over phase | `test_off_nominal_frequency_error_is_bounded` |
| DC offset, harmonics | offset removed exactly; true RMS includes harmonics | `test_rms` |
| Event start and duration | start within 20 ms; sag duration within 20 ms; interruption duration within 30 ms | `test_pipeline` |
| Frequency estimate | within 0.02 Hz, steady sine | `test_pipeline`, `test_rms` |
| ADC gain, offset, non-linearity | **not measured**; after eFuse characterisation the ESP32 ADC still deviates by an amount that varies between chips | removed for gain by per-logger calibration; residuals measured during calibration |
| Voltage transformer ratio | **not measured**; plug-in AC-AC adapters are specified loosely, and their output ratio depends on load and temperature | per-logger calibration, at the logger's own load |
| Clock | DS3231 specified at ±2 ppm from 0 °C to +40 °C (about ±0.2 s per day), plus the error of the host clock used to set it | hourly RTC alignment; `CLOCK_SET` offsets in the status log |

The algorithmic contributions are verified by tests on synthetic waveforms. The hardware contributions must be measured on each logger (firmware/docs/CALIBRATION.md). The 2 % hysteresis band (4.6 V) is wider than the algorithmic error, so threshold chatter from computation alone is not expected. A gain error of 2 % shifts both thresholds by the same 4.6 V, which is why uncalibrated loggers are flagged.

## Timekeeping

* **Monotonic time.** Taken from the 64-bit `esp_timer_get_time()`, which does not wrap; Arduino `millis()` wraps after 49.7 days.
* **UTC.** Comes from a DS3231. At boot, and every hour, the firmware aligns to the RTC's second edge (polled every 5 ms) and steps its offset if the difference exceeds 50 ms (`CLOCK_ALIGN`).
* **Valid range.** UTC is accepted only between 2024-01-01 and 2036-01-01. Outside that range, or when the oscillator-stop flag is set, the clock is invalid.
* **While the clock is invalid.** Events carry monotonic time only (`CLOCK_UNVERIFIED`), files are named by boot counter, and ingest reconstructs UTC from a later `CLOCK_SET` in the same session.
* **Setting the clock.** Send `T<unix seconds>` over the serial port from a computer whose clock is synchronised. The offset applied is logged.

## Supply, battery and shutdown

* **Own supply.** The logger runs from its own adapter, with a battery backup. GPIO39 senses whether the adapter's output is present (debounced 200 ms), and the battery voltage is filtered and checked for plausibility.
* **Battery thresholds.** States move EXTERNAL → BATTERY → BATTERY_LOW (3.50 V, clears at 3.60 V) → BATTERY_CRITICAL (below 3.30 V for 5 s).
* **Critical battery.** The logger stops sampling, closes any open event (`SHUTDOWN`; the end time is then a lower bound), flushes and unmounts the card, records a clean shutdown, and deep-sleeps with an ext0 wake on GPIO39.
* **Wake-up.** When the adapter's supply returns, the logger boots (`reset=DEEPSLEEP`), and ingest takes that boot as the end of the interruption (`END_INFERRED_FROM_BOOT`).
* **Supply mismatch.** If the measured voltage indicates an interruption while the adapter output stays present for more than 1 s, the open event is flagged `SUPPLY_MISMATCH`. The sensing input and the adapter are then probably on different circuits, or the sensing path has failed.

## Storage

* **Files.** Three streams go to `/SWLOG/` (formats in data/DATA_DICTIONARY.md):
  * `E` events;
  * `S` status;
  * `M` minute summaries.
* **File names** are 8.3 and dated by UTC (`E2503140.CSV`). While the clock is invalid they are keyed by boot counter instead (`EB000420.CSV`), so that untrusted timestamps are never filed under a plausible date.
* **Writing.**
  * Each stream has a 2 KiB RAM buffer.
  * Event and status records are flushed immediately; summaries every 10 s.
  * A file rolls over to a new part at 4 MiB.
  * A partial last line left by a power cut is terminated before new records are appended.
* **On a write error** the card is treated as removed and remounting is retried every 30 s. Records are kept in RAM until the buffer is full; after that they are counted as dropped. When the card returns, `STORAGE_RECOVERED` reports when it became unavailable, when the first event record was dropped, and how many records were lost.
* **Boot counter.** Kept in ESP32 non-volatile storage (NVS), so event identifiers stay unique when a card is replaced.
* **Session file.** `/SWLOG/SESSION.TXT`, written atomically through a temporary file and rename, records whether the previous session ended cleanly and the time of the last heartbeat (every 60 s), which the next boot reports in `UNCLEAN_PREVIOUS`.
* **Watchdog.** A task watchdog (10 s) resets the logger if the main loop stalls.

## Configuration and serial interface

**`/CONFIG.TXT`** is read from the card at boot:

```
logger_id=SW-L07
gain_v_per_mv=0.579800
quadratic_v_per_mv2=0.000000000
noise_floor_mv=3.00
```

* An unknown key, an invalid identifier or an implausible calibration rejects the whole file (`CONFIG_WARNING`). The logger then runs with the defaults (identifier `SW-UNSET`) and logs `CALIBRATION_DEFAULT`.
* `analysis/shedwatch_analysis/calibration.py` produces the calibration lines.

**Serial commands** (115 200 baud, newline-terminated):

| Command | Action |
|---|---|
| `T<unix seconds>` | set the clock (logs `CLOCK_SET` or `CLOCK_SET_REJECTED`) |
| `S` | print identifier, boot, detector state, last RMS voltage, clock, card and supply status |
| `F` | flush all buffers to the card |

Every status and event record is also echoed to the serial port.

**LED** (GPIO2): a 20 ms flash every 5 s means the logger is sampling, the card is mounted and the clock is valid. A 2 Hz blink means one of those is not true.

## Board pins

| Function | GPIO | Notes |
|---|---|---|
| Scaled mains voltage | 34 (ADC1_CH6) | input only; ADC1 is used because ADC2 is unavailable with the radio active |
| Battery voltage (÷2 divider) | 35 (ADC1_CH7) | input only |
| Adapter-present sense | 39 | RTC GPIO; deep-sleep ext0 wake source |
| microSD (VSPI) | CS 5, SCK 18, MISO 19, MOSI 23 | 4 MHz SPI |
| DS3231 (I²C) | SDA 21, SCL 22 | |
| Status LED | 2 | |

Check these against the board files (hardware/schematic/) before flashing a new board revision.

## Porting to Arduino-ESP32 3.x / ESP-IDF 5

The firmware uses ESP-IDF 4.4 interfaces. Moving to IDF 5 requires:

* **ADC.** Replace the legacy driver (`adc1_config_width`, `adc1_get_raw`, `esp_adc_cal_characterize`) with `adc_oneshot_*` and `adc_cali_*` (line fitting on the ESP32) in `Esp32AdcSampler`. A one-shot read in a 2 kHz timer callback must then be checked for latency; continuous (DMA) mode is the alternative.
* **Watchdog.** `esp_task_wdt_init(timeout, panic)` becomes `esp_task_wdt_init(const esp_task_wdt_config_t*)`, or `esp_task_wdt_reconfigure` if the core has already initialised it.
* **Verification.** Re-check `ADC_ATTEN_DB_12` naming, the `esp_timer` dispatch method and the SD library behaviour against the new core, then re-run the hardware checks in hardware/DESIGN.md, *Bench validation*.

The host-tested modules do not depend on the IDF and need no change.

## Limitations

* The host tests don't reach the hardware-dependent paths (ADC timing at 2 kHz, SD-card fault handling, deep-sleep wake, NVS, watchdog). Those have to be checked on a board (hardware/DESIGN.md §11).
* Measurement is single-phase, at 2 kHz with a 12-bit ADC, without zero-crossing synchronisation and without anti-alias filtering beyond the front end's RC (hardware/DESIGN.md). It is not suited to harmonics, flicker or transients, and it does not record waveforms.
* Durations are resolved to about one half cycle (10 ms), and the restore hold delays closing an event by 1 s without lengthening it.
* An interruption during which the battery runs out has an inferred end (the next boot). With no later boot, the end is unknown.
