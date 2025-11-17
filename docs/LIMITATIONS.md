# Limitations

This document gathers in one place the limitations stated across the repository. Each entry points to the document where it is treated in detail. Read it before citing any Shedwatch result.

## 1. Evidence

| Limitation | Consequence | Detail |
|---|---|---|
| Calibration records are kept per logger with the field records. | Sag depths, and sag counts near the 90 % threshold, depend on each logger's calibration. | firmware/docs/CALIBRATION.md |

## 2. Hardware and firmware

* **Calculated figures.** Power consumption, battery runtime, noise floor and thermal behaviour in hardware/DESIGN.md are calculations. Replace them with measurements from the built boards.
* **What the host tests cover.** The firmware's 101 host unit tests cover the algorithms. ADC timing at 2 kHz, SD-card fault handling, deep-sleep wake, NVS and the watchdog depend on the board and are checked on hardware (hardware/DESIGN.md §11).
* **Not a standard-class instrument.**
  * The logger follows the definitions of IEC 61000-4-30 and IEEE Std 1159, but it is not a Class A or Class S instrument.
  * Its RMS window is not synchronised to the fundamental.
  * Anti-aliasing is weak (a 751 Hz first-order filter at 2 kHz sampling).
  * The ADC is 12-bit with chip-dependent non-linearity.
  * It cannot measure harmonics, flicker or transients, and it records no waveforms.
* **Resolution.** Durations are resolved to about one half-cycle. Start times depend on clock agreement between loggers, about 0.2–0.3 s per day of drift between settings.
* **Unplugged sensing transformer.** An unplugged sensing transformer looks like an interruption. It is detected only through `SUPPLY_MISMATCH` (when both adapters share a socket) and through consensus with other loggers.

## 3. Measurement design

* **Low-voltage points, not feeders.** Loggers sit at household sockets, on the low-voltage side of distribution transformers. "Feeder-level" interruptions are those common to the observing loggers on a feeder. Separating an 11 kV feeder interruption from a transformer-level one needs loggers behind different transformers, and the registry does not record transformers (analysis/METHODS.md §3).
* **Single-logger feeders.** On a feeder observed by one logger, local and feeder-level interruptions cannot be separated, and interruption time is an upper bound.
* **Single phase.** Each logger sees one phase. Events on the other phases are invisible.
* **Backed-up sockets.** A socket fed by a UPS, inverter or solar system hides interruptions completely. Only installation practice and consensus guard against it (docs/INSTALLATION.md §4).
* **Host behaviour.** A socket switched off, a logger unplugged or a tripped breaker produces local interruptions. They are excluded from feeder-level results only where other loggers disagree.

## 4. Analysis

* **Six feeders.**
  * They were selected for access and consent, not sampled.
  * Results describe those feeders over the periods observed. They do not describe Lahore, the distribution company or a class of feeders.
  * Between-feeder variation is estimated with five degrees of freedom: the 95 % interval for a standard deviation spans 0.62–2.45 times the estimate.
  * Feeder differences are confounded with site, season and installation period (analysis/METHODS.md §7.1).
* **Optimistic intervals.** Day-resampling bootstrap intervals treat days as independent. Load-management regimes persist across days, so the intervals are too narrow, and the p-values are screens, not confirmation (analysis/METHODS.md §5.5, §7).
* **Schedule baseline.**
  * The comparison is only as good as the schedule record. Days without a captured notice leave the comparison domain.
  * Revisions, deletions and supersession by publication date are sources of error (data/schedules/README.md).
  * Load management on days with no published schedule is not counted against any schedule.
* **Not SAIFI or SAIDI.**
  * The interruption metrics are site-level rates per observed day.
  * Customer counts are unknown, so they are not utility reliability indices.
  * IEEE 1366 major event days are not excluded (analysis/METHODS.md §4).
* **Exposure differences.** Rates are normalised by observed time, which corrects for downtime but not for season.
* **Sag statistics.** They depend on calibration, the threshold, the logger's own LV environment and clock agreement (for spatial extent). The sag–interruption association test ignores the clustering of sags in time and is indicative only.

## 5. Operational and ethical

* **Data arrive only at visits.** A card or logger fault can go unnoticed until the next visit, and unobserved time reduces exposure.
* **Hosts' homes.** Loggers in hosts' homes depend on hosts' continued consent and cooperation. Withdrawal removes a site, and possibly its data, part-way through.
* **Re-identification.** Anonymised feeder labels protect hosts only if the feeder mapping, the site register and any photographs stay offline. Combining installation dates with a feeder name could narrow down participating households (data/README.md, *Privacy*).
