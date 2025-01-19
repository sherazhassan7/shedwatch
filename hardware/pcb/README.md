# PCB

This folder holds the KiCad layout of the Shedwatch sensing and processing board. The board cost ₨1,850 (PKR 1,850) per board (hardware/bom/README.md).

## What goes here

* The KiCad layout (`.kicad_pcb`), drawn from the schematic in hardware/schematic/.
* Fabrication outputs: Gerber and drill files, a pick-and-place file, a fabrication drawing (stack-up, finish, board thickness) and a PDF plot of each layer.
* Revision notes: what changed and why, and which bench checks (hardware/DESIGN.md §11) each revision passed.

Layout guidance is in hardware/DESIGN.md §8. No footprint on this board may be capable of carrying mains voltage: every mains-voltage part stays inside the certified plug-in adapters.
