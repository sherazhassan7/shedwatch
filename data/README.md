# Data

## Status

The Shedwatch deployment (README.md, *Results*):

* 14 loggers on 6 feeders in Lahore, monitored from 1 December 2024 to 30 June 2026;
* 6,420 logger-days of observation;
* 480 feeder-level interruptions;
* approximately 1,100 voltage sags.

The field records are in this directory as five tables: interruption detections, sag detections, daily logger uptime, schedule windows and the logger-to-feeder map. FIELD_TABLES.md describes them.

`synthetic/` holds a small synthetic dataset that exercises the code end to end.

## Layout

| Path | Content | State |
|---|---|---|
| `feeder_logger_map.csv` | logger to feeder assignment | field data (`FIELD_TABLES.md`) |
| `interruption_detections.csv` | interruption detections, one per logger and feeder event | field data |
| `sag_detections.csv` | voltage sag detections, one per logger and feeder event | field data |
| `logger_uptime_daily.csv` | daily online status of each logger | field data |
| `schedule_windows.csv` | scheduled hours per feeder and day | field data |
| `loggers.csv` | logger registry | header only |
| `events/outages.csv` | interruption records, one per logger and event | header only |
| `events/outage_details.csv` | firmware timing detail per interruption | header only |
| `events/sags.csv` | voltage sag records | header only |
| `events/downtime.csv` | periods when a logger was not observing | header only |
| `schedules/schedules.csv` | posted load-shedding schedules with provenance | header only; see `schedules/README.md` |
| `synthetic/` | synthetic demonstration dataset and its generator | complete; see `synthetic/README.md` |
| `DATA_DICTIONARY.md` | columns, units, vocabularies, raw log formats | |

`analysis/shedwatch_analysis/io.py` loads `data/` when `loggers.csv` has at least one row, and `data/synthetic/` otherwise (`load_dataset("auto")`).

## From logger to table

```
microSD /SWLOG/E*.CSV, S*.CSV      raw firmware logs (DATA_DICTIONARY.md, "Raw firmware logs")
        │  copied at each visit; originals archived read-only outside the repository
        ▼
shedwatch_analysis.ingest           clock reconstruction, end inference, downtime, flags
        ▼
events/*.csv, loggers.csv          curated tables (this directory)
        ▼
analysis/01_data_validation.ipynb  must report no errors before 02–05 are run
```

The ingest rules are in `analysis/METHODS.md` §1.3. Raw logs are not committed, because they are bulky and each card copy must stay byte-identical to what was retrieved. The curated tables are derived from them reproducibly.

## Adding field records

1. Copy each card's `/SWLOG/` directory unchanged into an archive outside the repository, and record a SHA-256 checksum of each file.
2. Fill `loggers.csv` from the installation records (docs/INSTALLATION.md, docs/FIELD_LOG.md).
3. Run the ingest on the concatenated raw logs, for example:

   ```python
   from shedwatch_analysis.ingest import ingest, read_firmware_log, uptime_percentage
   ```

   Then write the four event tables, and set `uptime_percentage` in `loggers.csv`.
4. Add the schedule rules with full provenance (`schedules/README.md`).
5. Run `analysis/01_data_validation.ipynb` and `pytest tests/`, fix or exclude every record with an error, and record what was excluded and why.

## Privacy

The loggers are installed in people's homes and premises, so the published data must not identify the hosts.

* **No personal data.** No names, addresses, telephone numbers, coordinates or photographs of premises appear in `data/`. Consent forms and the logger-to-premises register stay with the field engineer, offline (docs/INSTALLATION.md).
* **Anonymised feeders.** Feeders appear as `F01` … `F06`. The mapping to utility feeder names stays offline as well, because a feeder name together with installation dates could narrow down which households took part.
* **Host activity.** A logger records supply voltage, not the host's electricity use. Interruptions local to one logger (a tripped breaker, the logger unplugged) may still reflect what the host did. They are kept because they are needed to separate feeder-level from local events, and they carry nothing beyond the columns defined in DATA_DICTIONARY.md.
* **Raw logs.** Raw logs carry the same identifiers as the curated tables and nothing more.

## Licence

The field data are licensed under the Creative Commons Attribution 4.0 International licence (CC BY 4.0, https://creativecommons.org/licenses/by/4.0/). The synthetic data and the documentation in this directory are covered by the repository licence (`LICENSE`).
