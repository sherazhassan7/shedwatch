# Load-shedding schedules

`schedules.csv` holds the posted load-shedding schedules against which recorded interruptions are compared (analysis/03_schedule_comparison.ipynb). It is published with its header only. The windows that the 2024–2026 deployment was compared against are in `data/field/schedule_windows.csv` (one row per window, with the name of the roster capture it came from). The rule rows below are for schedules with full publication details. No schedule may be added here without the provenance below.

## What a row needs

A notice becomes one or more rows, one per feeder and window rule. Every row must carry:

| Field | Why it is needed |
|---|---|
| `source` | Who published the notice and where: for example, the distribution company's website, or an official social-media account named in full. |
| `source_reference` | A URL, an archive URL (web archive snapshot), or the file name of a screenshot or PDF kept in the project archive. |
| `publication_date` | Notices are revised. The comparison keeps, for each date, the rule from the latest publication, and it measures how far in advance a window was announced. |
| `retrieval_date` | When the notice was captured. A capture made long after publication may show a later revision. |
| `applicable_from`, `applicable_to` | The period the notice covers. Days outside every period have no scheduled baseline and leave the comparison domain. |
| `feeder_id` | The anonymised feeder (`F01` … `F06`). The notice may name feeders or areas; how each name was matched to a feeder goes in `notes`. |
| `days_of_week`, `window_start_local`, `window_end_local`, `timezone` | The expected interruption interval, in local time as published. |

`analysis/shedwatch_analysis/validate.py` rejects a row that lacks any of these fields, has a retrieval date before its publication date, or has malformed times, days or time zone.

## Rules

* **Never reconstruct a schedule from memory**, from interruption records, or from what "usually" happened. A day without a captured notice is a day without a baseline.
* **Record the notice as published.** Do not correct apparent errors in it. If the notice is internally inconsistent, record it as published and describe the problem in `notes`.
* **Keep the capture.** Keep a copy of each notice (screenshot, PDF or HTML) in the project archive, under the name given in `source_reference`. Do not commit the captures here unless their terms of use allow redistribution.
* **Keep revisions apart.** A revised notice is a new row with its own `publication_date`, never an edit of the old row.

## Example

The synthetic set (`data/synthetic/schedules.csv`) shows the format: a superseding revision, a weekday-only rule, days left without a schedule, and a window that crosses midnight. Its rows are invented, say so in `source`, and must not be copied here.
