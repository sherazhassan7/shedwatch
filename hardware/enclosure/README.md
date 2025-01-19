# Enclosure

Drawings and notes for the logger enclosure go here.

## Requirements

These come from hardware/DESIGN.md §9 and docs/SAFETY.md:

* **Material.** Flame-retardant plastic (UL 94 V-0 or equivalent), closed, with no exposed conductors.
* **Battery.** The battery compartment can't be opened without a tool. The cell sits away from the board's heat sources, with the charger's thermistor against it.
* **Cables.** Strain relief for the two adapter cables, so a pulled cable can't stress the board or the cell.
* **Ventilation.** Openings that don't let fingers or objects reach the board.
* **Size.** Big enough for the PCB and an 18650 holder, roughly 120 × 80 × 50 mm.
* **Label.** The logger identifier, a project contact, "contains a lithium battery" and "do not open". No host information.

## What goes here

* drawings or CAD models (STEP for exchange, plus the native source), or the datasheet reference of an off-the-shelf box;
* drilling and cut-out drawings;
* the label artwork.

Record each enclosure revision against the bench checks it passed (hardware/DESIGN.md §11, check 7).
