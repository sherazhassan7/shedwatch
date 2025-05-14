# Synthetic demonstration dataset

> **Not field data.** Every value in this directory was produced by `generate_synthetic.py` from the assumptions listed below. The files describe the generator, not electricity supply in Lahore. They are not the project's field results and do not approximate them.

The dataset exists so that the firmware log format, the ingest rules, the validation and the five analysis notebooks can be run and reviewed without the field records (data/README.md, *Status*).

## How it is kept apart from field data

| Safeguard | Implementation | Checked by |
|---|---|---|
| Separate directory | only `data/synthetic/` | `io.dataset_paths` |
| Identifiers | every logger, feeder, event and schedule identifier starts with `SYN-` | `tests/test_data_files.py` |
| Dates | June 2030, outside the monitoring period (1 December 2024 – 30 June 2026) | `tests/test_data_files.py` |
| Record flags | every curated record carries the `SYNTHETIC` token | `tests/test_data_files.py` |
| Schedules | `source` reads "SYNTHETIC - illustrative schedule, not an official notice" | `tests/test_data_files.py` |
| Size | 5 loggers, 3 feeders, 15 days; fewer than half the project's event counts | `tests/test_data_files.py` |
| Figures | file names start with `synthetic_`; each image carries "ILLUSTRATIVE: SYNTHETIC DATA, NOT FIELD OBSERVATIONS" | `analysis/shedwatch_analysis/plotting.py` |

## Files

| File | Rows | Content |
|---|---|---|
| `example_events.csv` | 214 | raw firmware event log (schema version 1), as the loggers would write it |
| `example_status.csv` | 533 | raw firmware status log, heartbeats thinned to one per 6 h |
| `loggers.csv` | 5 | registry |
| `outages.csv`, `outage_details.csv` | 123 each | curated interruption records, produced by `ingest` from the two raw logs |
| `sags.csv` | 91 | curated sag records |
| `downtime.csv` | 3 | curated downtime intervals |
| `schedules.csv` | 5 | invented schedule rules |
| `truth_feeder_interruptions.csv` | 78 | the generator's true feeder-level interruptions, used only for the method check in notebook 03 |

Regenerate the files from the repository root with

```
python data/synthetic/generate_synthetic.py            # rewrites this directory
python data/synthetic/generate_synthetic.py --out DIR  # writes elsewhere
```

The output is byte-for-byte deterministic (seed 20300603); `tests/test_data_files.py` regenerates it into a temporary directory and compares.

## Generative assumptions

**Layout.**

* `SYN-F01` has loggers `SYN-L01` and `SYN-L02`.
* `SYN-F02` has loggers `SYN-L03` and `SYN-L04`.
* `SYN-F03` has a single logger, `SYN-L05`, so consensus cannot be tested on it.
* All loggers are installed on 2030-06-02 and removed on 2030-06-17 (local time).

**Schedules** (all invented):

* `SYN-F01`: 09:00–11:00 daily, superseded from 2030-06-10 by a revised notice moving the window to 10:00–12:00.
* `SYN-F02`: 14:00–16:00 Monday to Saturday. No notice covers 2030-06-12 and 2030-06-13, but load management continues on those days.
* `SYN-F03`: 23:30–00:30 daily, a window that crosses midnight.

**Feeder interruptions.**

* Each scheduled window is realised with probability 0.85–0.95, depending on the feeder.
* A realised window starts late (normal delay, mean 3–6 min) and lasts longer than scheduled (lognormal overrun, median ×1.10–×1.30).
* Unscheduled interruptions occur at 0.30–0.70 per day, with durations from a lognormal distribution (median 35 min, limited to 6 min – 4 h). They are more likely in the afternoon and evening peaks.
* Momentary interruptions (0.3–2.5 s) occur at 0.10–0.20 per day.

**Sags.**

* Some sags are shared by all loggers on a feeder, and others are local to one logger.
* Residual voltage is mostly 60–90 %; 6 % of sags are deep (12–50 %).
* Durations follow a lognormal distribution (median about 90 ms).
* `SYN-F03` also has occasional long sags: 70–480 s at 82–89 % residual voltage.
* 40 % of unscheduled interruptions are preceded by one or two sags 0.5–9 minutes earlier.

**What each logger sees.** True times are shifted by a fixed clock offset per logger (±1.5 s) and 0.3 s of jitter. Some interruptions show a gradual onset (fault-like) or a slow recovery (cold-load pickup).

**Scenarios that exercise specific code paths:**

| Scenario | Logger | Path exercised |
|---|---|---|
| watchdog reset, about 40 s down | `SYN-L01` | `UNCLEAN_PREVIOUS`, `unclean_reset` downtime |
| brown-out reset with the RTC invalid until a technician sets the clock 26 h later | `SYN-L03` | `CLOCK_SET`, `CLOCK_RECONSTRUCTED` |
| 9 h 15 min outage that exhausts a degraded 6 h battery | `SYN-L04` | `SHUTDOWN`, deep-sleep wake, `END_INFERRED_FROM_BOOT`, no downtime during the outage |
| interruption whose recovery stalls at about 195 V for 75 s | `SYN-L05` | `RECOVERY_TIMEOUT`, `RECOVERY_INCOMPLETE`, `POST_INTERRUPTION` |
| SD-card contact fault for 5.5 days; RAM buffers fill, later records are lost | `SYN-L05` | `STORAGE_RECOVERED`, `storage_failure` downtime, gaps in event sequence numbers |
| interruptions local to one logger's LV circuit | `SYN-L02`, `SYN-L03` | partial (local) interruption time |
| logger installed while the supply is off | `SYN-L01` | interruption detected at boot |

## Results computed from this set

Every notebook result on this set is a property of the parameters above. For example, notebook 03 finds actual interruption time above scheduled time because the generator realises most windows late and long, and adds unscheduled interruptions. That number is not the project's 34 % result.
