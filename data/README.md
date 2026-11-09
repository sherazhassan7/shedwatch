# Data

## Status

The Shedwatch deployment (README.md, *Results*):

* 14 loggers on 6 feeders in Lahore, monitored from 1 December 2024 to 30 June 2026;
* 6,417 logger-days of observation;
* 483 feeder-level interruptions;
* 1,106 voltage sags.

The field records are in `field/` as eight processed, feeder-level tables: interruptions, sags, schedule windows, logger deployment, recording gaps, calibration points, clock checks and the logger-to-feeder map. FIELD_TABLES.md describes them and what they show. 

`synthetic/` holds a small synthetic dataset that exercises the code end to end.

## Layout

| Path | Content | State |
|---|---|---|
| `field/interruption_events.csv` | feeder-level interruptions | field data (`FIELD_TABLES.md`) |
| `field/voltage_sags.csv` | feeder-level voltage sags | field data |
| `field/schedule_windows.csv` | posted load-shedding windows per feeder | field data |
| `field/logger_deployment.csv` | installation, removal, firmware, recorded and gap days per logger | field data |
| `field/recording_gaps.csv` | periods a logger did not record, with reasons | field data |
| `field/calibration_points.csv` | bench calibration points per logger | field data |
| `field/clock_history.csv` | clock checks and resynchronisations | field data |
| `field/logger_feeder_map.csv` | logger to feeder assignment | field data |
| `loggers.csv` | per-logger registry in the ingest schema | header only; the deployment table in `field/` covers the same ground |
| `events/outages.csv` | per-logger interruption records | header only; the field tables are feeder-level |
| `events/outage_details.csv` | firmware timing detail per interruption | header only |
| `events/sags.csv` | voltage sag records | header only |
| `events/downtime.csv` | periods when a logger was not observing | header only |
| `schedules/schedules.csv` | posted schedules as rules, with provenance | header only; the windows are in `field/schedule_windows.csv` |
| `synthetic/` | synthetic demonstration dataset and its generator | complete; see `synthetic/README.md` |
| `DATA_DICTIONARY.md` | columns, units, vocabularies, raw log formats | |

`analysis/shedwatch_analysis/io.py` loads the per-logger tables in `data/` when `loggers.csv` has at least one row, and `data/synthetic/` otherwise (`load_dataset("auto")`). The tables in `field/` use a different, feeder-level layout and are not read by the loaders yet; `analysis/field_summary.py` reads them directly.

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
