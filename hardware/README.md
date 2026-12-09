# Hardware

> **Read docs/SAFETY.md before building, modifying or installing a logger.**

This directory documents the Shedwatch logger: a hand-built ESP32 board that senses the 230 V supply through an isolated stage and records interruptions and voltage sags. Fourteen of them were built and installed on six feeders.

## What's here

| Item | Where |
|---|---|
| Design rationale, circuit calculations, power budget, trade-offs and bench checks | [DESIGN.md](DESIGN.md) |
| Bill of materials | [bom/BOM.csv](bom/BOM.csv), notes in [bom/README.md](bom/README.md) |
| Enclosure drawings | [enclosure/](enclosure/README.md) |
| Sensing PCB cost | ₨1,850 (PKR 1,850) per board ([bom/README.md](bom/README.md)) |

## The board as built

![Logger board revision 1.2](../docs/images/pcb-rev1-2.jpg)

Revision 1.2 is about 125 x 50 mm. Mains enters at the screw terminal J1 and passes through series resistors to a ZMPT101B 2 mA / 2 mA voltage transformer, whose secondary feeds the op-amp U2 and the ESP32 ADC. A slot is milled in the board between this sensing side and the logic side. The ESP32-WROOM-32 (U3), the DS3231SN clock (U4) with its CR2032 cell, the microSD socket (J2) and a USB-C 5 V input (U1) sit on the logic side, with a green and a red status LED. The sections below describe the reference design and its calculations.

## The design in brief

* **Isolation.** The 230 V supply is sensed through a certified plug-in AC-AC transformer, and the logger runs from a certified plug-in 5 V adapter. Everything at mains voltage stays inside those two adapters, so the logger's own board and enclosure carry only extra-low voltage.
* **Sensing chain.** A resistive divider, a 1.65 V ADC bias and a 751 Hz RC filter present 230 V as about 397 mV RMS at the ESP32's ADC (GPIO34). The ADC is sampled at 2 kHz.
* **Timekeeping.** A DS3231 temperature-compensated real-time clock keeps UTC through power cuts.
* **Storage.** Events, status records and minute summaries go to a microSD card as CSV.
* **Backup power.** A protected rechargeable Li-ion cell, with a charger and a load-sharing switch, keeps the logger recording through interruptions. Runtime depends on the cell; DESIGN.md §5.3 works through the numbers.

## Licence

The hardware documentation and any future design files in this directory are licensed under the CERN Open Hardware Licence Version 2 – Permissive (CERN-OHL-P-2.0; full text in `LICENSE-HARDWARE` at the repository root). The notice for this directory:

> Copyright Sheraz Hassan 2024–2026.
>
> This source describes Open Hardware and is licensed under the CERN-OHL-P v2. You may redistribute and modify this source and make products using it under the terms of the CERN-OHL-P v2.
>
> This source is distributed WITHOUT ANY EXPRESS OR IMPLIED WARRANTY, INCLUDING OF MERCHANTABILITY, SATISFACTORY QUALITY AND FITNESS FOR A PARTICULAR PURPOSE. Please see the CERN-OHL-P v2 for applicable conditions.

The licence does not make the design safe, and it does not certify the design for any use (docs/SAFETY.md).
