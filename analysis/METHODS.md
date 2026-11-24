# Analysis methods

This document specifies how Shedwatch logger records become the numbers in the notebooks. It covers definitions, inference rules, statistics and their limits. The code that implements each rule is named next to it. Section numbers are cited by the notebooks.

## 1. Measurement and data model

### 1.1 Measurement chain

The logger firmware turns the voltage at a household socket into event records (firmware/README.md, *Measurement chain*). The analysis depends on the following properties of that chain.

| Stage | What happens | Property the analysis relies on |
|---|---|---|
| Sensing | A plug-in transformer and a divider scale 230 V at the socket to about 566 mV RMS at the ADC (hardware/DESIGN.md §3). | Each logger is calibrated to the 230 V scale (firmware/docs/CALIBRATION.md). |
| Sampling | The ADC samples at 2 kHz: 40 samples per nominal cycle, grouped into half-cycle frames of 20 samples. Missed samples, timing faults and ADC errors make a frame invalid. | Invalid data never create events; they set flags (`INVALID_WINDOWS`, `DATA_GAP`). |
| RMS | Every half cycle, the RMS of the last full cycle (40 samples) is computed: exact variance (DC removed), noise floor removed in quadrature, calibration applied. This is the $U_{rms(1/2)}$ of IEC 61000-4-30, without synchronisation to zero crossings. | Computational error below 1 % at 49.5 Hz, and within 0.5 V at 50 Hz (firmware unit tests). |
| Classification | A state machine runs NORMAL → SAG → INTERRUPTION → RESTORED.<br>• A sag starts below 90 % of 230 V for at least 20 ms and ends at or above 92 %.<br>• An interruption starts below 10 % for at least 20 ms and ends at or above 12 %.<br>• The restore hold is 1 s and the recovery timeout 60 s. | The thresholds are those of IEEE Std 1159 (sag 0.1–0.9 pu, interruption below 0.1 pu). Durations are resolved to about one half cycle. |
| Timestamping | Durations use 64-bit monotonic time. Start times are in UTC from a DS3231 real-time clock, checked hourly and set by hand at visits. | Durations are unaffected by clock steps. Start times carry the clock's error (§3, edge tolerance). |
| Storage | Event and status records are written at once. Minute summaries are built from 10-cycle (200 ms) RMS values. | Lost records are counted and become downtime (§1.3). |

Each event record belongs to one logger. It carries:

* its start time (UTC and monotonic) and duration;
* the minimum RMS voltage and the residual voltage;
* pre-event sag and recovery timings;
* the end reason and flags (data/DATA_DICTIONARY.md).

### 1.2 Time, units, identifiers and tables

* **Instants** are UTC, ISO 8601, with millisecond resolution. Internally they are integer milliseconds since the Unix epoch (`intervals.to_ms`).
* **Local time** is Pakistan Standard Time (`Asia/Karachi`, UTC+05:00, no daylight saving time). It is used only where the question is about local time: schedule windows, local calendar days and hour of day.
* **Time sets.** Every time set (observed time, interruptions, schedule windows) is a union of half-open intervals [start, end). Touching intervals merge and empty ones vanish (`intervals.IntervalSet`), so an interruption ending at the instant a sag begins does not overlap it. All set arithmetic in §3–§5 is exact on integer milliseconds.
* **Voltages** are RMS volts. Residual voltage $u$ is the minimum RMS voltage as a percentage of the 230 V nominal. Sag depth is $100 - u$.
* **Identifiers.** Loggers are `SW-L01` … `SW-L14` and feeders `F01` … `F06`. Synthetic identifiers start with `SYN-` (data/DATA_DICTIONARY.md, *Identifiers*).

The curated tables and their columns are defined in data/DATA_DICTIONARY.md and, in machine-readable form, in `shedwatch_analysis/schema.py`. The loaders reject a table whose header differs from the schema, in either direction (`io._read`).

| Table | One row per | Used for |
|---|---|---|
| `loggers.csv` | logger | installation period, feeder assignment |
| `events/outages.csv` | interruption seen by one logger | §3–§5, §7 |
| `events/outage_details.csv` | interruption (firmware timing detail) | §6.5 |
| `events/sags.csv` | sag seen by one logger | §6 |
| `events/downtime.csv` | period when a logger was not observing | §3 |
| `schedules/schedules.csv` | schedule rule (one notice, one feeder, one window rule) | §5 |

### 1.3 From firmware logs to curated tables

`shedwatch_analysis.ingest` converts the raw event and status logs (data/DATA_DICTIONARY.md, *Raw firmware logs*) into the curated tables. The rules are deterministic. Every inference is marked in `data_quality_flag`, so an inferred value can always be told apart from a measured one.

1. **Reading.**
   * Rotated log files are concatenated. Repeated header lines are skipped.
   * A line with the wrong number of fields (typically a record truncated by power loss) is counted as malformed and dropped.
   * Event records from loggers missing from the registry are dropped and listed in the ingest report.
2. **Identity.** `event_id` is `<logger_id>-B<boot:4>-E<seq:5>`. The boot counter is kept in the ESP32's non-volatile storage, so identifiers stay unique when a card is replaced.
3. **Clock reconstruction.**
   * An event logged while the real-time clock was invalid carries only monotonic time (`CLOCK_UNVERIFIED`).
   * If the same boot session later logs `CLOCK_SET`, the event's UTC time is $t_{\text{UTC}} = \text{utc}(\text{CLOCK\_SET}) - \text{mono}(\text{CLOCK\_SET}) + \text{mono}(\text{event})$, and the flag becomes `CLOCK_RECONSTRUCTED`.
   * Monotonic time does not jump within a session, so the reconstruction is exact apart from the error of the clock setting itself. Drift of the ESP32's crystal oscillator over the interval adds to it (of the order of 10 ppm, about 1 s per day).
   * Events from a session that never set its clock cannot be placed in time. They are dropped and counted (`unplaceable_events`).
4. **Ends inferred from a boot.**
   * A logger whose battery runs out during an interruption closes the event with `end_reason = SHUTDOWN`. It then sleeps until its adapter is powered again, which reboots it.
   * The interruption's end is taken as the next `BOOT` time (`END_INFERRED_FROM_BOOT`). The sleep is not counted as downtime, because the supply state is known: off.
   * With no later boot, the end is unknown (`END_UNKNOWN`, empty `end_timestamp`).
   * A sag truncated by shutdown keeps its recorded duration and is flagged `END_UNKNOWN`.
5. **Event type.**
   * Interruptions are classified by their final duration into the IEEE Std 1159-2019 categories: momentary ≤ 3 s, temporary ≤ 60 s, sustained > 60 s; `interruption_unknown_duration` when the end is unknown.
   * The firmware's own duration category is not used, because inferred ends change durations.
6. **Downtime.** For each pair of consecutive boots of a logger, the logger was not observing:
   * from its `SHUTDOWN` record, if the session ended cleanly (`clean_shutdown`), unless that shutdown is the inferred-end case in rule 4;
   * otherwise from the last heartbeat time recorded in the session file, as reported by the next boot's `UNCLEAN_PREVIOUS` record (`unclean_reset`). The heartbeat runs every 60 s, so this over-estimates downtime by up to about one minute;
   * otherwise from the session's last status record (`unknown`).
7. **Storage failures.**
   * While the card is unavailable, the firmware keeps records in RAM until its buffers fill. `STORAGE_RECOVERED` reports the first dropped *event* record and the number of records lost.
   * Downtime runs from the first dropped event record to recovery (`storage_failure`). Up to that point the event record is complete. A storage outage in which nothing was dropped is not downtime.
8. **Merging.** Overlapping downtime intervals of one logger are merged. The merged interval keeps a single cause, or `unknown` when the causes differ.
9. **Uptime.** `uptime_percentage` is the observed share of [installation, removal), $100 \cdot |O_\ell| / |[\text{inst}, \text{rem})|$, with $O_\ell$ as in §3.

What ingest does **not** do:

* it does not correct voltages (calibration is applied in the firmware);
* it does not align clocks between loggers;
* it does not merge records of the same event from different loggers. That happens in §3, on time sets.

## 2. Validation

`validate.run_all` applies record-level checks; `01_data_validation.ipynb` adds dataset-level ones.

* **Errors** must be fixed or the record excluded before any other notebook runs. Notebooks 02–05 stop if an error remains.
* **Warnings** mark records that are usable with care.
* Every exclusion must be recorded with its reason in the analysis that makes it.

| Table | Check | Severity | Rule |
|---|---|---|---|
| loggers, events, schedules | `missing_key`, `duplicate_key` | error | key present and unique |
| events, downtime | `flag_missing`, `flag_vocabulary` | error | flag present; tokens from the vocabulary (warning if `OK` is combined with other tokens) |
| events | `unknown_logger`, `feeder_mismatch` | error | logger in registry; `feeder_id` equals the registry's |
| events | `outside_installation` | error | start inside [installation, removal] |
| events | `timestamp_parse` | error | start parses as ISO 8601 |
| loggers | `id_format`, `missing_feeder`, `missing_installation`, `removal_before_installation`, `uptime_range`, `status_vocabulary` | error | as named; uptime in [0, 100] |
| loggers | `status_consistency` | warning | an `active` logger has no removal date |
| outages | `missing_end` | error | end empty only with `END_UNKNOWN` |
| outages | `end_before_start` | error | end ≥ start |
| outages | `duration_mismatch` | error | `duration_seconds` equals end − start within 1 s |
| outages | `voltage_range` | error | minimum voltage in [0, 27.6) V, the interruption end threshold |
| outages | `event_type_vocabulary`, `event_type_consistency` | error, warning | type in vocabulary; type agrees with the IEEE 1159 category of the duration |
| outages | `overlap_same_logger` | error | no two interruptions of one logger overlap (a sign of duplicated ingest) |
| sags | `duration_range` | error | duration ≥ 10 ms (half a cycle) |
| sags | `voltage_range` | error | minimum RMS voltage in [0, 207) V |
| sags | `below_interruption_threshold` | warning | minimum below 23 V only with `RECLASSIFIED` |
| sags | `depth_consistency` | error | `sag_depth_percentage` equals $100\,(230 - V_{min})/230$ within 0.1 percentage point |
| downtime | `timestamp_parse`, `end_before_start`, `cause_vocabulary`, `unknown_logger` | error | as named |
| schedules | `missing_source`, `missing_source_reference`, `missing_feeder_id`, missing dates | error | provenance complete (data/schedules/README.md) |
| schedules | `period_order`, `retrieval_order` | error | applicable_to ≥ applicable_from; retrieval ≥ publication |
| schedules | `time_format`, `zero_length_window`, `days_vocabulary`, `timezone` | error | `HH:MM`; start ≠ end; `DAILY`, ranges or lists of days; IANA zone |

Dataset-level checks in notebook 01:

* each outage has exactly one detail row, and the logger part of each `event_id` matches `logger_id`;
* gaps in event sequence numbers within a boot session, meaning records that were detected but not stored;
* the registry's `uptime_percentage` is recomputed from the downtime table;
* no sag starts strictly inside an interruption of the same logger;
* clock agreement between loggers on the same feeder, from matched interruption starts.

**Tolerances.** The tolerances are engineering choices, not values taken from a standard:

* *1 s for `duration_seconds`.* Ingest writes durations rounded to 1 ms, so the tolerance only catches hand edits and broken joins.
* *±60 s for matching interruption starts across loggers.* This is the edge tolerance of §3, used for the same reason.

**What validation cannot detect.** Validation finds inconsistency, not inaccuracy. All of the following pass every check:

* an uncalibrated logger;
* a logger assigned to the wrong feeder;
* a logger plugged in behind a UPS or inverter.

The safeguards against these are procedural: calibration (firmware/docs/CALIBRATION.md) and installation records (docs/INSTALLATION.md).

### 2.1 Cleaning and missing data

The analysis never edits a record and never imputes a missing value.

* **Exclusion.** Records with validation errors are excluded, and each exclusion is recorded.
* **Periods to exclude.** Periods that the field log identifies as unusable are added to the downtime table with cause `maintenance` or `unknown`. Examples are a socket later found to be backed by an inverter, or a logger found moved. Those periods then leave the observation set instead of being deleted.

| Gap | Where it comes from | Treatment |
|---|---|---|
| Logger not observing: reset, shutdown not caused by an interruption, storage failure | downtime table (§1.3) | removed from the logger's observation $O_\ell$. It is never counted as supply on or off. |
| Interruption with unknown end (`END_UNKNOWN`) | battery exhausted and no later boot | excluded from the interval sets and counted in notebook 01. Interruption time becomes a lower bound. |
| Event that cannot be placed in time | the session never set its clock | dropped at ingest and counted in the ingest report |
| Records lost while the card was unavailable | `STORAGE_RECOVERED` | downtime from the first dropped event record |
| Invalid or gap-affected windows inside an event | firmware flags | record kept, flag carried into `data_quality_flag` |
| Days without a published schedule | schedule table | outside the comparison domain $D$ (§5) |
| Partly observed days (installation, removal, downtime) | observation sets | rates use observed hours as exposure. Day-level plots mark days observed for less than 20 h, and distribution tests use only days observed for at least 20 h. |

## 3. Observation and feeder states

**Logger observation.**

$$O_\ell = [\text{installation}_\ell, \text{removal}_\ell) \setminus \text{downtime}_\ell$$

(`coverage.logger_observation`). A logger still installed is observed up to a stated horizon.

**Logger interruptions.** $I_\ell$ is the union of the logger's interruption records with a known end, restricted to $O_\ell$ (`coverage.logger_interruptions`). Records flagged `END_UNKNOWN` cannot be placed as intervals. They are excluded from $I_\ell$, which therefore understates interruption time when such records exist. Notebook 01 counts them.

**Feeder states.** For feeder $f$ with loggers $\ell \in L_f$, let $n_{obs}(t)$ be the number of loggers observing at time $t$, and $n_{off}(t)$ the number of those reporting an interruption (`coverage.feeder_states`, `intervals.coverage_counts`):

| State | Definition | Meaning |
|---|---|---|
| `observed` | $n_{obs} \ge 1$ | the feeder is watched |
| `off_consensus` | $n_{obs} \ge 1$ and $n_{off} = n_{obs}$; gaps shorter than τ closed | feeder-level interruption |
| `off_any` | $n_{off} \ge 1$; gaps shorter than τ closed | some observing logger is off |
| `off_partial` | $1 \le n_{off} < n_{obs}$; pieces shorter than τ dropped | local interruption: LV circuit, service drop, the host's socket |
| `single_logger` | $n_{obs} = 1$ | consensus cannot be tested |

**Edge tolerance τ = 60 s.**

Two loggers on the same feeder do not record the same feeder-wide interruption at the same instants. Their edges differ because of:

* relative clock error;
* switching sequences that restore parts of a feeder at different times;
* detection timing, which is the smallest contribution (about 10 ms).

Each of these leaves short `off_partial` slivers at the edges of every feeder interruption, and may split one consensus interval into two.

Relative clock error is bounded as follows:

* Each DS3231 is specified at ±2 ppm from 0 °C to +40 °C, and ±3.5 ppm over its full temperature range.
* Two loggers can therefore drift apart by up to about 0.6 s per day.
* Over a month between clock settings, that is up to about 18 s.

τ is set above that bound and well below the two time scales the analysis resolves:

* the 5-minute sustained-interruption boundary (§4);
* hour-long load-management windows (§5).

Its effects are:

* consensus intervals separated by less than 60 s are merged, which can reduce counts but hardly changes durations;
* partial pieces shorter than 60 s are not counted as local interruption time.

Notebook 03, section 6 repeats the comparison with τ = 300 s.

**Single-logger time.** When only one logger observes, every interruption it records counts as feeder-level, so feeder interruption time is an upper bound over that time. Notebooks 02 and 05 report each feeder's `multi_logger_share` so that this can be taken into account.

**LV and MV.** The loggers sit on low-voltage circuits. Consensus among loggers behind *one* distribution transformer establishes a transformer-level interruption, not an 11 kV feeder interruption. The registry does not record transformers, so "feeder-level" here means "common to the observing loggers on the feeder".

## 4. Interruptions

Two levels of record are analysed (`02_outage_analysis.ipynb`), and each uses its own duration convention.

| Level | Source | Duration categories |
|---|---|---|
| logger records | `outages.csv` | IEEE Std 1159-2019: momentary ≤ 3 s, temporary 3 s – 1 min, sustained > 1 min |
| feeder interruptions | `off_consensus` (§3) | IEEE Std 1366-2022: sustained > 5 min, momentary ≤ 5 min |

The two standards use "sustained" for different thresholds, so every table states which one it uses.

**Exposure normalisation.** Rates divide by observed time, never by calendar time, so logger downtime does not lower the apparent rate (`metrics.feeder_summary`). The denominators are:

* observed feeder-days $|O_f|$ for feeder interruptions;
* logger-days $\sum_{\ell \in L_f} |O_\ell|$ for logger records (momentary interruptions, sags).

| Metric | Definition |
|---|---|
| interruptions per day | number of sustained (> 5 min) consensus intervals / observed days |
| interruption hours per day | total sustained consensus time (h) / observed days |
| availability | $1 - \lvert\text{off\_consensus}\rvert / \lvert O_f\rvert$, all durations |
| median duration | median of the sustained consensus intervals |
| hour-of-day share | for each local clock hour: interruption time in that hour / observed time in that hour, pooled over the deployment |
| daily hours | sustained interruption hours per local day, scaled to 24 observed hours. Days observed for less than 20 h are marked, because the scaling rests on less exposure. |
| day-of-week means | mean daily hours (scaled to 24 h) for each local weekday, from fully observed days (≥ 20 h) only; the number of days is shown with each mean |

**Why these are not SAIFI and SAIDI.**

IEEE Std 1366 defines its indices per customer:

$$\text{SAIFI} = \frac{\sum N_i}{N_T}, \qquad \text{SAIDI} = \frac{\sum r_i N_i}{N_T},$$

where $N_i$ is the number of customers interrupted, $r_i$ the restoration time and $N_T$ the number of customers served.

The loggers observe the supply at 14 points. They do not see how many customers an interruption affected, and the project does not know $N_T$ for any feeder. The metrics above are **site-level frequency and duration of interruptions per observed day**.

They would equal SAIFI and SAIDI (scaled to a year) only if every customer on a feeder experienced every consensus interruption. Partial outages and sectionalising contradict that assumption. The metrics also do not apply IEEE 1366's major event day classification, whose 2.5 β method needs about five years of daily SAIDI history.

They must not be compared directly with SAIFI or SAIDI reported by a utility.

**Momentary interruptions** are counted from logger records, per logger-day. Their durations are comparable to the clock disagreement between loggers, so consensus would miss them.

## 5. Schedule comparison

Implemented in `shedwatch_analysis.schedule` and `03_schedule_comparison.ipynb`.

### 5.1 Sets

For one feeder (all sets are unions of intervals, and $|X|$ is total duration):

| Symbol | Definition |
|---|---|
| $O$ | observed time (§3) |
| $P$ | local calendar days to which at least one published schedule rule applies (`schedule_coverage`) |
| $D = O \cap P$ | comparison domain |
| $S$ | scheduled interruption windows, expanded to UTC (§5.2) |
| $A$ | actual interruptions: `off_consensus` intervals longer than 5 min, τ = 60 s (primary definition) |

Restricting to $D$ is essential:

* outside $O$, interruptions are unobserved, which would lower $|A|$;
* outside $P$, there is no baseline, which would raise $|A|$ without raising $|S|$.

Days on which load management continued without a published notice are therefore excluded. The result describes days with a published schedule only.

### 5.2 Expanding schedules

`expand_schedules` turns each rule into one window per applicable local day:

* The local window is converted to UTC in the rule's time zone.
* A window whose end is not after its start (e.g. 23:30–00:30) ends on the next day.
* Where several publications cover the same feeder and local date, only the windows of the latest `publication_date` are kept: a revised notice supersedes the earlier one for the dates it covers.
* Rules come only from captured notices with full provenance (data/schedules/README.md). A schedule is never reconstructed from memory or from interruption records.

Notebook 03, section 3 reports two quantities for each rule:

* **Lead time**: publication to first applicable day. A negative value means the notice appeared after it took effect.
* **Retrieval lag**: publication to capture. A long lag means a later revision may have been captured instead.

### 5.3 Metrics

$$R = \frac{|A\cap D| - |S\cap D|}{|S\cap D|}, \quad
U = \frac{|(A\cap D)\setminus S|}{|A\cap D|}, \quad
H = \frac{|A\cap S\cap D|}{|S\cap D|}, \quad
J = \frac{|A\cap S\cap D|}{|(A\cup S)\cap D|}$$

| Metric | Reads as |
|---|---|
| $R$, excess ratio | actual interruption time relative to scheduled time |
| $U$, unscheduled share | fraction of actual interruption time outside every posted window |
| $H$, adherence | fraction of scheduled time with the supply actually off |
| $J$, Jaccard overlap | agreement of the two sets (Jaccard 1912); 1 when they coincide |
| count ratio | $(N_A - N_S)/N_S$, with $N_A$ the interruptions starting in $D$ and $N_S$ the windows wholly inside $D$ |

The metrics are linked by an identity:

$$R = H + \frac{|(A\cap D)\setminus S|}{|S\cap D|} - 1$$

One value of $R$ is therefore consistent with very different mixes of adherence and unscheduled interruption. Notebook 03, section 2 shows two cases with the same $R = 0.34$: one with $U = 25.4\,\%$, the other with $U = 40.3\,\%$. **$R$ is never reported without $U$ and $H$.**

The count ratio ignores duration, and it depends on how interruptions are split or merged (τ). It is reported, but not as a primary measure.

Across feeders, results are **pooled as ratios of sums**: hours are summed over feeders before dividing. Every observed scheduled hour therefore weighs the same, and a feeder with little scheduled time cannot dominate. This is not the same as averaging per-feeder or per-day percentages.

### 5.4 The 34 % result

The field tables give $R = 0.344$ over all 497 scheduled windows and $R = 0.617$ over the 413 windows in periods when the feeders were observed. The first is the reported 34 %; the second leaves out the 153 scheduled hours that fall in the shared recording pause. Both are set out in data/FIELD_TABLES.md, *Actual against scheduled interruption time*, together with $U = 99.0\,\%$ and $H = 1.6\,\%$.

### 5.5 Uncertainty

Intervals are 95 % percentile bootstrap intervals (Efron and Tibshirani 1993), computed by `schedule.bootstrap_ratio`:

* **Resampling unit.** Local days, with paired (numerator, denominator) hours per day from `daily_breakdown`. The days are a feeder's own days for per-feeder intervals, and all feeder-days for the pooled interval.
* **Settings.** 5,000 resamples; seed 20250201.
* **R.** Its interval is the interval of $\sum A_d / \sum S_d$, shifted by −1.

Days are treated as exchangeable. Load-management regimes persist for days or weeks, so the intervals are too narrow. They describe day-to-day variation within the observed period and are not inferential statements about other periods or feeders.

### 5.6 Sensitivity

Each variant changes one choice from the primary definition (notebook 03, section 6):

| Variant | Change |
|---|---|
| all durations | interruptions ≤ 5 min included in $A$ |
| > 60 s | IEEE 1159's sustained boundary instead of IEEE 1366's |
| any logger, > 5 min | $A$ from `off_any`, which includes LV-local interruptions |
| any logger, all durations | both of the above |
| edge tolerance 300 s | τ = 300 s |

### 5.7 Method check

The synthetic generator also writes the true feeder interruptions it simulated (`truth_feeder_interruptions.csv`). Notebook 03, section 7 computes $R$ from those true intervals and from the logger records over the same domain. The difference measures how much measurement, ingest and consensus move the result. Field data have no such ground truth; the check validates the pipeline, not the field records.

## 6. Power quality

Sags are detected by the firmware (firmware/README.md, *Measurement chain*):

* **Detection quantity.** The one-cycle RMS voltage, refreshed every half cycle.
* **Start and end.** A sag starts below 90 % of 230 V for at least 20 ms and ends at or above 92 %.
* **Interruptions.** An excursion below 10 % that lasts at least 20 ms is an interruption. A shorter one is recorded as a sag flagged `RECLASSIFIED`.
* **Instrument class.** The firmware follows the dip definitions of IEC 61000-4-30 and IEEE Std 1159, but is not a Class A or Class S instrument.

Analysis in `04_power_quality.ipynb` and `metrics.py`:

### 6.1 Magnitude and duration

Each sag is plotted as residual voltage $u$ against duration, with the lower boundary of the ITI (CBEMA) curve as a reference. The boundary is: 0 % up to 20 ms, 70 % up to 0.5 s, 80 % up to 10 s, then 90 % (ITI 2000). The curve was written for 120 V, 60 Hz information-technology equipment. It is a familiar reference for ride-through, not a limit for a 230 V supply.

### 6.2 Residual voltage × duration grid

Sags are counted in the dip classification grid of EN 50160:2010:

* residual voltage rows: 90 > u ≥ 80, 80 > u ≥ 70, 70 > u ≥ 40, 40 > u ≥ 5 and 5 > u (%);
* duration columns: 10–200 ms, 0.2–0.5 s, 0.5–1 s, 1–5 s and 5–60 s.

The grid is a reporting format only. The firmware's thresholds differ from EN 50160 in three ways:

* **Minimum duration.** It is 20 ms, so the first column starts at 20 ms in practice.
* **Interruption threshold.** The firmware uses IEEE 1159's 10 %, not EN 50160's 5 %. Events with residual voltage between 5 % and 10 % lasting 20 ms or more are therefore recorded as interruptions, not dips. The 40 > u ≥ 5 row lacks that band, and the 5 > u row holds only `RECLASSIFIED` records.
* **Long sags.** Sags longer than one minute fall outside the grid and are counted separately.

### 6.3 Spatial extent

Sags on one feeder are grouped into a disturbance when their start times are within 2 s of the previous sag in the group (single-linkage clustering in time; `metrics.sag_clusters`). The 2 s tolerance exceeds the clock disagreement between loggers (notebook 01, section 7). It also allows chaining: on a disturbed day, a run of sags each within 2 s of the next becomes one disturbance.

| Extent | Rule | Likely origin |
|---|---|---|
| `feeder_wide` | reported by every logger observing at its start | upstream: 11 kV network or beyond |
| `local` | reported by some, but not all, observing loggers | LV circuit, nearby motor starting |
| `single_logger_coverage` | fewer than two loggers observing | undetermined |

### 6.4 Do sags precede interruptions?

For the $n$ sustained feeder interruptions (> 5 min), let $k$ be the number with at least one sag disturbance starting in the $w = 10$ min before onset (`metrics.sag_interruption_association`).

* **Chance level.** A homogeneous Poisson process with the feeder's disturbance rate $\lambda$, estimated over supply-on time (observed time minus `off_any`), gives $p_0 = 1 - e^{-\lambda w}$.
* **Test.** A one-sided binomial test of $k$ out of $n$ against $p_0$.

The Poisson model ignores clustering of sags in time (weather, load peaks), which makes the test anti-conservative. Its results are indicative. They are not corrected for testing several feeders.

### 6.5 Onset and recovery signatures

From `outage_details.csv`, for non-momentary interruptions:

* **Gradual onset.** `pre_event_sag_ms` > 20 ms, meaning more than one cycle between the sag and interruption thresholds.
* **Slow recovery.** `recovery_ms` > 1 s: the time from restoration to recovery above 92 %.

A switching step gives about one cycle for both. The signatures suggest a fault-like collapse or cold-load pickup, but they are signatures, not diagnoses.

### 6.6 Temporal patterns

The sag rate by local hour is:

* the number of a feeder's sag records starting in that clock hour,
* divided by the logger-hours its loggers observed in that clock hour with the supply on (observation minus each logger's own interruptions),
* expressed per 100 logger-hours.

The counts are logger records, so a feeder-wide sag seen by two loggers counts twice. Extent is handled in §6.3.

## 7. Feeder comparison

Implemented in `05_feeder_comparison.ipynb`.

* **Rates.** Interruptions and interruption hours per observed feeder-day, and sags per logger-day, all as ratios of sums.
* **Intervals.** Day-resampling percentile bootstrap within each feeder (5,000 resamples; seed 20250201).
* **Distribution tests.** On fully observed days (≥ 20 h observed), daily interruption hours scaled to 24 h are compared:
  * across feeders with the Kruskal–Wallis test (Kruskal and Wallis 1952);
  * pairwise with Mann–Whitney tests (Mann and Whitney 1947), adjusted with Holm's step-down procedure (Holm 1979).
* **Rank stability.** The share of bootstrap resamples in which each feeder has the highest and the lowest interruption hours per day.

These tests treat days as independent, and consecutive days under one load-management regime are not. Their p-values are a screen, not confirmation.

### 7.1 Limits of a six-feeder deployment

The deployment had 14 loggers on 6 feeders. That supports statements about **those six feeders over the periods they were observed**, and little beyond. The reasons are stated here so that they are not rediscovered from the results.

* **Too few units for between-feeder variation.**
  * Six feeders give a between-feeder standard deviation with $n - 1 = 5$ degrees of freedom.
  * For normally distributed feeder means, the 95 % confidence interval for a standard deviation estimated from six values runs from **0.62 to 2.45 times the estimate**: $\sqrt{5/\chi^2_{0.975,5}}$ to $\sqrt{5/\chi^2_{0.025,5}}$.
  * A random-effects model with "feeder" as a factor would rest on that same estimate.
* **Non-random selection.** The feeders were chosen where loggers could be installed with permission, not sampled from the feeders of Lahore or of the distribution company. Nothing supports extrapolation to a feeder population, a utility-wide schedule-adherence figure, or a city-wide interruption rate.
* **Confounding.** Each feeder is observed:
  * at specific sites, behind specific transformers;
  * in specific months.

  Feeder identity is therefore confounded with site (LV environment, transformer loading), season and installation period. Differences cannot be attributed to network configuration, load, theft or maintenance without data on those factors.
* **Seasons.** Load management varies with demand, and demand varies with temperature. The deployment ran from 1 December 2024 to 30 June 2026, and loggers were installed and removed at different times. Feeders observed in different months are not directly comparable. Exposure normalisation corrects for downtime, not for season. A fair comparison restricts all feeders to common periods; with few overlapping days that leaves little data.
* **Shared upstream events.** Feeders supplied from the same grid station share its outages, and a transmission event affects many feeders at once. Feeder observations are then correlated, and tests that treat feeders as independent overstate the evidence for differences.
* **Multiplicity.** Six feeders give 15 pairwise comparisons, and further ones arise across metrics. Holm's procedure controls the pairwise family within one metric only.
* **Single-logger feeders.** On a feeder observed by one logger, local and feeder-level interruptions cannot be separated (§3). Its rates are upper bounds, and it should not be ranked against multi-logger feeders without saying so.

Wider claims would need:

* many more feeders, sampled (e.g. stratified by grid station and feeder category);
* several loggers per feeder behind different transformers;
* concurrent observation periods long enough to cover the seasons.

### 7.2 Statistical assumptions

| Procedure | Assumption | Effect when it fails |
|---|---|---|
| day-resampling bootstrap (§5.5, §7) | local days, or feeder-days when pooled, are exchangeable | multi-day load-management regimes and seasonal trends make the intervals too narrow |
| pooling as ratio of sums (§5.3) | a definition, not an assumption: every observed hour weighs the same | differs from an average of per-day or per-feeder percentages |
| Kruskal–Wallis, Mann–Whitney (§7) | independent observations; reading the result as a shift in location also needs similarly shaped distributions | serial dependence between days makes p-values too small |
| Holm adjustment (§7) | none about dependence: it controls the family-wise error rate under any dependence | it covers only the family of tests it is applied to |
| Poisson baseline and binomial test (§6.4) | sags occur homogeneously in supply-on time; interruptions are independent | clustering by weather or load understates $p_0$, so the test is anti-conservative |
| consensus (§3) | loggers on a feeder share its 11 kV supply; edge differences are below τ | loggers behind a single transformer, or clock errors above τ, mislabel feeder and local time |
| interval for a standard deviation (§7.1) | feeder means roughly normal | used only to show the order of magnitude of the uncertainty |

## 8. Reproducibility

| Item | Location |
|---|---|
| environment | `analysis/requirements.txt` (lower bounds and the versions tested) |
| analysis code | `analysis/shedwatch_analysis/`, tested by `tests/` (`pytest`) |
| synthetic data | `data/synthetic/generate_synthetic.py`, seed 20300603, byte-for-byte deterministic; a test regenerates the files and compares |
| bootstrap | seed 20250201, 5,000 resamples (notebooks 03 and 05) |
| notebooks | executed top to bottom, in order, by `analysis/run_notebooks.py`; outputs committed, per-cell execution metadata stripped |
| figures | `analysis/figures/`, written only by the notebooks; prefixed `synthetic_` when built from synthetic data, and stamped with the provenance label |
| field data provenance | raw card copies archived outside the repository with SHA-256 checksums (data/README.md, *Adding field records*) |

Results are reproducible from the curated tables. The curated tables are reproducible from the raw logs, but only once those logs are archived (data/README.md).

## 9. References

* Efron, B., and Tibshirani, R. J. (1993). *An Introduction to the Bootstrap*. Chapman & Hall/CRC.
* EN 50160:2010. *Voltage characteristics of electricity supplied by public electricity networks*. CENELEC.
* Holm, S. (1979). A simple sequentially rejective multiple test procedure. *Scandinavian Journal of Statistics*, 6(2), 65–70.
* IEC 61000-4-30:2015+AMD1:2021. *Electromagnetic compatibility (EMC) – Part 4-30: Testing and measurement techniques – Power quality measurement methods*. International Electrotechnical Commission.
* IEEE Std 1159-2019. *IEEE Recommended Practice for Monitoring Electric Power Quality*. IEEE.
* IEEE Std 1366-2022. *IEEE Guide for Electric Power Distribution Reliability Indices*. IEEE.
* Information Technology Industry Council (ITI) (2000). *ITI (CBEMA) Curve Application Note*.
* Jaccard, P. (1912). The distribution of the flora in the alpine zone. *New Phytologist*, 11(2), 37–50.
* Kruskal, W. H., and Wallis, W. A. (1952). Use of ranks in one-criterion variance analysis. *Journal of the American Statistical Association*, 47(260), 583–621.
* Mann, H. B., and Whitney, D. R. (1947). On a test of whether one of two random variables is stochastically larger than the other. *Annals of Mathematical Statistics*, 18(1), 50–60.
