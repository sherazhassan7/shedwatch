# Field log

Field work runs on a four-week maintenance cycle: data retrieval with checksums, identifier checks, clock checks, battery and storage checks, firmware version recording, and notes on any monitoring gaps (docs/INSTALLATION.md §7). Every visit is written up in the format below.

* **Where completed entries go.** They stay offline with the field engineer (docs/INSTALLATION.md §9).
* **What may be committed.** Only the registers in §3 and §4 may enter the repository, and only through the curated tables:
  * `data/loggers.csv`;
  * `data/events/downtime.csv`, with cause `maintenance`;
  * exclusions documented in the analysis.

## 1. Entry format

One entry per activity at one logger:

```
## YYYY-MM-DD: [Activity]

- Location category:
- Logger identifier:
- Work performed:
- Observation:
- Issue encountered:
- Resolution:
- Follow-up:
```

| Field | Content | Never write |
|---|---|---|
| date and activity | the local date of the visit. Activity is one of: Installation, Visit, Card retrieval, Clock setting, Calibration, Incident, Removal. | |
| Location category | a coarse category, e.g. "residential, indoor, ground floor" or "small shop, indoor" | addresses, house or plot numbers, landmarks, coordinates, host names |
| Logger identifier | `SW-Lnn`, with feeder `Fnn` | the utility's feeder name, transformer or consumer number (those go in the offline site register) |
| Work performed | what was done, with times in UTC (ISO 8601) from a network-synchronised device | |
| Observation | the `S` output, LED state, `CLOCK_SET` offset, battery state, condition of enclosure and adapters | anything about the household beyond what affects the data |
| Issue encountered | a problem found, if any | speculation about the host |
| Resolution | what was done about it | |
| Follow-up | what remains, and by when | |

## 2. What each activity records

**Installation** (docs/INSTALLATION.md §6):

* the installation time in UTC, which becomes `installation_date`;
* the consent form reference (offline);
* that the socket is fed by the utility supply and not backed up;
* that both adapters share a socket;
* whether the socket has a switch, and that the host was asked to keep it on;
* the pre-installation calibration record reference;
* the `S` output;
* any `CLOCK_SET` offset;
* that the LED is healthy.

**Visit or card retrieval** (docs/INSTALLATION.md §7):

* the `S` output on arrival;
* the labels of the card collected and the card inserted;
* the number of files archived and the reference to the SHA-256 manifest;
* the `CLOCK_SET` offset applied;
* the condition of the enclosure, adapters and cell;
* any report from the host that the logger was moved or unplugged, or the socket switched off (with the approximate time);
* any maintenance downtime, as UTC start and end.

**Incident** (docs/SAFETY.md, docs/TROUBLESHOOTING.md):

* what happened, and when it was noticed (UTC);
* the action taken (removed, repaired, none);
* the affected period (UTC), for exclusion from analysis;
* any review or design change that follows.

**Removal** (docs/INSTALLATION.md §8):

* the removal time in UTC, which becomes `removal_date`;
* the reason (planned end, host withdrawal, fault, other);
* the final `S` output;
* the reference to the last card's SHA-256 manifest;
* the post-removal calibration record and the drift against the pre-installation one;
* whether the host asked for deletion, and whether it was carried out.

## 3. Logger register

This register may be committed. It feeds `data/loggers.csv`.

| logger_id | feeder_id | installed (UTC) | removed (UTC) | firmware version | calibration records | status |
|---|---|---|---|---|---|---|
| `SW-L01` | `F01` | | | | | |
| `SW-L02` | `F01` | | | | | |
| `SW-L03` | `F01` | | | | | |
| `SW-L04` | `F02` | | | | | |
| `SW-L05` | `F02` | | | | | |
| `SW-L06` | `F03` | | | | | |
| `SW-L07` | `F03` | | | | | |
| `SW-L08` | `F04` | | | | | |
| `SW-L09` | `F04` | | | | | |
| `SW-L10` | `F05` | | | | | |
| `SW-L11` | `F05` | | | | | |
| `SW-L12` | `F06` | | | | | |
| `SW-L13` | `F06` | | | | | |
| `SW-L14` | `F06` | | | | | |

## 4. Clock history

This register may be committed.

| logger_id | visit (UTC) | days since last setting | offset applied (ms) | drift (ppm) |
|---|---|---|---|---|
| `<SW-Lnn>` | `<…Z>` | `<d>` | `<ms>` | `<offset / elapsed time × 10⁶>` |

The drift column checks each DS3231 against its ±2 ppm specification. It also feeds the clock-agreement analysis (analysis/METHODS.md §3; notebook 01, section 7).

## 5. Offline only

The site register holds:

* the host's name and contact;
* the address;
* the socket location;
* the utility's feeder name or code;
* the distribution transformer;
* the consent form reference, and the owner's consent if the host rents;
* notes on backup systems in the home.

It is kept with the consent forms in a locked or encrypted store. It never enters the repository, a commit message, an issue or a figure.
