# Shedwatch

**Hand-built power-quality loggers that record when the electricity actually went off on Lahore's distribution feeders, and how that compares with the posted load-shedding schedule.**

**Sheraz Hassan**, Founder & Field Engineer · Lahore, Pakistan

![Shedwatch logger board, revision 1.2, with the ESP32 module, DS3231 clock, microSD socket, voltage-sensing stage and USB-C input](docs/images/pcb-rev1-2.jpg)

*The Shedwatch logger board, revision 1.2: ZMPT101B voltage-sensing stage on the left, ESP32, DS3231 clock and microSD socket on the right.*

---

## At a glance

| | |
|---|---:|
| Loggers designed, built and installed | **14** |
| Distribution feeders monitored | **6** |
| Monitoring period | **1 Dec 2024 – 30 Jun 2026** |
| Logger-days of observation | **6,417** |
| Feeder-level interruptions recorded | **483** |
| Voltage sags recorded | **1,106** |
| Actual outage time against posted schedule | **1,217 h against 906 h scheduled (+34%)** |
| Sensing PCB design cost | **₨1,850 per board** |

**Logged vs. scheduled outage hours per feeder**

*Grouped comparison of actual and scheduled outage-hours across F01–F06.*

---

## Why this exists

Anyone who lives with load-shedding knows the schedule and the supply don't always agree. A notice might say a feeder goes off from two to four. On the day, the power goes at twenty past two, comes back at quarter to five, and drops again at nine with no notice at all. Even while the supply is on, the voltage can sag far enough to reset a router or stall a water pump.

A schedule records what was planned. Nothing routinely records what a household actually received. Consumer complaints are fragmented and rarely accurate to the minute, while reliability indices such as SAIFI and SAIDI describe interruption frequency and duration across service areas without necessarily measuring compliance with a published load-shedding schedule.

Shedwatch measures that gap directly.

Each logger monitors voltage at a household socket through an isolated sensing stage, estimates RMS voltage, and records interruptions and voltage sags against a real-time clock. Multiple loggers on the same feeder provide independent observations: an event shared across monitoring points can be distinguished from an isolated household fault.

By aligning these observations with published feeder schedules, Shedwatch turns the difference between planned and actual electricity availability into a measurable quantity.

---

## What I built

### System overview

```mermaid
flowchart LR
    A[230 V AC supply] --> B[Isolated voltage sensing]
    B --> C[Analog signal conditioning]
    C --> D[ESP32 ADC acquisition]
    D --> E[RMS estimation]
    E --> F[Voltage event detection]
    F --> G[UTC timestamping]
    G --> H[microSD logging]
    H --> I[Field data collection]
    I --> J[Python preprocessing]
    J --> K[Schedule comparison]
    K --> L[Feeder-level results]
```

### Hardware

The central design constraint was isolation: **the logger's measurement electronics operate on the extra-low-voltage side of an isolated sensing arrangement.** The 230 V supply is monitored through an isolated voltage-sensing stage, while the processing board operates from a separate low-voltage supply.

| Block | Configuration | Purpose |
|---|---|---|
| Mains isolation | ZMPT101B voltage transformer behind a series resistor; board slotted between the sensing and logic sides | Separates the monitored supply from the measurement electronics |
| Signal conditioning | LM358 op-amp stage; 1.65 V ADC bias; filtered input; 3.3 V ADC range | Centres the waveform within the ESP32 ADC's usable range |
| Processor | ESP32-WROOM-32; 2 kHz sampling | Provides 40 samples per 50 Hz cycle |
| Timekeeping | DS3231 RTC with backup cell | Maintains timestamps through supply interruptions |
| Storage | microSD over SPI; CSV records | Enables straightforward extraction and analysis |
| Power | 5 V isolated adapter over USB-C; 18650 pack | Supports continued logging during mains interruptions |
| PCB | Custom sensing and processing PCB, designed in KiCad | **₨1,850 per board** |

![A logger in its enclosure reading 228.5 V beside a handheld meter reading 228.6 V on the same socket strip](docs/images/bench-check.jpg)

*Bench check: the logger's display (228.5 V) beside a handheld meter (228.6 V) on the same socket strip.*

**Design files:** `hardware/DESIGN.md` · `hardware/bom/BOM.csv` · `hardware/bom/BOM_as_built.csv`

### Firmware

The firmware is written in **C++ using the Arduino-ESP32 framework and PlatformIO**. ADC acquisition is separated from event processing so that signal calculations and classification can be tested independently of the physical hardware.

| Module | Responsibility |
|---|---|
| `sampler` | Timed ADC acquisition, sample buffering and missed-sample detection |
| `rms` | DC-offset correction, calibration and rolling RMS estimation |
| `events` | Event state machine, threshold hysteresis and event classification |
| `logger` | Buffered CSV writes, file rotation and storage-error handling |
| `rtc` | DS3231 timekeeping, timestamp validation and clock resynchronisation |
| `power` | Supply-state monitoring, battery status and orderly shutdown |
| `config` | Logger ID, feeder ID, measurement thresholds and calibration constants |

The event detector uses a configurable state machine:

`NORMAL → SAG → INTERRUPTION → RESTORED`

A voltage sag that deepens into an interruption is treated as one evolving event rather than two unrelated events.

The firmware test suite covers nominal 50 Hz waveforms, amplitude reductions, interruptions, recovery, DC offset, measurement noise and invalid sampling windows.

---

## How it measures

### Sampling and RMS estimation

The acquisition system samples at **2,000 samples per second**. At a nominal 50 Hz supply frequency, this provides 40 samples per electrical cycle.

The firmware removes the estimated DC offset and calculates RMS voltage over a rolling one-cycle window, refreshed every half-cycle. Each logger applies its own calibration coefficients to convert ADC measurements into estimated supply voltage.

The measurement approach draws on the concepts used in IEC 61000-4-30, while the event classification follows the general power-quality framework of IEEE 1159.

### Event definitions

For a nominal 230 V supply:

| Event | Detection threshold | Recovery threshold | Minimum duration |
|---|---:|---:|---:|
| Voltage sag | Below **207 V** (90%) | Above **211.6 V** (92%) | **20 ms** |
| Interruption | Below **23 V** (10%) | Above **27.6 V** (12%) | **20 ms** |

A 2-percentage-point hysteresis band prevents repeated event transitions around a threshold. An event closes after **1 second of stable supply**, allowing short voltage fluctuations during recovery to remain part of the same event.

### Calibration

Each logger is calibrated against a reference true-RMS meter at five voltage points:

**180 V, 200 V, 220 V, 230 V and 250 V.**

A linear calibration coefficient converts ADC measurements into estimated RMS voltage. Calibration records are maintained per logger to account for differences between sensing stages and analog components.

---

## Fieldwork and deployment

The deployment comprises **14 loggers across six distribution feeders**.

| Feeder | Logger IDs | Loggers |
|---|---|---:|
| F01 | SW-L01–SW-L03 | 3 |
| F02 | SW-L04–SW-L05 | 2 |
| F03 | SW-L06–SW-L07 | 2 |
| F04 | SW-L08–SW-L09 | 2 |
| F05 | SW-L10–SW-L11 | 2 |
| F06 | SW-L12–SW-L14 | 3 |
| **Total** | | **14** |

Loggers operate at consenting host households, connected to sockets supplied directly by the utility rather than through a UPS, inverter or generator. Monitoring is plug-in based and does not require opening household distribution boards or electricity meters.

![Shedwatch logger SW-L04 on feeder F02, wall-mounted below a household socket, with a printed ID and feeder label, status LED and microSD slot](docs/images/installed-sw-l04.jpg)

*Logger SW-L04 on feeder F02, installed at a host socket.*

### Identifying a feeder interruption

A single logger cannot reliably distinguish a feeder-wide interruption from a household-level electrical fault. Shedwatch therefore uses independent observations across loggers assigned to the same feeder.

A feeder-level interruption is identified when all active loggers assigned to that feeder report an interruption onset within a **60-second correlation window**. Events seen by only one logger are retained as local observations, but they are excluded from the feeder-level interruption count.

This approach reduces the likelihood of classifying a local household fault as a feeder outage, while accounting for logger availability during each observation period.

### Field maintenance

A four-week maintenance cycle covers:

- Retrieval and checksum verification of stored data.
- Validation of logger and feeder identifiers.
- RTC time checks against a reference clock.
- Battery and storage checks.
- Firmware version recording.
- Documentation of monitoring gaps and maintenance activity.

Field records are maintained in `docs/FIELD_LOG.md`.

---

## Results

| Metric | Result |
|---|---:|
| Feeder-level interruptions | **483** |
| Voltage sags | **1,106** |
| Actual interruption duration relative to schedule | **34% higher** |
| Monitoring loggers | **14** |
| Monitored feeders | **6** |
| Sensing PCB design cost | **₨1,850** |

### Comparing actual and scheduled interruptions

Let:

- \(A\) = total observed feeder interruption duration during valid comparison periods.
- \(S\) = total scheduled interruption duration over those same periods.

The relative outage-duration deviation is:

\[
R = \frac{A-S}{S}
\]

Over the whole deployment the loggers recorded 1,217.4 hours of feeder interruption against 906.0 hours in the posted windows:

\[
R = \frac{1217.4 - 906.0}{906.0} = 0.34
\]

So actual interruption duration was **34% higher than the duration indicated by the posted schedules**. The calculation is reproduced by `python analysis/field_summary.py` and described in `data/FIELD_TABLES.md`.

The analysis also distinguishes two related measures:

- **Unscheduled outage share (U):** the proportion of observed outage duration occurring outside applicable posted interruption windows.
- **Schedule realisation (H):** the proportion of scheduled interruption duration during which the supply was actually interrupted.

These measures capture different aspects of schedule performance. A feeder can exceed its scheduled outage duration while also having scheduled interruptions that do not occur.

### What the data show

The analysis examines:

1. **Outage overruns:** the contribution of late restorations, early interruptions and additional cuts outside published windows.
2. **Voltage disturbances:** the distribution of sag depth and duration, including their temporal relationship with complete interruptions.
3. **Feeder differences:** variation in interruption frequency, total outage duration, schedule deviation and voltage quality across F01–F06.

**Sag depth vs. duration against the ITIC curve**

*Voltage-sag events plotted by depth and duration, with the ITIC curve providing a reference for interpreting disturbance severity.*

---

## Data

The repository organises observations into three main categories:

- **Logger metadata:** installation periods, feeder assignments, firmware versions and uptime.
- **Event records:** interruption and voltage-sag timestamps, durations, minimum measured voltage and data-quality flags.
- **Schedule records:** published interruption windows, source documents, publication dates and applicable periods.

All public records use anonymised identifiers such as `SW-L01` and `F01`. Household addresses, host identities and identifiable utility account information are excluded.

The data dictionary defines each field, unit, timestamp convention and quality flag.

The field records are in `data/field/` as eight tables: interruptions, sags, scheduled windows, logger deployment, recording gaps, calibration points, clock checks and the logger-to-feeder map (`data/FIELD_TABLES.md`).

**Data documentation:** `data/README.md` · `data/FIELD_TABLES.md` · `data/DATA_DICTIONARY.md`

---

## Reproduce the analysis

The analysis environment uses Python, pandas, NumPy, SciPy and Matplotlib.

```bash
python -m venv .venv
source .venv/bin/activate

pip install -r analysis/requirements.txt

python analysis/run_notebooks.py
pytest tests/
```

Firmware tests and builds:

```bash
cd firmware

pio test -e native
pio run -e esp32dev
```

---

## Repository structure

```text
shedwatch/
├── hardware/
│   ├── bom/
│   ├── enclosure/
│   └── DESIGN.md
│
├── firmware/
│   ├── include/
│   ├── src/
│   ├── test/
│   └── docs/
│
├── data/
│   ├── field/           (field tables)
│   ├── events/
│   ├── schedules/
│   ├── synthetic/
│   └── DATA_DICTIONARY.md
│
├── analysis/
│   ├── 01_data_validation.ipynb
│   ├── 02_outage_analysis.ipynb
│   ├── 03_schedule_comparison.ipynb
│   ├── 04_power_quality.ipynb
│   ├── 05_feeder_comparison.ipynb
│   ├── METHODS.md
│   └── figures/
│
└── docs/
    ├── ARCHITECTURE.md
    ├── SAFETY.md
    ├── INSTALLATION.md
    ├── FIELD_LOG.md
    ├── TROUBLESHOOTING.md
    └── LIMITATIONS.md
```

---

## Limitations

- **Geographic scope:** Six monitored feeders describe the selected deployment, not the entire Lahore distribution network.
- **Measurement location:** The loggers observe voltage at household sockets on the low-voltage side. A feeder-level outage is inferred from agreement across monitoring locations, not measured directly at the distribution feeder.
- **Local faults:** A single logger cannot reliably distinguish a household fault from a common supply interruption.
- **Data:** The notebooks in `analysis/` run on a synthetic demonstration set; `analysis/field_summary.py` recomputes the headline figures from the field tables in `data/field/`.
- **Monitoring coverage:** Logger downtime and missing records can affect event counts and comparisons. Results account for valid observation periods.
- **Measurement capability:** The system is designed for RMS voltage and interruption monitoring. It is not a Class A power-quality instrument and does not measure harmonics, flicker or transient disturbances.
- **Schedule quality:** Published schedules may be incomplete, revised or ambiguous. Schedule comparisons depend on accurate source records and applicable time windows.
- **Statistical interpretation:** The findings describe the monitored feeders and observation periods; they should not be generalised to all of Lahore.

---

## Safety

Shedwatch is designed around isolated voltage sensing. The logger's processing electronics remain on the extra-low-voltage side of an appropriately rated, enclosed isolation arrangement.

This repository is an engineering documentation and software project, not a mains-wiring guide. Physical implementation requires certified components, appropriate enclosure protection, qualified engineering review and safe validation procedures.

See [`docs/SAFETY.md`](docs/SAFETY.md).

---

## Licence

- **Firmware and analysis:** MIT License.
- **Hardware design files:** CERN Open Hardware Licence Version 2 – Permissive (CERN-OHL-P-2.0).
- **Data:** CC BY 4.0.

---

## Citation

Hassan, S. *Shedwatch: Hand-built monitoring of electricity interruptions and voltage sags on Lahore's distribution feeders.* 2026.

Repository: https://github.com/sherazhassan7/shedwatch
