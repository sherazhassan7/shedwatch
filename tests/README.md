# Python tests

These tests cover:

* the analysis package (`analysis/shedwatch_analysis`);
* the data files;
* the bill of materials;
* the agreement between the analysis and the firmware sources;
* the integrity of the documentation.

They need no hardware. The field tables in `data/field/` are checked for consistency (`test_field_data.py`); everything else runs on the synthetic set.

## Running

From the repository root, with the environment from analysis/requirements.txt:

```
pytest tests/                 # everything
pytest tests/test_schedule.py # one file
pytest tests/ -k consensus    # tests whose names match
```

`conftest.py` puts `analysis/` on the import path and provides two fixtures:

* `repo_root`, the repository root;
* `synthetic`, the synthetic dataset, loaded once per session.

## Contents

| File | Tests | What it checks |
|---|---|---|
| `test_intervals.py` | 11 | Interval algebra on integer milliseconds. Normalisation, half-open containment, set operations, gap closing and coverage counts, by hand-worked cases and by a randomised comparison against a boolean grid. |
| `test_coverage.py` | 7 | Logger observation minus downtime; open installations; feeder states (consensus, partial, single-logger); the 60 s edge tolerance; interruptions outside observation ignored. |
| `test_ingest.py` | 13 | Every inference rule in `ingest.py`, on a hand-written one-day log: event identifiers and feeder mapping; end inferred from the next boot after a battery shutdown; clock reconstruction from `CLOCK_SET`; downtime rules; `END_UNKNOWN`; records without any clock reference; storage outages; uptime. |
| `test_validate.py` | 37 | The synthetic set passes every check. Each record-level check fires on a crafted defect in outages, sags, loggers, schedules and downtime. Validation never modifies its input. |
| `test_schedule.py` | 21 | Day parsing; local-to-UTC window expansion, including windows crossing midnight; supersession by later publications; schedule coverage; worked examples of full and partial overlap; restriction to the comparison domain; pooled ratio of sums; daily breakdowns that sum to the totals; deterministic bootstrap intervals. |
| `test_metrics.py` | 6 | Single-linkage sag clustering; sag extent; sag–interruption association against its chance probability; summaries normalised by observed time; daily counts on local days. |
| `test_calibration.py` | 9 | Recovery of linear and quadratic calibration coefficients; noise floor removed in quadrature; residuals reported; invalid inputs rejected; configuration lines that the firmware's parser accepts. |
| `test_data_files.py` | 28 | Curated table headers on disk, both observed and synthetic. No synthetic record in the observed tables. Synthetic identifiers, flags and dates (outside the project period). The synthetic set is small, and does not mimic the reported totals. Loader fallback and column checks. The generator reproduces the committed synthetic files byte for byte. |
| `test_field_data.py` | 9 | The tables in `data/field/`: durations equal end minus start, recorded plus gap days equal calendar days, feeder assignment agrees across tables, nothing recorded in the shared pause, calibration errors are consistent, and the figures in the README match the tables. |
| `test_curated_field_tables.py` | 8 | The per-logger tables in `data/` are exactly what `build_curated_tables.py` writes from `data/field/`, load without error, pass every validator, and carry every field event. |
| `test_bom.py` | 5 | hardware/bom/BOM.csv: exact header; designators unique and consistent with quantities; costs either blank or complete and arithmetically consistent. |
| `test_firmware_consistency.py` | 5 | Read from the C++ sources as text: event thresholds, valid clock range, log headers, event flag bits and duration categories agree between firmware and analysis. |
| `test_docs.py` | 2 per Markdown file, 1 per notebook, plus 1 | Relative links, images and anchors resolve. Section references (`file.md §N`, `file.md, *Section*`, `notebook NN, section M`) name existing headings, in Markdown files and in notebook text. Headline figures are stated consistently. |

## Relation to the firmware tests

The firmware has its own unit tests in `firmware/test/`: 101 tests in 8 suites, run with `pio test -e native` (firmware/test/README.md).

The two suites meet at the log format and the event definitions:

* **Firmware side.** The firmware tests check that the C++ code produces the specified records.
* **Analysis side.** `test_ingest.py` checks that the analysis reads such records correctly.
* **Both sides.** `test_firmware_consistency.py` checks that the constants on both sides are the same.

## What these tests do not show

* **Correctness of the field data.** The validators and notebooks run on the synthetic set, which exercises the code paths but not the conditions of the field.
* **Notebook execution.** Notebooks are executed by `analysis/run_notebooks.py`, not by pytest. A notebook that runs without errors can still be wrong, which is why the notebooks print their intermediate tables.
* **Other environments.** Only one environment has been tested, and only at the upper end of the version ranges: Python 3.14 on macOS, with the versions listed in analysis/requirements.txt. The lower bounds in that file are reasoned from library changelogs, not tested.
