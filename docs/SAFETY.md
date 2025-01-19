# Safety

> **Read this before building, modifying or installing a logger.**
>
> * The design keeps mains voltage inside certified adapters, but a design is only as safe as the way each unit is built and installed.
> * Do not install a logger in anyone's home or premises until every item under *Before any installation* has been completed by, or with, a qualified person.
> * This document lists hazards and minimum requirements. It does not replace the applicable regulations, the product standards of the parts used, or the judgement of a qualified electrical engineer.

The loggers are meant to sit in hosts' homes, plugged into household sockets, for months, unattended and partly running on a lithium-ion cell. The hazards are electric shock, fire, battery failure and harm to the people living there. The design approach (hardware/DESIGN.md) reduces the first two by keeping all mains-voltage parts inside certified plug-in adapters. That approach works only if every requirement below is met.

## 1. Isolation from mains

* **Certified adapters only.** Voltage sensing uses a plug-in AC-AC transformer that is a **certified safety isolating transformer** under its product standard (for example IEC 61558-2-6). Power comes from a certified plug-in 5 V adapter. Certification must be traceable to a recognised certification body, not just a printed mark.
* **Genuine parts.** Counterfeit and mislabelled adapters are common and may have inadequate insulation between mains and output. Buy from traceable sources. Inspect every unit. Have a qualified person verify the insulation of samples from each batch, using a method appropriate to the adapter's standard.
* **No mains on the logger.** The logger's PCB and enclosure must carry no mains-voltage conductor. Do not replace the plug-in transformer with any circuit that connects the logger to mains directly: resistive dividers, "transformerless" dropper circuits, or PCB-mounted sensor modules with mains on their primary. Such a change is a different design that requires its own safety engineering, creepage and clearance design, and testing.
* **Never open an adapter.** Never modify or repair an adapter, and never splice its mains-side cable.

## 2. Electrical ratings

* **Voltage rating.** Both adapters must be rated for the local supply, 230 V, 50 Hz.
* **Overvoltage.** On local LV networks the voltage can rise far above nominal; a broken neutral can bring a single-phase socket close to 400 V. Prefer adapters whose specification covers such events, or whose standard requires them to fail safely without fire. This is review item 2 in hardware/DESIGN.md §12.
* **Plugs and sockets.** Use plugs that fit local sockets without adapters or force. Do not use multi-way adapters, damaged sockets or extension leads of unknown quality.
* **Logger-side ratings.** Parts on the logger side are rated for extra-low voltage only. Their ratings are listed in hardware/bom/BOM.csv.

## 3. Overcurrent and fault protection

* **Mains side.** The building's installation and the adapters' own protection cover the mains side. The logger relies on them. Do not install at a socket whose circuit protection is missing, damaged or obviously inadequate; ask a qualified electrician if in doubt.
* **5 V input.** A resettable fuse protects the 5 V input, and a TVS diode protects it against surges (hardware/DESIGN.md §7).
* **Battery.**
  * The cell has a protection circuit against over-charge, over-discharge and short circuit, plus a fuse in its positive lead.
  * The firmware also shuts down at 3.30 V. That is a data-integrity measure, not a safety measure: the safety function lies in the protection circuit.
* **Sensing input.** The 180 kΩ series resistor limits the current into the ESP32 even under severe overvoltage.

## 4. Lithium-ion battery

* **Cell sourcing.** Use cells from traceable sources. Measure the capacity of each cell, and reject cells whose capacity is far below their rating. Counterfeit cells are often relabelled used or reject cells with weak internal construction. Reject damaged, swollen, dented or re-wrapped cells.
* **Charging temperature.**
  * The charger's temperature input must be connected to a thermistor at the cell, so that charging stops outside the cell's permitted temperature range (typically 0–45 °C; use the cell's datasheet).
  * Lahore summers can exceed this range indoors, and more so inside an enclosure in a closed room.
  * Whether Li-ion or LiFePO₄ is the right chemistry for these conditions is an open review item (hardware/DESIGN.md §5.1).
* **Placement.** Keep the cell away from heat sources on the board and in the room: direct sun, cooking areas, the top of appliances.
* **Transport and storage.** Transport and store cells partly charged, insulated, in a non-conductive container. Never carry loose cells in pockets or bags with keys or coins.
* **At every visit.** Check the battery voltage in the status records and inspect the enclosure for heat marks, swelling or smell. Remove at once any logger that shows them.
* **Disposal.** Dispose of cells through a battery recycling route, not household waste.

## 5. Separation and enclosure

* **Enclosure.** The logger is closed in a flame-retardant enclosure (UL 94 V-0 or equivalent). It must have no exposed conductors, strain relief on both cables, and a battery compartment that cannot be opened without a tool.
* **Location.**
  * Mount or place the logger where it cannot fall, be stepped on, or be reached easily by children.
  * Keep it away from water, cooking heat and direct sun.
  * The adapters plug directly into the wall socket. Route their cables so that they cannot be tripped over or pinched.
* **Label.** The logger carries a label with its identifier, a project contact, "contains a lithium battery" and "do not open".

## 6. Qualified review

Before any logger is installed in a home, a person qualified for low-voltage electrical installations and product safety reviews, in writing:

1. the selection and certification evidence of both adapters, including behaviour under overvoltage (§1, §2);
2. the schematic, the PCB layout and the bill of materials of the exact revision to be installed;
3. the battery chemistry, cell source, protection circuit, charging temperature control and enclosure (§4, §5);
4. the bench-validation results (hardware/DESIGN.md §11);
5. the installation procedure (docs/INSTALLATION.md);
6. whether any approval, notification or utility consent applies to the installation.

Keep the review, with the reviewer's name, qualification and the revision reviewed, in the project archive. A change to any item reviewed requires a renewed review of that item.

## 7. Laboratory work and validation

* **Extra-low-voltage tests.** Bench validation checks 1–5 in hardware/DESIGN.md §11 need only extra-low voltage. Use a current-limited bench supply, and a function generator or a certified low-voltage AC adapter as the signal source.
* **Mains-derived tests.** Calibration and checks 6–8 use mains-derived test voltages. Only a qualified person, or someone working under that person's direct supervision, may carry them out. The setup needs:
  * an isolated, current-limited and fused test supply;
  * instruments and probes with a measurement-category and voltage rating suitable for the test;
  * no live work.

  This repository gives no wiring instructions for mains-voltage test setups (firmware/docs/CALIBRATION.md, *Safety*).
* **Working practice.** Never work alone on mains-derived setups. Keep the work area clear. De-energise before connecting or disconnecting anything. Use the logger's own plug-in transformer as the only connection to the test supply.
* **Thermal tests.** A logger with a lithium cell is never left unattended in a heated environment without a fire-safe container and a cut-off.

## 8. Installation and visits

* **Plug-in only.** Installation is plug-in only. No wiring work, no opening of sockets, distribution boards or meters, and no connection to the utility's equipment.
* **Socket supply.** The socket must be fed from the utility supply, not from a UPS, inverter, generator or solar backup system (docs/INSTALLATION.md). This keeps the measurement correct and avoids interfering with the host's backup wiring.
* **Leave the building's installation alone.** If anything in the host's installation looks unsafe, do not touch it. Tell the host, and do not install there.
* **Host instructions.** Hosts are told how to unplug the logger, and asked to do so at once, and to call the project contact, if it becomes hot, smells, swells or is damaged. They are never asked to open it.

## 9. Before any installation

- [ ] Both adapters certified and verified (§1, §2)
- [ ] Schematic, PCB, bill of materials and enclosure reviewed for the exact revision (§6)
- [ ] Cell sourcing, capacity measurement, protection and charging temperature control in place (§4)
- [ ] Bench validation passed (hardware/DESIGN.md §11)
- [ ] Logger calibrated (firmware/docs/CALIBRATION.md)
- [ ] Written review on file (§6)
- [ ] Host's informed consent obtained (docs/INSTALLATION.md)

Complete the list for every new logger and every board revision.
