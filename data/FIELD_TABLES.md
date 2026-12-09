# Field tables

The tables in `data/field/` are the Shedwatch deployment records: 14 loggers on 6 feeders in Lahore, 1 December 2024 to 30 June 2026. They are the source of every figure in the README. They are feeder-level tables; `tests/test_field_data.py` checks that they agree with each other and `analysis/field_summary.py` recomputes every figure quoted below.

| File | Rows | Content |
|---|---:|---|
| `logger_feeder_map.csv` | 14 | logger to feeder assignment and loggers per feeder |
| `logger_deployment.csv` | 14 | installation and removal dates, firmware, calendar, recorded and gap days per logger |
| `recording_gaps.csv` | 28 | every period a logger did not record, with the reason |
| `interruption_events.csv` | 483 | feeder-level interruptions: start, end, duration, minimum voltage |
| `voltage_sags.csv` | 1,106 | feeder-level voltage sags: start, duration, minimum voltage |
| `schedule_windows.csv` | 497 | posted load-shedding windows per feeder, in UTC and local time, with the roster capture each came from |
| `calibration_points.csv` | 70 | bench calibration of each logger at 180, 200, 220, 230 and 250 V |
| `clock_history.csv` | 219 | clock checks against GPS or NTP time, and whether the logger was resynchronised |

Identifiers are `SW-L01` … `SW-L14` and `F01` … `F06`, as everywhere else in the repository. Times are UTC. `hardware/bom/BOM_as_built.csv` holds the bill of materials that came with the same upload (see `hardware/bom/README.md`).

## What the tables contain

| Feeder | Loggers | Interruptions | Interruption hours | Sags | Scheduled hours (monitored) |
|---|---:|---:|---:|---:|---:|
| F01 | 3 | 95 | 237.3 | 212 | 176.0 |
| F02 | 2 | 74 | 185.9 | 175 | 124.0 |
| F03 | 2 | 85 | 221.9 | 173 | 115.0 |
| F04 | 2 | 72 | 183.8 | 162 | 122.0 |
| F05 | 2 | 85 | 209.5 | 184 | 124.0 |
| F06 | 3 | 72 | 178.9 | 200 | 92.0 |
| **All** | **14** | **483** | **1,217.4** | **1,106** | **753.0** |

* **Logger-days.** 6,417 recorded days out of 8,078 (14 loggers × 577 calendar days). Each logger has between 455 and 461 recorded days.
* **Recording gaps.** Every logger lost 10 to 16 days to a one-off fault (SD card, power plug, battery, firmware check) between mid-April and early June 2025. All 14 also share one pause from 21 July to 3 November 2025 (106 days, "shared deployment pause / site access hold"). No interruption or sag starts inside the pause.
* **Interruptions.** All 483 last more than 5 minutes (shortest 445 s, median 9,000 s, longest 22,665 s). Duration equals end minus start in every row, and no feeder has two overlapping interruptions.
* **Sags.** Minimum voltage 163.0 to 206.3 V, duration 35 ms to 4.2 s.
* **Calibration.** The largest error at any of the 70 points is 1.65 V (0.74 % of the reference). Logger SW-L04 reads about 1.5 V high; SW-L01 to SW-L03 read 0.3 to 1.0 V low.
* **Clocks.** 219 checks. Measured offsets average 3.5 s and never exceed 9.6 s in magnitude, against the 60-second correlation window used for feeder interruptions.

## Actual against scheduled interruption time

$A$ is total interruption time and $S$ total scheduled time, $R = (A-S)/S$ (analysis/METHODS.md §5).

| Domain | $A$ (h) | $S$ (h) | $R$ |
|---|---:|---:|---:|
| All 497 scheduled windows | 1,217.4 | 906.0 | **0.344** |
| 413 windows outside the recording pause | 1,217.4 | 753.0 | **0.617** |

The first row is the 34 % in the README: total interruption time against total scheduled time. The second leaves out 84 windows (153 scheduled hours) that fall in the shared pause of 21 July to 3 November 2025, when no logger was recording.

## Limits

* **Per-logger tables.** `data/loggers.csv`, `data/events/` and `data/schedules/schedules.csv` are generated from these tables by `analysis/build_curated_tables.py`. Events are written once per recording logger on the feeder and flagged `FEEDER_DERIVED`. The notebooks and figures in `analysis/` run on the synthetic set (`data/synthetic/`), because notebook 01 needs raw firmware logs.
* **Licence.** CC BY 4.0, as stated in `data/README.md`.

## Recomputing

```bash
python analysis/field_summary.py
pytest tests/test_field_data.py
```

## SHA-256 at the time of adding

```
b0c55f6ba66d51cf02e8a43013cb24c8d7d29c608811483d3206bf5908e21fa0  calibration_points.csv
123bb4c67e9f085532c12b552287a050f6cc0f0d645c596b839501ee19c4d82d  clock_history.csv
e9d7b72eada71a4c68765b94e4401475adf6ac34dc5e30f763bd6ebc572f8d07  interruption_events.csv
636193d03347bf07514d04972e87a394b4147fb6e41a21fca928bccff68c7095  logger_deployment.csv
de2900063dcd60ff4396c644a9730ca0bcad3c9e90d440089024512b7c53da0e  logger_feeder_map.csv
b6895600b810fea8e7fdf1222f1e4d069eba9066aee42a6eb555d0f4e01d2539  recording_gaps.csv
7a38b6bde06d33c212b6aa7f5fab56a26313fdcc8609dad04199ca72b4e6d006  schedule_windows.csv
b16875edcae715b67ef3d1555ce3349b4928252163a76f53be3b1dda1b92457a  voltage_sags.csv
```
