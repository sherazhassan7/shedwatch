# Installation and field procedure

This is the procedure for installing, visiting and removing loggers in hosts' homes or premises.

Loggers are visited on a four-week cycle (§7). Installation records that identify a host stay offline (§9), and nothing may be installed before the checklist in docs/SAFETY.md §9 is complete.

Installation is **plug-in only**. Nobody working for the project opens a socket, distribution board or meter, alters the host's wiring, or touches the utility's equipment.

## 1. Permissions

| Whose | What | Record |
|---|---|---|
| Host (the occupant) | written informed consent (§2) | consent form, kept offline |
| Owner, if the host rents | consent to placing a device on the premises | note in the consent form |
| Project | completed safety review (docs/SAFETY.md §6) | review on file |
| Institution, if any | ethics or research approval, if the project runs under a university or other organisation | approval reference |
| Utility or regulator | open question: whether any notification or consent applies to monitoring at customer premises (hardware/DESIGN.md §12, item 5) | to be resolved before deployment |

The logger measures the voltage at a socket on the host's side of the meter. It does not connect to, read or interfere with the utility's meter or network.

## 2. Informed consent

Give the host a consent form in a language they read comfortably, explain it in person, and leave them a copy. It states:

* **What is recorded.** The supply voltage at one socket, and the times of interruptions and voltage dips. The logger does **not** record the household's electricity use, appliance activity, sound, images or location. It has no radio link and sends nothing anywhere.
* **What is published.**
  * Only anonymised results: loggers are `SW-L01` … `SW-L14` and feeders `F01` … `F06`.
  * No names, addresses, telephone numbers, consumer or meter numbers, coordinates or photographs of the premises.
  * The link between a logger and the premises is kept offline by the field engineer and never published (data/README.md, *Privacy*).
* **Electricity used.** The logger and its two adapters draw about 1–2 W, roughly 1 kWh per month. This is an *estimate* that has not been measured (hardware/DESIGN.md §5.2). State the project's policy on reimbursing it.
* **Risks and what to do.**
  * The logger contains a lithium-ion battery.
  * If it becomes hot, smells, swells or is damaged, unplug both adapters at once and call the project contact. Do not open it.
  * Do not move it or unplug it otherwise, and keep the socket switch on.
* **Visits.** Their expected frequency, and that they are arranged in advance.
* **Withdrawal.** The host may withdraw at any time without giving a reason. The logger is then removed. Ask whether records collected so far may be kept; if the host asks for deletion, delete them and note the deletion, without the reason, in the field log.
* **Contact.** A project contact for questions and complaints.

## 3. Identifiers

| Identifier | Assigned | Where it appears | Never |
|---|---|---|---|
| `logger_id` (`SW-L01` … `SW-L14`) | when the logger is built | `/CONFIG.TXT`, the enclosure label, all records | reused for another physical logger |
| `feeder_id` (`F01` … `F06`) | when the first logger goes on a feeder | `loggers.csv` and all curated tables | derived from the utility's feeder name or code |
| feeder name or code, distribution transformer | at installation, from the host's electricity bill or the field engineer's knowledge | offline site register only | committed to the repository |
| boot and event numbers | automatically, by the firmware | records | edited by hand |

Read the feeder name from the bill, but do not photograph or copy the bill: it carries the host's name and consumer number.

Where possible, place the loggers on one feeder behind **different distribution transformers**, and record the transformer offline. Consensus across transformers is what separates an 11 kV feeder interruption from a transformer-level one (analysis/METHODS.md §3).

## 4. Site selection

* **A socket on the utility supply.** Choose a socket fed directly by the utility supply. It must **not** be fed by a UPS, an inverter, a generator, a solar backup system or a changeover switch.
  * Many homes have such systems, and they supply some sockets during load-shedding. A logger on such a socket records no interruptions at all.
  * Ask the host which sockets stay on during load-shedding, and avoid them.
  * The first scheduled load-shedding window after installation confirms the choice (§6).
* **Both adapters on the same socket.** Plug the sensing transformer and the 5 V adapter into the same double socket, or into two sockets on the same circuit. The firmware's `SUPPLY_MISMATCH` flag then reveals an unplugged sensing transformer, or a socket that does not behave like the other one (hardware/DESIGN.md §3.5).
* **A socket that stays on.** Avoid a socket that the host switches off or uses for appliances that get unplugged. Ask the host to keep its switch on, and record that the socket has a switch.
* **A safe place.** The place must be dry and away from cooking heat and direct sun, out of easy reach of children and out of walkways (docs/SAFETY.md §5). The adapters plug directly into the wall: no extension leads, multi-way adapters or damaged sockets.
* **A sound installation.** If the socket or wiring looks damaged or unsafe, do not install there. Tell the host, and do not touch it.

## 5. Preparation before the visit

- [ ] Logger calibrated, with the calibration record on file (firmware/docs/CALIBRATION.md)
- [ ] Field card formatted (FAT32) and labelled with the logger ID; `/CONFIG.TXT` holding the logger's ID and calibration
- [ ] Clock set from a network-synchronised computer (`T<unix seconds>`) and checked with `S`
- [ ] Battery charged; cell capacity on record
- [ ] Enclosure closed and labelled; both adapters inspected
- [ ] Spare card prepared exactly like the field card, with this logger's own `/CONFIG.TXT`
- [ ] Laptop with serial terminal, field log (docs/FIELD_LOG.md), consent forms

## 6. Installation

1. Obtain and sign the consent (§2) before anything is placed.
2. Inspect the socket. If in doubt, stop (§4).
3. Place the logger, connect the adapter leads to it, then plug both adapters into the socket.
4. Wait one minute. The LED should give a short flash every 5 s. A 2 Hz blink means that sampling, the card or the clock is not working (docs/TROUBLESHOOTING.md).
5. Connect the laptop and send `S`. Check:
   * the logger ID;
   * `clock=VALID`;
   * `sd=1`;
   * `supply=EXTERNAL`;
   * `state=NORMAL`;
   * a plausible `urms`.
6. If the clock is not valid, or the laptop shows a difference of more than 1 s, send `T<unix seconds>` and check again.
7. Record the installation time in UTC. It becomes `installation_date` in `loggers.csv`. Record the socket and site details in the offline register.
8. Show the host the LED. Repeat what to do if something seems wrong, and leave the contact.
9. After the next scheduled load-shedding window, check that the logger recorded an interruption: at the next visit, or by asking the host to report the LED. If it did not, the socket is probably backed up (§4).

## 7. Visits

Each logger is visited every four weeks. At each visit:

1. Send `S` and note the state, clock and supply.
2. Send `F` to flush the buffers. Within 30 s, swap the card for the logger's prepared spare (§5).
   * The logger keeps sampling. It buffers in RAM while no card is present and writes to the new card once it mounts it. Check `sd=1` with `S`.
   * The spare must carry the logger's own `/CONFIG.TXT`. The configuration is read only at boot, so after the next reboot a card without it would leave the logger as `SW-UNSET` with default calibration.
3. Send `T<unix seconds>` from a network-synchronised laptop. The applied offset is logged as `CLOCK_SET`, which measures the clock's drift since the last visit.
4. Inspect the enclosure and the adapters for heat marks, swelling, smell or damage, and check that nothing has been moved. Remove the logger if anything is wrong (docs/SAFETY.md §4).
5. Afterwards:
   * copy the collected card unchanged into the raw archive;
   * compute a SHA-256 checksum of every file;
   * keep two copies, one of them off-site;
   * do not edit raw files (data/README.md, *Adding field records*).
6. Fill in a visit record (docs/FIELD_LOG.md).

## 8. Removal

1. Send `F`, note the time in UTC and the last `S` output, then unplug both adapters. The removal time becomes `removal_date` in `loggers.csv`.
2. Collect the card and handle it as in §7.
3. Check the site for anything left behind, and thank the host.
4. Recalibrate the logger after removal. Comparing with its pre-installation calibration bounds its drift (firmware/docs/CALIBRATION.md, *When to calibrate*).

## 9. Records and privacy

* **Offline only.**
  * The consent forms, the site register (host, address, socket, feeder name, transformer) and the completed field logs stay offline with the field engineer, in a locked or encrypted store.
  * Only the anonymised logger registry and event tables enter the repository.
* **Photographs.** Photographs of premises, people, house numbers, bills or meters are not taken for the repository.
* **Visit notes.** Notes about a visit record only what affects the data: the logger was moved, unplugged, damaged, or its socket was switched off. They do not record anything about the household beyond that.
* **Withdrawal.** Deletions on withdrawal are carried out in the raw archive and in the curated tables, and noted in the field log.
