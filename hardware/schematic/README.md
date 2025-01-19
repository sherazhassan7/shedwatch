# Schematic

This folder holds the KiCad schematic of the Shedwatch logger board.

## What goes here

* The KiCad project files (`.kicad_pro`, `.kicad_sch`).
* A PDF export, so reviewers without KiCad can read it.

The schematic should use reference designators that match hardware/bom/BOM.csv, and the title block should give the board revision. The reasoning behind the circuit (front end, power path, pin map) is in hardware/DESIGN.md §3.2, §5.1 and §6, and the firmware's pin map is in firmware/include/config.h. If the board and DESIGN.md ever disagree, the schematic is the reference; note the difference here and update DESIGN.md.
