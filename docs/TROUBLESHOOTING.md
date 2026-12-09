# Troubleshooting

This guide is organised as scenarios. Each gives what is seen, the likely causes, how to check, and what to do.

These scenarios are worked out from the design and the firmware: what each fault looks like in the logs and how to deal with it. Problems actually met in the field are recorded in docs/FIELD_LOG.md.

* **Sources.** The status kinds and flags are defined in data/DATA_DICTIONARY.md. The serial commands (`S`, `F`, `T<epoch>`) are in firmware/README.md.
* **Untested.** None of the hardware scenarios has been confirmed on a built logger.
* **Safety first.** If a logger is hot, smells, is swollen or damaged, do not troubleshoot it. Unplug both adapters, remove the logger and record an incident (docs/SAFETY.md §4; docs/FIELD_LOG.md §2, *Incident*).

## Logger

### The LED blinks twice a second

* **Meaning.** At least one of these is not true: sampling is running, the card is mounted, the clock is valid.
* **Check.** Send `S`.
  * `sd=0` → see *Card not mounted*.
  * `clock` other than `VALID` → see *Clock not valid*.
  * Neither → sampling did not start. Look for `FAULT ADC sampler failed to start` in the status log.
* **Action.**
  * Fix the card or the clock as below.
  * An ADC start failure survives a reboot only on a hardware or firmware fault. Remove the logger for bench checks (hardware/DESIGN.md §11).

### The LED is dark

* **Likely causes.** No supply and the cell exhausted. The logger is in deep sleep after a clean shutdown, and will wake when the 5 V adapter is powered again. Or the board has failed.
* **Check.** Are both adapters plugged in, with the socket switch on and the socket live? Is the 5 V lead connected?
* **Action.** Restore the 5 V supply. On wake, the status log shows `BOOT` with `reset=DEEPSLEEP`. If the logger does not wake with 5 V present, remove it.

### Card not mounted (`sd=0`, or `STORAGE_RECOVERED` repeatedly)

* **Likely causes.** The card is missing or badly seated, worn or not FAT32. The socket contacts are dirty. On repeated recoveries: an intermittent contact.
* **Check.** In `STORAGE_RECOVERED`, `records_dropped` says how much was lost and `first_event_drop_utc` says from when.
* **Action.**
  * Send `F` and replace the card with a prepared spare carrying the logger's `/CONFIG.TXT` (docs/INSTALLATION.md §7).
  * Archive the old card's contents even if it seems faulty.
  * If recoveries continue with a new card, remove the logger: the socket is suspect.
  * Downtime is derived automatically from the first dropped event record (analysis/METHODS.md §1.3).

### `CONFIG_WARNING` at boot, or `id=SW-UNSET` in `S`

* **Likely causes.** `/CONFIG.TXT` is missing, or has an unknown key, a malformed identifier or an implausible calibration. The whole file is then rejected.
* **Check.** The `detail` of `CONFIG_WARNING` names the problem and the line.
* **Action.** Correct the file from the logger's calibration record and reboot. Records written as `SW-UNSET` are not ingested (unknown logger). Do not rename them by hand. Record the period as downtime with cause `maintenance`, or recover it through the registry with a documented note.

### `CALIBRATION_DEFAULT` at boot

* **Meaning.** No calibration keys were loaded, so voltages rest on the nominal design gain.
* **Action.** Install the calibration lines (firmware/docs/CALIBRATION.md §4). Treat that logger's voltage values up to the fix as uncalibrated. Its interruption timing is unaffected.

### Clock not valid (`clock=NOT_SET`, `OUT_OF_RANGE`, `NOT_TICKING`, `DEVICE_ERROR`)

| Status | Likely cause | Action |
|---|---|---|
| `NOT_SET` | the RTC lost time: the coin cell is flat or missing, or the RTC is new | replace the CR2032, then `T<epoch>` |
| `OUT_OF_RANGE` | the RTC holds a date outside 2024–2035 | `T<epoch>` |
| `NOT_TICKING` | the RTC oscillator stopped | check the RTC module; replace it if it recurs |
| `DEVICE_ERROR` | no I²C response from the RTC | check the RTC's connection; remove the logger for repair |

While the clock is invalid, events carry monotonic time only (`CLOCK_UNVERIFIED`) and files are named by boot (`EB…`). A later `T<epoch>` in the same session lets ingest reconstruct UTC (`CLOCK_RECONSTRUCTED`). Records from a session that never set its clock cannot be placed in time and are dropped by ingest.

### Clock drift: large or frequent clock corrections

* **Symptoms.** `CLOCK_SET` offsets of several seconds between visits, or `CLOCK_ALIGN` records with large steps.
* **Likely causes.**
  * The computer used for setting was not synchronised.
  * RTC drift beyond specification (the FIELD_LOG clock history shows ppm).
  * An RTC exposed to high temperatures.
* **Action.**
  * Always set from a network-synchronised device.
  * A drift persistently above about 3.5 ppm suggests a faulty RTC.
  * Relative clock errors above a few seconds between loggers on one feeder affect consensus edges (analysis/METHODS.md §3).

### Frequent `UNCLEAN_PREVIOUS` records (resets)

* **Likely causes.** `reset=` in the `BOOT` record tells them apart:
  * a watchdog reset (`TASK_WDT`) means the main loop stalled, for example while a card hangs;
  * a brown-out (`BROWNOUT`) means the 3.3 V rail dipped, for example during the switchover from 5 V to battery or during an SD write peak.
* **Check.** Look at the status records around the reset: supply state, `vbat_v`, storage errors.
* **Action.**
  * Remove the logger for bench checks 1, 2 and 5 (hardware/DESIGN.md §11).
  * Each reset creates downtime from the last heartbeat to the reboot (analysis/METHODS.md §1.3).

### `SUPPLY_MISMATCH` flags on interruptions

* **Meaning.** The sensing input saw an interruption while the logger's 5 V adapter stayed powered.
* **Likely causes.**
  * The sensing transformer is unplugged or its lead disconnected.
  * The two adapters are in sockets on different circuits.
  * The 5 V adapter's socket is backed by a UPS or inverter.
* **Check.**
  * Are the other loggers on the feeder interrupted at the same time?
  * Ask the host whether something was unplugged.
* **Action.** Re-seat the adapters on one unbacked socket (docs/INSTALLATION.md §4). Flagged interruptions that no other logger on the feeder recorded are local or spurious. Consensus excludes them from feeder-level results.

### No interruptions recorded for days, while other loggers on the feeder record them

* **Likely cause.** The sensing socket is fed by a UPS, an inverter or a solar backup system, so the logger never sees the utility supply go off.
* **Action.** Move both adapters to an unbacked socket. Exclude the affected period from the analysis and record the exclusion and its reason (analysis/METHODS.md §2).

### Interruptions that no other logger on the feeder recorded

* **Likely causes.**
  * A local event: a tripped household breaker, a blown service fuse, the socket switched off, or the logger unplugged.
  * A fault on the logger's distribution transformer.
* **Check.** Ask the host, and record the answer in the visit record (data-relevant facts only).
* **Action.** None in the data. These intervals appear as `off_partial` (local) time and are not counted as feeder interruptions (analysis/METHODS.md §3).

### Power interruptions: logger shuts down during long interruptions (`SHUTDOWN`, then `BOOT reset=DEEPSLEEP`)

* **Meaning.** The cell reached the critical threshold. This is expected if an interruption outlasts the battery. The end of that interruption is inferred from the next boot (`END_INFERRED_FROM_BOOT`).
* **If it happens after only a few hours.** The cell's capacity is low. Measure the cell, check the battery voltage history in the status records, and replace the cell.
* **If the battery stays at `BATTERY_LOW` with 5 V present.** The cell is not charging. Check for a charger fault, or for the temperature cut-off acting because the cell is too hot (move the logger somewhere cooler).

### Many records flagged `CLIPPING`

* **Likely causes.** A sustained overvoltage on the supply. A wrong divider or a wrong plug-in transformer, for example a 12 V model instead of a 9 V one. A failing bias network.
* **Check.** Look at `vrms_max` in the minute summaries during the flagged periods, and compare with the logger's calibration record.
* **Action.**
  * If the supply is genuinely high, the records are valid but the RMS is under-read while samples clip. Treat voltages from those windows as lower bounds.
  * Otherwise, remove the logger for bench check 3.

### ADC measurement instability: readings fluctuate at a steady supply

* **Symptoms.**
  * The minute summaries show a wide spread between `vrms_min` and `vrms_max` while the supply is steady.
  * `urms` in successive `S` outputs jumps by several volts.
  * Short sags appear that no other logger on the feeder records.
* **Likely causes.**
  * A loose plug-in transformer lead or connector.
  * Ripple or noise from a poor 5 V adapter coupling into the 3.3 V rail and the bias.
  * A failing bias capacitor (C2), or a missing filter capacitor (C1).
  * Noise from nearby equipment (motors, dimmers, inverters) on the same circuit.
  * A noise floor higher than the calibrated value.
* **Check.**
  * Compare the spread with the logger's calibration record.
  * Swap the 5 V adapter for a known-good one.
  * With the supply steady, check whether the spread changes when nearby equipment switches on.
* **Action.**
  * Re-seat or replace the transformer lead, and replace the 5 V adapter if it is the cause.
  * If the spread persists, remove the logger for bench check 3 (hardware/DESIGN.md §11) and recalibrate.
  * Sags recorded during the unstable period that no other logger confirms are local by construction (analysis/METHODS.md §6.3). Flag the period in the field log if the cause was the logger.

### Incomplete log records

* **Truncated last line.** A record truncated by power loss leaves a partial last line in a file. The firmware terminates it before appending (firmware/README.md, *Storage*). Ingest counts and drops lines with the wrong number of fields (`malformed_lines` in the ingest report).
  * A few malformed lines over a deployment are expected with battery shutdowns.
  * Many malformed lines point to card corruption: archive the card, then replace it.
* **Gaps in event sequence numbers.** Notebook 01, section 3 finds gaps within a boot session: events detected but not stored. These are explained by `STORAGE_RECOVERED`. A gap without a matching storage record points to a firmware or card fault, and should be investigated before the period is analysed.
* **Lost tail of a session.** Records lost after the last surviving record of a session leave no gap. Only `STORAGE_RECOVERED`, or its absence where one would be expected, reveals them (notebook 01, *Limitations*).
* **Interruptions without an end.** `END_UNKNOWN` marks an interruption whose end was never recorded: the battery ran out and the logger never booted again. Such interruptions are excluded from interval analyses (analysis/METHODS.md §2.1).

### Logger downtime: much of a logger's installation period not observed

* **How downtime is found.** Ingest derives it from clean shutdowns, unclean resets and storage failures (analysis/METHODS.md §1.3). Notebook 01, section 5 compares each logger's observed time with its installation period, and `uptime_percentage` records the result.
* **Likely causes of low uptime.** Repeated resets (see *Frequent `UNCLEAN_PREVIOUS` records*), long storage failures, or shutdowns not caused by supply interruptions (for example, the 5 V adapter unplugged while the supply stayed on).
* **Action.**
  * Find the dominant cause in the downtime table.
  * Fix it at the next visit, or remove the logger.
  * Downtime is removed from the exposure of every rate, so it does not bias rates downward. It does reduce the data, and it can leave a feeder with single-logger coverage.

### Records flagged `INVALID_WINDOWS` or `DATA_GAP`, or `missed_ticks` above zero in heartbeats

* **Likely causes.** Sampling was disturbed: the main loop was blocked long enough for the frame ring buffer (320 ms) to overflow, or there was an ADC read error.
* **Action.** Occasional flags are tolerable and are carried into the curated tables. If they are persistent, run bench check 4.

## Data and analysis

### Ingest reports unknown loggers or unplaceable events

* **Unknown loggers.** The registry (`data/loggers.csv`) lacks the logger, or the card held `SW-UNSET` records (see *`CONFIG_WARNING`*).
* **Unplaceable events.** A boot session's clock was never set. The events cannot be timed and are dropped; the count is in the ingest report.

### Validation error `overlap_same_logger`

The same raw files were probably ingested twice, for example when the archives of two visits contained the same rotated file. Ingest each raw file exactly once, deduplicating by checksum.

### Validation error `outside_installation`

The installation or removal time in the registry is wrong, or records from bench tests or calibration were ingested. Correct the registry from the field log. Never ingest calibration cards.

### Notebooks print "synthetic" although field data were added

The notebooks load the synthetic set on purpose (analysis/README.md). `io.load_dataset("auto")` uses field data only when `data/loggers.csv` has at least one row. Check that the registry was saved with its header unchanged. The loaders reject any header that differs from the schema, and the error names the columns.

### PlatformIO build fails after an update

* **Likely cause.** The firmware is pinned to espressif32 6.13.0 (Arduino-ESP32 2.0.17, ESP-IDF 4.4). Newer platform versions ship Arduino-ESP32 3.x on ESP-IDF 5, and the firmware does not support them without porting (firmware/README.md, *Porting*).
* **Action.** Keep the pinned version in `platformio.ini`.
