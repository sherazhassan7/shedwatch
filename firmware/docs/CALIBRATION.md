# Calibrating a logger

Calibration relates what a logger's ADC sees to the true supply voltage, so that the 207 V sag threshold and the 23 V interruption threshold fall where they should. Each logger needs its own calibration, because the voltage-sensing chain differs from unit to unit (below).

Every Shedwatch logger is calibrated against a reference true-RMS meter at five points, 180, 200, 220, 230 and 250 V, and a linear coefficient is fitted. Calibration records are kept for each logger, so that differences between sensing stages and analog components are accounted for.

## What is calibrated

For each analysis window, the firmware computes the AC RMS at the ADC pin, $\sigma$ in mV, with the DC bias removed exactly. It then converts it to volts:

$$x = \sqrt{\max(0,\ \sigma^2 - n_f^2)}, \qquad V = g_1 x + g_2 x^2$$

The three coefficients are stored in `/CONFIG.TXT` on the logger's card:

| Coefficient | Key | Default | Meaning |
|---|---|---|---|
| $g_1$ | `gain_v_per_mv` | 0.5798 | volts at the supply per mV at the ADC (230 V ↔ 396.7 mV RMS at the nominal design ratio) |
| $g_2$ | `quadratic_v_per_mv2` | 0 | curvature term; kept at 0 for the linear calibration, and used only if a linear fit ever fails |
| $n_f$ | `noise_floor_mv` | 3.0 | ADC noise, removed in quadrature so that a dead supply reads close to 0 V |

The default gain comes from component values. The real gain of each unit differs from it because of:

* **The transformer.** The output ratio of a plug-in AC-AC transformer is specified loosely. It changes with load and temperature, and the logger loads it far below its rating.
* **The divider.** Its resistors have finite tolerances.
* **The ESP32 ADC.** Its gain differs between chips even after the factory (eFuse) characterisation.

A logger without valid calibration keys logs `CALIBRATION_DEFAULT` at every boot, and analysis treats its voltages as uncalibrated.

## Safety

The test voltages in this procedure are derived from mains and are hazardous. Before any of it is done, read docs/SAFETY.md. In particular:

* **Qualified setup.** The test supply and measurement setup are designed, built, checked and operated by a person qualified for work on mains-voltage equipment. This document deliberately gives no wiring instructions for them.
* **Test supply.** The supply is isolated from the mains (isolation transformer, or a programmable AC source with isolated output), current-limited, and fused.
* **Connection.** The logger connects to the test supply only through its own certified plug-in transformer, plugged into a socket outlet of the test supply. Nothing is connected to exposed conductors.
* **Reference meter.** The meter and its probes carry a measurement category and voltage rating suitable for the test supply.
* **Enclosure.** The logger is closed in its enclosure throughout.

## Equipment

| Item | Requirement |
|---|---|
| Test supply | Adjustable from 0 to 253 V RMS at 50 Hz (230 V + 10 %), stable within ±0.1 % over a few minutes, isolated, current-limited, with a socket outlet. A programmable AC source or a variable autotransformer behind an isolation transformer, in either case built and checked as above. |
| Reference meter | True-RMS voltmeter with a current calibration certificate. Its uncertainty at 50 Hz is at most 0.3 % of reading, a third of the acceptance limit below. Record the model, serial number and calibration due date. |
| Computer | Serial terminal at 115 200 baud; Python environment from analysis/requirements.txt |
| microSD card | Reserved for calibration, so calibration records never enter the field archive |
| Thermometer | For the ambient temperature, which affects the transformer ratio |

## Procedure

### 1. Prepare

1. Put this configuration on the calibration card as `/CONFIG.TXT`, using the logger's identifier:

   ```
   logger_id=SW-L07
   gain_v_per_mv=1.000000
   quadratic_v_per_mv2=0.000000000
   noise_floor_mv=0.00
   ```

   With unit gain and no noise-floor correction, every voltage the logger reports equals the uncorrected AC RMS at the ADC pin, $\sigma$, in mV. The values are logged to 0.1 mV.
2. Insert the card and power the logger. The status log must show neither `CONFIG_WARNING` nor `CALIBRATION_DEFAULT`.
3. Set the clock: send `T<unix seconds>` from a computer synchronised to network time. With the clock valid, the minute summaries carry usable timestamps.
4. Apply 230 V and wait 30 minutes, so that the transformer reaches its working temperature. Record the ambient temperature.

The detector applies its 207 V and 23 V thresholds to these unit-gain readings. The calibration card will therefore collect sag and interruption records. They have no meaning and must not be ingested.

### 2. Measure

Each calibration point is one value from the minute-summary stream, `vrms_mean` in `/SWLOG/M….CSV`. It averages 300 ten-cycle RMS values over one clock minute.

1. **Noise floor.** Set the test supply to 0 V and hold it for at least two full minutes. The `vrms_mean` of a minute lying wholly inside the hold is $n_f$ in mV.
2. **Points.** Set the supply, in turn, to 180, 200, 220, 230 and 250 V. The points bracket the 207 V sag threshold and the 230 V nominal.
3. **Holding each point.** Hold each point for at least two full minutes.
   * Read the reference meter at the start and at the end of a clock minute lying wholly inside the hold, and use their mean.
   * Discard and repeat a point where the two meter readings differ by more than 0.2 %.
4. **Recording.** Write down, for each point, the clock minute (UTC), both meter readings and the time of day.
5. **Reading the card.** Afterwards, remove the card and take `vrms_mean` for each recorded minute.

If the card cannot be read on site, the `S` command prints the latest one-cycle RMS (`urms`). The mean of at least 20 `S` readings per point can stand in for `vrms_mean`, at the cost of more scatter.

Rows whose `flags` show clipping (bit 0) or a data gap (bit 1) are not valid calibration points. Clipping at 250 V points to a front-end fault: the design keeps 253 V well inside the ADC's linear range (hardware/DESIGN.md §3.3).

### 3. Fit

```python
from shedwatch_analysis.calibration import fit_calibration

reference_v = [180.1, 199.9, 219.8, 229.8, 250.3]  # meter, V
adc_mv      = [309.1, 343.2, 377.5, 394.7, 429.7]  # vrms_mean at unit gain, mV
noise_mv    = 2.8                                                     # vrms_mean at 0 V, mV

fit = fit_calibration(reference_v, adc_mv, noise_floor_mv=noise_mv)
print(fit.config_lines())
print(f"max |error| = {fit.max_abs_error_v:.2f} V")
```

The numbers above are **illustrative**. They were generated from an assumed gain of 0.5823 V/mV, a noise floor of 2.8 mV and simulated reading noise, to show the format; use your own meter and logger readings. For these inputs the fit gives:

```
gain_v_per_mv=0.582416
quadratic_v_per_mv2=0.000000000
noise_floor_mv=2.80
max |error| = 0.08 V
```

**Acceptance.** Accept the calibration when the largest residual at any point is at most **2.3 V, which is 1 % of the 230 V nominal**.

* This is a project criterion, chosen so that each threshold is placed to within half the 2 % hysteresis band. It is not a class of IEC 61000-4-30; this logger claims no measurement class.
* If the linear fit fails the criterion, don't install the logger. A curved or scattered residual pattern points to the hardware: a saturating transformer, a wrong divider value, or a poor connection.

### 4. Install the coefficients

1. On the logger's **field** card, write `/CONFIG.TXT` with its identifier and the fitted lines:

   ```
   logger_id=SW-L07
   gain_v_per_mv=0.582416
   quadratic_v_per_mv2=0.000000000
   noise_floor_mv=2.80
   ```

2. Reboot the logger; the configuration is read only at boot.
3. Confirm that the status log shows neither `CONFIG_WARNING` nor `CALIBRATION_DEFAULT`.

### 5. Verify

With the field configuration loaded:

1. **Spot checks.** At 25, 207 and 230 V, compare `vrms_mean` with the reference meter. Each difference must be within 2.3 V.
2. **Sag threshold.** Lower the supply slowly from 230 V through 207 V, then raise it back above 212 V.
   * The logger must open a sag when the meter reads between 204.7 and 209.3 V, which is 207 V ± 2.3 V.
   * It must close the sag between 209.3 and 213.9 V, which is 211.6 V ± 2.3 V.
   * The event log gives the sag's start and minimum. Note the meter reading at the moment the `S` command reports `state=SAG`.
3. **Interruption threshold.** Repeat around 23 V, if the test supply can be set that low smoothly. The interruption must open at 23 V ± 2.3 V.

### 6. Record

Keep one calibration record per logger and per calibration. It contains:

* the logger identifier and firmware version;
* the date;
* the person who calibrated it;
* the reference meter: model, serial number and calibration due date;
* the ambient temperature;
* the noise floor, every point (meter readings, `vrms_mean`, minute) and the fitted coefficients;
* the residuals and the verification results.

The record belongs with the logger's installation records (docs/FIELD_LOG.md). It contains no personal data.

## When to calibrate

* **Before installation, and again after removal.** The difference between the two calibrations bounds the drift during deployment.
  * If the drift exceeds the acceptance limit, flag the logger's voltage-dependent results (sag depths, threshold crossings near 207 V) as affected, and say so in the analysis.
  * Interruption timing is barely affected, because supply-off readings are far below every threshold.
* **After any hardware change**, in particular a replaced plug-in transformer.

## Error sources calibration does not remove

* **Temperature.** The transformer's ratio and the ADC's gain drift with temperature. Ambient temperatures at Lahore sites in summer can be well above the temperature at which the logger was calibrated. Measure it on a built logger, for example by repeating the spot checks at a higher ambient temperature.
* **Waveform.** The transformer passes harmonics with some change in magnitude and phase. On a distorted supply, the RMS seen through it can differ slightly from the RMS at the socket.
* **Frequency.** The transformer ratio depends weakly on frequency. Between 49.5 and 50.5 Hz the effect is expected to be small, but it has not been measured.
* **The reference meter.** Its uncertainty adds directly to the calibration uncertainty.
* **Algorithmic error.** At most 1 % at 49.5 Hz from the unsynchronised window, and small at 50 Hz (firmware/README.md, *Error budget*).
