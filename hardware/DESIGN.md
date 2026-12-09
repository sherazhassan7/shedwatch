# Hardware design

## Status

This document explains how the Shedwatch logger is put together and why: the requirements, the circuit calculations, the power budget and the trade-offs. Fourteen loggers built to this design were installed on six feeders. The sensing PCB cost ₨1,850 (PKR 1,850) per board (bom/README.md).

* The built board (revision 1.2, photo in hardware/README.md) senses the supply with a ZMPT101B 2 mA / 2 mA voltage transformer behind series resistors from screw terminal J1, followed by an op-amp stage (U2), with a slot milled between the sensing and logic sides and power over USB-C. Sections 3 and 5 work through the reference design with an AC-AC adapter and divider.
* Anyone building another unit must complete the review in docs/SAFETY.md before installing it.

## 1. Requirements

The firmware and the analysis place these requirements on the hardware:

| ID | Requirement | Source |
|---|---|---|
| H1 | Sense the single-phase 230 V, 50 Hz supply at a household socket, with isolation from mains provided by a certified component | safety; docs/SAFETY.md |
| H2 | No conductor at mains voltage on the logger's own PCB or inside its enclosure | safety; keeps the custom hardware in the extra-low-voltage domain |
| H3 | Present 230 V as about 397 mV RMS around a 1.65 V bias at the ADC pin, staying within the 150–2450 mV linear range up to at least 276 V (+20 %) | firmware `kDefaultGainVPerMv`, `kAdcBias*`, `kAdcClip*` |
| H4 | Resolve the 23 V interruption threshold well above the noise floor (target ≤ 3 mV RMS at the ADC) | firmware `kDefaultNoiseFloorMv` |
| H5 | Keep logging through supply interruptions of several hours, and shut down cleanly before the battery is exhausted | firmware power module; ingest rule for inferred ends |
| H6 | Wake from deep sleep when the supply returns | firmware ext0 wake on GPIO39 |
| H7 | UTC timekeeping that survives power loss, within about 1 s per day | firmware clock module; analysis edge tolerance (analysis/METHODS.md §3) |
| H8 | Removable storage for at least the interval between visits | firmware logger module |
| H9 | Indoor installation in a host's home: small, closed, no exposed conductors, flame-retardant, plugged in without any wiring work | docs/INSTALLATION.md |

## 2. Architecture

```
  wall socket (230 V, utility side)
     │                         │
     ▼                         ▼
 ┌──────────────────────┐  ┌──────────────────────┐
 │ T1 plug-in AC-AC      │  │ PS1 plug-in 5 V DC    │   both certified, both plug
 │ transformer, 9 V AC   │  │ adapter, ≥ 1 A        │   directly into the socket
 │ (safety isolating)    │  └──────────┬───────────┘
 └──────────┬───────────┘             │ 5 V (extra-low voltage)
            │ ≈ 11 V AC               │
════════════╪═════════════════════════╪══════════ boundary: no mains beyond this line
            ▼                         ▼
 ┌────────────────────┐   ┌──────────────────────────────────────┐
 │ divider + bias +    │   │ input fuse ─ charger ─ power path ─   │
 │ RC filter + clamps  │   │ Li-ion cell ─ 3.3 V LDO               │
 └─────────┬──────────┘   │ 5 V sense → GPIO39, VBAT/2 → GPIO35    │
           │ 1.65 V ± 0.56 V└───────────────────┬──────────────────┘
           ▼                                    │ 3.3 V
 ┌───────────────────────────────────────────────▼──────────────────┐
 │ ESP32 (GPIO34 ADC1_CH6) ── SPI ── microSD     I²C ── DS3231 + CR2032 │
 │ status LED GPIO2, serial console (USB-UART)                          │
 └──────────────────────────────────────────────────────────────────────┘
```

The design rests on a single choice: **all mains-voltage parts are inside two certified plug-in adapters.**

* The sensing transformer T1 and the power adapter PS1 each plug directly into the socket.
* Each delivers an extra-low voltage over its own cable.
* The logger's PCB and enclosure therefore carry nothing above about 16 V peak.

The isolation the system depends on is T1's and PS1's, and it is only as good as their certification (docs/SAFETY.md).

### How the stages constrain each other

| Stage | Depends on | Limits |
|---|---|---|
| AC voltage sensing (T1) | the transformer's ratio, linearity and temperature behaviour | the scale of every voltage, which is why each logger is calibrated |
| Isolation | T1's and PS1's construction and certification | safety. T1's interwinding capacitance also couples a small mains-frequency current into the measurement (§3.2). |
| Signal conditioning (divider, bias, RC filter) | T1's output range | ADC headroom (§3.3), anti-aliasing (§3.4) and behaviour under overvoltage |
| Analog-to-digital conversion | the bias and range set by the conditioning; the sampling timer | resolution (about 0.46 V at the socket per count) and the noise floor |
| RMS calculation | complete frames at the right rate | the accuracy of every threshold comparison (§3.6) |
| Event detection | RMS accuracy compared with the 2 % hysteresis band | false or missed events near the 207 V and 23 V thresholds |
| Timestamping | DS3231 accuracy and the clock setting at visits | agreement of start times between loggers, which consensus needs (analysis/METHODS.md §3) |
| Storage | card health and RAM buffer size | completeness: lost records become downtime (analysis/METHODS.md §1.3) |

## 3. Voltage sensing

### 3.1 Choice of isolation

| Option | Mains on the logger PCB? | Assessment |
|---|---|---|
| Resistive divider directly from mains (no isolation) | yes, and the whole circuit is live | **Rejected.** Everything connected, including the USB port and the SD card, would be at mains potential. |
| PCB-mounted voltage transformer or sensor module | yes, at the primary | Rejected. It needs a mains-rated PCB layout (creepage and clearance), input fusing and a mains-rated enclosure, all designed and tested by a qualified engineer. |
| Isolation amplifier or optically isolated front end | yes, at the primary side | Rejected; same objection, and more parts. |
| **Certified plug-in AC-AC transformer (T1)** | **no** | **Chosen.** Isolation comes from a mass-produced safety isolating transformer certified to its product standard (e.g. IEC 61558-2-6). The logger sees only extra-low voltage. The cost is a loosely specified ratio, which calibration absorbs (firmware/docs/CALIBRATION.md), plus some magnetic non-linearity and temperature dependence. |

T1 must be a transformer adapter with an **AC** output. A switch-mode adapter cannot be used for sensing, because its output is DC.

### 3.2 Front-end circuit

```
 T1 secondary            R1 261 kΩ           node X                     GPIO34
 terminal a ───────────/\/\/\────────────┬────────────┬──────┬────── (ADC1_CH6)
                                         │            │      │
                                       R2 10 kΩ     C1 22 nF  D1 BAT54S
                                         │          C0G      (clamps to 3V3 and GND)
 T1 secondary                            │            │
 terminal b ─────────────────────────────┴── node B   GND
                                             │
                            3V3 ── R3 100 kΩ ┤
                                             ├── C2 10 µF ── GND
                             GND ─ R4 100 kΩ ┘
```

* **Floating secondary.** T1's secondary floats. Terminal b is tied to the bias node B, so the 50 Hz current circulates only in the loop T1–R1–R2 and never through the bias network.
* **Voltage at the ADC.** The ADC sees $V_X = V_B + k\,v_{T1}$ with $k = R_2/(R_1+R_2) = 0.03690$. The DC level at X equals the bias exactly.
* **Bias.** $V_B = 3.3\ \text{V} \cdot 100/(100+100) = 1.65\ \text{V}$, the middle of the 3.3 V rail. Across the ±2 % tolerance of the 3.3 V regulator it stays between 1.617 and 1.683 V, well inside the firmware's 1400–1900 mV validity window. C2 makes node B stiff at 50 Hz (corner 0.3 Hz with the 50 kΩ Thevenin resistance). Bias drift does not affect the measurement, because the firmware removes the DC level exactly in each window.
* **Interwinding capacitance.** T1's primary-to-secondary capacitance couples a small mains-frequency current into node B. C2 shunts it. The steady part of the resulting error is absorbed by calibration; measure its size on a built board.

### 3.3 Scaling

A nominal 9 V adapter that is almost unloaded delivers about 10.75 V RMS at 230 V input (a ratio of 21.4:1), because small transformers are specified at full load and regulate poorly. With $k = 0.03690$, that gives 396.7 mV RMS at the ADC for 230 V at the socket, which is the firmware's default gain of 0.5798 V/mV. With the bias at 1.65 V, the positive half of the waveform has 800 mV of headroom below the 2450 mV clip limit, so the scale is set to keep 230 V well inside it. The actual ratio of each unit is found by calibration.

| Supply | ADC AC (RMS) | ADC swing (peak) | Range used |
|---|---|---|---|
| 23 V (interruption threshold) | 39.7 mV | 1594–1706 mV | 13 times the 3 mV noise floor |
| 207 V (sag threshold) | 357 mV | 1145–2155 mV | |
| 230 V (nominal) | 397 mV | 1089–2211 mV | |
| 253 V (+10 %) | 436 mV | 1033–2267 mV | |
| 276 V (+20 %) | 476 mV | 977–2323 mV | still linear (H3) |
| about 328 V | 566 mV | 850–2450 mV | linear limit, at the nominal ratio. Beyond this, samples are flagged as clipped; T1 is likely to saturate first. |
| 400 V (e.g. broken neutral on a three-phase LV network) | 690 mV | 674–2626 mV | clipped and flagged; D1 and R1 limit the pin current to microamperes. T1 and PS1 must survive or fail safely (docs/SAFETY.md). |

### 3.4 Filtering, resolution and noise

* **Anti-alias filter.** R1‖R2 = 9.63 kΩ and C1 = 22 nF form a first-order low-pass at 751 Hz.
  * At 50 Hz it attenuates by 0.22 %, which calibration absorbs.
  * The 5th, 7th and 13th harmonics pass at 0.95, 0.91 and 0.76.
  * At the Nyquist frequency (1 kHz) the gain is still 0.60, so this is weak anti-aliasing. Content above 1 kHz aliases into the band and is included in the RMS.
  * For RMS voltage on a supply whose total harmonic distortion is a few percent, the effect is a small fraction of a percent. For harmonic analysis, the design is unsuitable (firmware/README.md, *Limitations*).
* **C1 dielectric.** C1 is C0G/NP0, so the filter does not drift with temperature. It also holds the charge that the ADC's sampling capacitor draws.
* **Resolution.** The ADC (12 bit at 12 dB attenuation) resolves about 0.8 mV per count, or about 0.46 V at the socket. Forty samples per RMS window average quantisation well below that (firmware tests: within 0.5 V at 230 V).
* **Noise floor.** The 3 mV RMS default is an *estimate* for the ESP32 ADC with this source impedance. Each unit's value comes from calibration.

### 3.5 What the front end cannot detect

The firmware recognises a broken bias path, such as an open R3 or R4: the window mean leaves the 1400–1900 mV window and the window is invalid, not an interruption. It does **not** recognise T1 being unplugged, or its cable being disconnected. With the bias intact, zero AC looks exactly like an interruption.

Two measures cover this:

* the 5 V sense on GPIO39, through the `SUPPLY_MISMATCH` flag. It works only when T1 and PS1 share a socket (docs/INSTALLATION.md);
* consensus across loggers on the same feeder (analysis/METHODS.md §3).

### 3.6 From samples to RMS, events and records

* **Sampled RMS.** With N samples per period of a periodic signal, the mean of the squared samples equals the continuous mean square for every harmonic below N/2. With N = 40 at 50 Hz, the RMS includes harmonics up to the 19th exactly, apart from the attenuation of the front-end filter (§3.4).
* **Off-nominal frequency.**
  * When the supply is not at exactly 50 Hz, the 40-sample window no longer spans a whole number of cycles. The error then oscillates with the phase at which the window starts. The firmware tests bound it below 1 % at 49.5 Hz.
  * Class A instruments lock their window to zero crossings to remove this error. The firmware does not: the trade-off is simplicity and robustness when zero crossings are noisy.
* **DC removal.** The variance is computed exactly from integer sums. It removes the bias whatever its value, so bias drift with temperature or supply voltage does not enter the RMS.
* **Noise.** Uncorrelated ADC noise adds in quadrature to the signal. Subtracting the calibrated noise floor in quadrature makes a dead supply read close to 0 V instead of the noise level, about 1.7 V at the default gain. This matters only near the 23 V interruption threshold.
* **Window and update rate.**
  * The one-cycle window is refreshed every half cycle, the $U_{rms(1/2)}$ of IEC 61000-4-30, so event start and end are resolved to about 10 ms.
  * Detections shorter than one cycle (20 ms) are suppressed.
  * Thresholds, hysteresis and the state machine are described in firmware/README.md, *Measurement chain* (event detection).
* **Timestamps.** Event times come from the frames' monotonic timestamps and are converted to UTC with the clock offset in force (firmware/README.md, *Timekeeping*).
* **Records.** A record is written to the card when its event closes. The storage path is in §4 and firmware/README.md, *Storage*.

## 4. Microcontroller, timekeeping and storage

| Function | Part | Notes |
|---|---|---|
| Microcontroller | ESP32-WROOM-32 module (ESP32-WROOM-32E or a DevKit-class board for prototypes) | ADC1 is used, because ADC2 is unavailable while the radio is active. The radio is never enabled by the firmware. The CPU runs at 80 MHz to save power. GPIO34, 35 and 39 are input-only, with no internal pull resistors, so the dividers in §3 and §5 set their levels. |
| Real-time clock | DS3231 (temperature-compensated crystal oscillator) with a CR2032 backup cell | Specified at ±2 ppm from 0 °C to +40 °C and ±3.5 ppm over its full temperature range: about 0.2–0.3 s per day. I²C at 3.3 V with 4.7 kΩ pull-ups. Common DS3231 breakout boards include a charging path for a rechargeable LIR2032. With a non-rechargeable CR2032 fitted, that path must be removed, because charging a primary lithium cell is a hazard. |
| Storage | microSD socket in SPI mode at 4 MHz; card of 8–32 GB formatted FAT32 | 10 kΩ pull-ups on CS and MISO, and 47–100 µF of bulk capacitance near the socket for write-current peaks. An industrial or high-endurance card is preferred. Card behaviour on power loss varies by model and must be tested (*Bench validation*). |
| Serial console | USB-UART bridge (built into DevKit boards; CP2102N or CH340-class on a custom board) | 115 200 baud; used for setting the clock and for the `S` and `F` commands |
| Status LED | GPIO2 through 1 kΩ | GPIO2 is a strapping pin. An LED to ground through a resistor does not disturb booting; this is how DevKit boards wire it. |

**Note on DevKit boards.** Many DevKit-class boards regulate their 5 V input with an AMS1117-type regulator, which drops about 1.1 V. Such a board cannot run from a single Li-ion cell through its 5 V pin. Feed the regulated 3.3 V of §5 into the board's 3V3 pin instead, and do not connect the board's USB port while the battery supply is connected, unless the board isolates the two.

## 5. Power

### 5.1 Circuit

```
 PS1 5 V ─ F1 PTC ─┬─ D2 Schottky ──────────────────┬── VSYS ── U3 LDO 3.3 V ── 3V3
 (≥ 1 A)           │                                │            (≥ 500 mA, low dropout)
                   ├─ R7 56 kΩ ─┬─ GPIO39 (5 V present; ext0 wake)
                   │          R8 100 kΩ
                   │            GND
                   └─ U1 Li-ion charger (≈ 0.6 A, NTC input used)
                          │
                       BAT+ ── F2 ── cell (18650, with protection circuit) ── GND
                          │
                          ├─ Q1 P-MOSFET (load-sharing switch, gate from 5 V via R9) ── VSYS
                          └─ R5 100 kΩ ─┬─ GPIO35 (VBAT/2)
                                      R6 100 kΩ ── GND
```

* **Load sharing.** While PS1 is present, the load runs from 5 V through D2. Q1's gate is held high, so the cell only charges.
  * When PS1 disappears, R9 pulls Q1's gate low and the cell feeds VSYS without interruption.
  * Q1's body diode is reverse-biased while VSYS ≈ 4.6 V > VBAT.
  * Without this arrangement, a simple charger module would charge the cell and the load together and might never terminate the charge.
* **External-supply sense.**
  * The 56 kΩ / 100 kΩ divider gives 3.04–3.37 V on GPIO39 for 4.75–5.25 V. That is above the ESP32's 2.48 V logic-high threshold, and below its absolute maximum.
  * The firmware debounces this signal (200 ms) and uses it as the deep-sleep wake source.
* **Battery sense.** A 100 kΩ / 100 kΩ divider brings 3.3–4.2 V down to 1.65–2.10 V, inside the ADC's linear range. It draws a constant 21 µA from the cell.
* **Charger temperature.** Wire the charger's NTC (temperature) input to a thermistor near the cell, so that charging stops outside the cell's permitted temperature range. Many ready-made charger modules disable this input; in a Lahore summer the enclosure can exceed the usual 45 °C charging limit.
* **Thresholds.** The firmware's thresholds (low 3.50 V, clearing at 3.60 V; critical below 3.30 V for 5 s) assume a Li-ion cell (3.0–4.2 V).

**Trade-off: Li-ion or LiFePO₄.** A LiFePO₄ cell is more tolerant of heat and less prone to thermal runaway. Its 3.2 V nominal voltage, however, needs a buck-boost regulator for 3.3 V, and different firmware thresholds. Li-ion keeps the circuit simple, but it depends on the charger's temperature cut-off and on the protection circuit. This choice is flagged for qualified review.

### 5.2 Power budget (*estimate*)

The values below come from datasheets and calculation. Replace them with measurements from the built boards.

| Consumer | Current | Basis |
|---|---|---|
| ESP32, CPU at 80 MHz, radio off, sampling continuously | 20–31 mA | ESP32 datasheet, modem-sleep mode at 80 MHz |
| microSD, mostly idle with periodic writes | 0.5–5 mA average; write peaks up to about 100 mA | strongly card-dependent; must be measured |
| DS3231 | ≤ 0.2 mA | datasheet active supply current |
| 3.3 V regulator, quiescent | about 0.06 mA | typical low-dropout CMOS regulator |
| Bias and battery dividers | 0.04 mA | 3.3 V / 200 kΩ + 4.2 V / 200 kΩ |
| LED (20 ms every 5 s at 2 mA) | 0.01 mA | calculated |
| **Total, from the cell during an interruption** | **about 21–36 mA** | |

### 5.3 Battery runtime (*estimate*)

The figures below assume that 90 % of the rated capacity is usable above the firmware's 3.30 V cut-off at this low discharge rate.

| Cell | Usable | Runtime at 21–36 mA |
|---|---|---|
| 2,500 mAh, genuine branded cell | 2,250 mAh | about 62–107 h |
| 1,000 mAh, measured capacity of a poor or unbranded cell | 900 mAh | about 25–43 h |

* **Daily use.** Six hours of interruption per day uses about 130–220 mAh. The charger, at about 0.6 A, restores that in well under an hour once the supply returns.
* **Cell capacity.** Unbranded 18650 cells often fall far short of their label. The capacity of every cell must be measured before use.
* **When the cell runs out.** The firmware closes the open event, records a clean shutdown and sleeps. When the supply returns, ingest infers the interruption's end from the next boot (analysis/METHODS.md §1.3).

## 6. Pin map

This is the same map as firmware/include/config.h and firmware/README.md.

| Signal | ESP32 pin | Circuit |
|---|---|---|
| Scaled supply voltage | GPIO34 (ADC1_CH6) | node X, §3.2 |
| Battery voltage ÷ 2 | GPIO35 (ADC1_CH7) | R5/R6, §5.1 |
| 5 V present | GPIO39 | R7/R8, §5.1 |
| microSD | CS GPIO5, SCK GPIO18, MISO GPIO19, MOSI GPIO23 | §4 |
| DS3231 | SDA GPIO21, SCL GPIO22 | §4 |
| Status LED | GPIO2 | §4 |

## 7. Protection

* **Input fusing.**
  * F1 is a resettable PTC on the 5 V input; F2 protects the cell's positive lead.
  * The cell has its own protection circuit against over-charge, over-discharge and short circuit. Either a protected cell or a protection IC with MOSFETs on the board provides it.
  * Mains-side overcurrent protection is the responsibility of the building's installation and of the certified adapters.
* **ADC input.** R1 (261 kΩ) limits the current into D1 and the ESP32's pin to microamperes, even under a severe overvoltage or a surge passed through T1.
* **ESD and surge on the 5 V input.** Fit a TVS diode rated for a 5 V line.
* **Reset.** An RC network on EN (10 kΩ, 1 µF) holds the ESP32 in reset during power-up. The ESP32's brown-out detector stays enabled.

## 8. PCB guidance

* **Stack-up.** Two-layer FR-4 with a continuous ground plane on the bottom layer.
* **Analog layout.** Keep the analog section (R1, R2, C1, D1, node B) compact, close to GPIO34 and away from the SD card lines and the regulator. C1 goes at the pin.
* **Input connector.** T1's input connector is the boundary of the extra-low-voltage domain. The voltages on the board are low, but the connector must be keyed or labelled so that nothing other than T1 is connected to it.
* **Thermal.** Keep the cell away from the regulator and the charger, which are the main heat sources, and put the charger's thermistor against the cell.
* **No mains on the board.** No footprint on the board may be capable of carrying mains voltage. If a future design brings mains onto the PCB, it is a different design and needs its own safety engineering (docs/SAFETY.md).

## 9. Enclosure

* Flame-retardant plastic (UL 94 V-0 or equivalent), closed, with no exposed conductors.
* Strain relief for the two adapter cables.
* A battery compartment that a host cannot open without a tool.
* Ventilation that does not let objects reach the PCB. Size it for the PCB and an 18650 holder, roughly 120 × 80 × 50 mm (*estimate*).
* A label with the logger identifier, a project contact, "contains a lithium battery" and "do not open". The label carries no host information.

Enclosure drawings belong in enclosure/ (enclosure/README.md).

## 10. Trade-offs

| Decision | Chosen | Alternative | Why |
|---|---|---|---|
| Isolation | certified plug-in AC transformer | mains on the PCB with a PCB transformer or isolation amplifier | keeps all custom hardware at extra-low voltage (§3.1) |
| Measurement point | household socket (LV) | feeder (11 kV) metering | access and consent. The consequence is that feeder-level attribution needs consensus across loggers (analysis/METHODS.md §3). |
| Sampling | 2 kHz, ADC driven by a timer | dedicated metering IC or an external ADC | fewer parts and adequate for RMS events. The price: no Class A conformance, weak anti-aliasing, no harmonic analysis. |
| Timekeeping | DS3231 with hourly alignment, clock set by hand | GNSS or NTP over Wi-Fi | no radio, no antenna, no network dependence in hosts' homes. The price: manual clock setting and about 0.2–0.3 s per day of drift. |
| Storage | microSD, collected at visits | cellular or Wi-Fi upload | no data plans, no network credentials from hosts. The price: data arrive only at visits, and a card fault can go unnoticed until the next one. |
| Backup power | single Li-ion cell, about 0.6 A charge | LiFePO₄, supercapacitor | runtime of days at low cost. The price: thermal and counterfeit-cell risks (§5.1). |

## 11. Bench validation

Run these checks on every new board revision and keep the results with the board files.

* **Checks 1–5** use only extra-low voltage: bench supplies, a function generator, and a second certified AC-AC adapter as a low-voltage AC source.
* **Checks 6–8** involve mains-derived test voltages or installation in a building. They may be done only by, or under the supervision of, a qualified person, following docs/SAFETY.md.

| # | Check | Pass criterion |
|---|---|---|
| 1 | Power-up from a bench supply; current draw while sampling, during SD writes and in deep sleep | within the §5.2 estimates, or the estimates updated |
| 2 | Removing and restoring the 5 V supply under load; discharge to cut-off; charging and charge termination; NTC cut-off | no reset at the switchover; clean shutdown at 3.30 V; wake when 5 V returns; charging stops outside the temperature window |
| 3 | Front end driven with a known low-voltage sine at T1's connector | bias 1.62–1.68 V; ADC reading linear over the §3.3 range; clipping flagged above it; open bias resistor reported as a fault, not an interruption |
| 4 | Sampling integrity over a 24 h run | zero `missed_ticks` and `frames_dropped` in the heartbeat records |
| 5 | Removing and reinserting the SD card; removing power during writes; 4 MiB rotation | `STORAGE_RECOVERED` with a correct drop count; partial lines terminated; no corrupted files |
| 6 | Calibration (firmware/docs/CALIBRATION.md) | residuals within 2.3 V; thresholds verified |
| 7 | Seven days at 40–50 °C ambient, sealed in the enclosure | no reset; calibration drift within 2.3 V; enclosure and cell temperatures recorded and within the cell's limits |
| 8 | Side-by-side recording with a reference power-quality instrument on the same supply | interruption start and end within 1 s; sag residual voltage within 2.3 V of the reference |

## 12. Open questions for qualified review

1. Which plug-in transformer and 5 V adapter models, with which certifications, are available locally? How can genuine certification be verified for each batch?
2. Do the chosen adapters withstand, or fail safely under, the overvoltages that occur on local LV networks, such as a broken neutral?
3. Li-ion or LiFePO₄ for indoor installations where summer temperatures exceed 45 °C (§5.1)?
4. What enclosure material, ventilation and mounting suit hosts' homes (docs/SAFETY.md, docs/INSTALLATION.md)?
5. Does an approval, notification or utility consent apply to installing monitoring devices on customer premises?

## 13. Cost accounting

**Sensing PCB.** The sensing PCB cost **₨1,850 (PKR 1,850) per board** (bom/README.md).

**Full cost per logger.** The board is one line in the cost of a working logger. A costing that can be compared with other designs states its scope and dates, and keeps these items separate:

| Item | Basis |
|---|---|
| parts per logger | `BOM.csv` with dated quotes |
| PCB fabrication | per board, at a stated batch size |
| assembly | labour or service quote |
| plug-in transformer, 5 V adapter, cell, card | per logger. These items, and the evidence of certification and measured capacity behind them, can cost as much as the board. |
| enclosure and label | per logger |
| calibration | time per logger and the reference instrument used |
| one-off costs | test equipment, safety review, spare cards and loggers, kept apart from the per-logger cost |
| field costs | visits, transport, card handling |

## 14. Measurement limitations

* **Accuracy.**
  * Tests establish the algorithmic error (firmware/README.md, *Error budget*).
  * The hardware error (transformer ratio, divider, ADC gain) is removed only by per-logger calibration.
  * Temperature drift and the effect of waveform distortion through T1 should be measured on the built boards.
* **Bandwidth.** Anti-aliasing is weak (§3.4). The logger is unsuitable for harmonics, flicker, transients or waveform capture.
* **Overvoltage.** Swells are not classified as events. High voltages appear only as the maximum RMS in minute summaries and as clipping flags beyond about 328 V (§3.3).
* **Location.** Each logger measures one phase at one household socket, on the LV side of a distribution transformer. Feeder-level attribution needs consensus between loggers (analysis/METHODS.md §3).
* **Blind spots.** An unplugged T1 reads as an interruption (§3.5), and a socket fed by backup equipment hides interruptions altogether (docs/INSTALLATION.md §4).
* **Timing.** Events are resolved to about 10 ms. Start times carry the DS3231's drift since the last clock setting: about 0.2–0.3 s per day per logger.
