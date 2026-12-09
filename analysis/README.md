# Analysis

This directory holds the Python package and notebooks that turn the curated logger tables in `data/` into interruption statistics, the actual-versus-scheduled comparison and sag statistics. The methods are specified in [METHODS.md](METHODS.md).

## Status

* **Synthetic data.** The notebooks run on the synthetic demonstration set in `data/synthetic/`.
* **Labelling.** Each synthetic output is labelled in three places:
  * a banner at the top of each notebook;
  * the prefix `[SYNTHETIC, illustrative]` on every printed interpretation;
  * the text "ILLUSTRATIVE: SYNTHETIC DATA, NOT FIELD OBSERVATIONS" stamped on every figure, whose file name also starts with `synthetic_`.
* **The project results.** The synthetic outputs show how the methods work; the project's own results (README.md, *Results*) come from the field tables in `data/field/`, which the notebooks do not read yet. `field_summary.py` recomputes those results.

## Contents

| Path | Content |
|---|---|
| `shedwatch_analysis/` | importable package (below) |
| `01_data_validation.ipynb` … `05_feeder_comparison.ipynb` | analysis notebooks, committed with outputs |
| `run_notebooks.py` | executes the notebooks in order, in place |
| `figures/` | figures written by the notebooks |
| `METHODS.md` | definitions, inference rules, statistics, limitations, references |
| `requirements.txt` | Python dependencies and the tested versions |

### Package `shedwatch_analysis`

| Module | Responsibility |
|---|---|
| `schema` | table columns, vocabularies, thresholds; the machine-readable counterpart of data/DATA_DICTIONARY.md |
| `io` | loaders; `load_dataset("auto")` picks observed or synthetic data |
| `ingest` | raw firmware logs → curated tables: clock reconstruction, inferred ends, downtime (METHODS.md §1.3) |
| `validate` | record-level checks with error and warning severities (METHODS.md §2) |
| `intervals` | exact half-open interval algebra on integer milliseconds |
| `coverage` | logger observation and feeder states: consensus, partial, single-logger (METHODS.md §3) |
| `schedule` | schedule expansion, the R, U, H and J metrics, day bootstrap (METHODS.md §5) |
| `metrics` | feeder summaries, sag clustering, sag–interruption association (METHODS.md §4, §6) |
| `calibration` | least-squares fit of the firmware calibration coefficients (firmware/docs/CALIBRATION.md) |
| `plotting` | figure style, entity colours, provenance label |

The package is tested by `tests/` at the repository root (tests/README.md).

### Notebooks

Run them in order. Notebook 01 must report no validation errors: notebooks 02–05 check this and stop if any error remains.

| Notebook | Question | Figures |
|---|---|---|
| `01_data_validation` | Are the tables consistent and complete enough to analyse? | `01_quality_flags`, `01_observation_coverage`, `01_clock_agreement` |
| `02_outage_analysis` | How often, how long, at what times of day and on which days of the week was the supply interrupted? | `02_duration_ecdf`, `02_hourly_off_share`, `02_daily_off_hours`, `02_weekday_off_hours` |
| `03_schedule_comparison` | How did actual interruptions compare with posted schedules? How is the 34 % computed? | `03_schedule_vs_actual`, `03_metrics_intervals`, `03_sensitivity` |
| `04_power_quality` | How deep, long, frequent by hour and widespread were sags, and do they precede interruptions? | `04_hourly_sag_rate`, `04_magnitude_duration`, `04_dip_table`, `04_sag_extent` |
| `05_feeder_comparison` | Do the feeders differ, and how firmly can they be ranked? What can six feeders show? | `05_rates_intervals`, `05_daily_distribution` |

Figure files are `figures/<prefix><name>.png`, where the prefix is `synthetic_` for synthetic data and empty for field data. Each figure follows the same conventions:

* the notebook shows a table with the same values next to it;
* each feeder keeps one colour in every figure;
* no figure has a second y-axis.

## Running

From the repository root:

```
python -m venv .venv
. .venv/bin/activate
pip install -r analysis/requirements.txt

pytest tests/                          # analysis and data tests
python analysis/run_notebooks.py       # execute 01–05 in place and rewrite the figures
jupyter lab analysis/                  # interactive use (needs: pip install jupyterlab)
```

**Choosing the dataset.** The notebooks call `io.load_dataset("synthetic")`: notebook 01 reads raw firmware logs, which exist only for the synthetic set. `io.load_dataset("observed")` loads the field data in `data/` (`loggers.csv`, `events/`, `schedules/`), built by `python analysis/build_curated_tables.py` from `data/field/`; it passes every validator in `shedwatch_analysis.validate`. `load_dataset("auto")` picks the field data whenever `data/loggers.csv` has rows. Run `python analysis/field_summary.py` for the counts and the actual-against-scheduled comparison (data/FIELD_TABLES.md).

**Regenerating the synthetic set.** Run `python data/synthetic/generate_synthetic.py`. The output is byte-for-byte deterministic, so the committed notebook outputs are reproducible.

## Using the results

* **Read METHODS.md first**, in particular §7.1 on what six feeders can show.
* **Uncertainty.** Every rate and ratio comes with a day-resampling interval. These intervals describe day-to-day variation within the observed period. They are too narrow for inference beyond it (METHODS.md §5.5).
* **Comparisons.** The interruption metrics are site-level rates per observed day, not SAIFI or SAIDI (METHODS.md §4).
