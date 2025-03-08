# Firmware unit tests

Host-side unit tests for the hardware-independent firmware modules. They use PlatformIO's `native` environment with the Unity framework and need no ESP32.

```
cd firmware
pio test -e native                 # all suites
pio test -e native -f test_events  # one suite
```

The native build uses `-std=gnu++17 -Wall -Wextra -Wpedantic -Werror`.

## Suites

| Suite | Tests | What it checks |
|---|---|---|
| `test_sampler` | 9 | frame assembly and partial frames; missed ticks inside a frame and at a frame boundary; timing jitter; ADC errors and implausible values; ring-buffer overflow; index discontinuities |
| `test_rms` | 21 | RMS at 230, 180, 40 and 0 V; exact integer variance and DC removal; noise floor; linear and quadratic calibration and its plausibility limits; window validity (missing bias, clipping, wrong length); half-cycle and 10-cycle trackers; frequency estimate; harmonics; worst case over phase at 49.5 Hz |
| `test_events` | 18 | NORMAL / SAG / INTERRUPTION / RESTORED transitions; hysteresis; minimum durations; reclassification of brief drops; restore hold; recovery timeout; supersession; invalid-data handling; forced closure at shutdown; IEEE 1159 duration categories; sequence numbers |
| `test_pipeline` | 10 | end to end, from synthetic waveforms to events and minute summaries: start times, durations and depths; `pre_event_sag_ms` and `recovery_ms`; DC drift, noise and a disconnected front end without false events; lost samples flagged on an open event |
| `test_logger` | 17 | exact CSV row formats; buffering and flushing; rotation by date and size; file naming with valid and invalid clocks; card absent at boot; remount after a storage failure; drop accounting and first-drop times; termination of partial last lines; session file written by rename |
| `test_rtc` | 12 | UTC calendar arithmetic and ISO 8601 formatting; DS3231 register codec, including 12-hour mode; clock validity (oscillator stopped, out of range, device error, not ticking); second-edge alignment and step threshold; setting the time |
| `test_power` | 9 | supply-state machine; battery divider; low-battery hysteresis; critical-battery hold, shutdown request and its cancellation; external-supply debounce; implausible battery readings |
| `test_settings` | 5 | `/CONFIG.TXT` parser (identifier validation, complete and identifier-only files, errors leave the configuration unchanged); serial command parser |
| **Total** | **101** | last run: 101 passed |

## Support code

* **`support/waveform.h`** generates ADC-pin samples (mV) for a voltage profile through the *nominal* front-end model, $x = \text{bias} + v(t)/g_1$:
  * the samples are rounded to 1 mV and clamped to the ADC range;
  * there are options for frequency, phase, third-harmonic content, bias (DC offset) and Gaussian noise;
  * samples can also be pushed one at a time, including failed reads;
  * the noise generator is seeded, so every run is deterministic.
* **`support/memory_fs.h`** is an in-memory implementation of the logger's file-system interface. It can simulate a removed card and failed writes, so that the storage paths can be tested without hardware.

## What these tests do not show

The tests verify the **algorithms** against waveforms generated in software. They say nothing about:

* the accuracy of a physical front end (transformer, divider, ADC);
* timer jitter on a real ESP32 under load;
* SD-card behaviour, deep-sleep wake, NVS or the watchdog on hardware;
* electrical safety.

Those are covered by per-logger calibration (firmware/docs/CALIBRATION.md) and the bench checks in hardware/DESIGN.md §11.

The accuracy figures in firmware/README.md, *Error budget*, that are marked as test-derived come from these suites. They are the error of the computation alone.
