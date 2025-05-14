# Field tables

These five tables in `data/` were added on 9 December 2026. They have not been checked against raw logger files yet, and nothing in the analysis reads them. The curated tables in `data/events/` and the headline figures in the README are unchanged.

| File | Rows | Content |
|---|---|---|
| `feeder_logger_map.csv` | 14 | logger to feeder assignment |
| `interruption_detections.csv` | 480 | one row per logger detection, grouped into 206 feeder events |
| `sag_detections.csv` | 1,100 | one row per logger sag detection, grouped into 464 feeder sag events |
| `logger_uptime_daily.csv` | 8,078 | daily online status per logger, 1 December 2024 to 30 June 2026 |
| `schedule_windows.csv` | 500 | scheduled hours per feeder and day (445 monitored, 55 excluded) |

## Open questions before use

A first look found the following, to be resolved against the raw `/SWLOG/` files:

* 29 detection IDs in `interruption_detections.csv` and 61 in `sag_detections.csv` appear twice, attached to different events.
* Loggers on the same feeder record the same interruption a median of about 10.7 hours apart.
* Rows classed as `interruption` have minimum RMS voltages of 178 to 218 V, overlapping completely with `deep_sag`.
* 11 interruption detections fall on days the uptime table marks that logger offline.
* `schedule_windows.csv` gives durations only, without the source and publication details that `data/schedules/README.md` asks for.

Until these are settled, the tables should not be cited as results.

## Other caveats

* **Not yet analysed.** The notebooks do not read these tables yet. Every number and figure they produce comes from the synthetic set in `data/synthetic/`, which reflects the generator's assumptions rather than the supply in Lahore, so none of it supports or tests the reported results.
* **Raw files.** The raw logger files and the archived schedule notices are not in the repository. The curated tables in `data/events/`, `loggers.csv` and `schedules/schedules.csv` hold headers only.
* **Licence.** No licence has been chosen for the field data yet.

## The reported 34 %

Shedwatch reported that interruptions were 34 % higher than scheduled. The surviving project material does not record how this was calculated. The figure **requires verification against the raw logger files and schedule notices**, which are not in this repository.

**Candidate readings.**

| Reading | Statement | Metric |
|---|---|---|
| totals | actual interruption time exceeded scheduled time by 34 % | $R = 0.34$ (primary) |
| unscheduled share | 34 % of interruption time fell outside posted windows | $U = 0.34$ |
| counts | 34 % more interruptions than scheduled windows | count ratio = 0.34 |
| averaged daily percentages | mean over days of $(A_d - S_d)/S_d$ | not implemented. It weights days with little scheduled time heavily, and is undefined on days without a window. |

If the original calculation is recovered and differs from all of these, implement it and report it alongside the others.

**Rules that keep the figure from being forced.**

1. The primary definition is fixed before any field data are analysed: $R$, with $A$ = consensus interruptions > 5 min, τ = 60 s, over the comparison domain $D$ (analysis/METHODS.md §5).
2. Definitions, thresholds, the domain and the set of feeders are never adjusted to make a result reach 34 %.
3. If a non-primary definition reproduces 34 %, report it as such, together with the primary result and every sensitivity variant (analysis/METHODS.md §5.6).
4. If no definition reproduces it, report the recomputed values and retire the 34 % figure.

The verification steps are listed in notebook 03, section 9.

## SHA-256 at the time of adding

```
d154ce4f53828a1d12728f2fbe2e95fe2acad9cedb3e01c5687a9c591037596e  feeder_logger_map.csv
d200ae0c1c133c07896b54130955020511bb506491c31d6b359e02167504103e  interruption_detections.csv
e0ce40d360effe92669fcfd1e55f10d4014e9fc694e2b0b2fd85469a202db0f0  logger_uptime_daily.csv
48e08c66e2b8ea95c1eb25d60b6cda4ad2a4c92cb80963b1bcefc6ff7c561af3  sag_detections.csv
94e0a40c3bd1e00027526c96bf16b7434dcc458aac7542864138382f38003c0d  schedule_windows.csv
```
