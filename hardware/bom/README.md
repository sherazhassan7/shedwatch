# Bill of materials

`BOM.csv` lists the parts of one Shedwatch logger, as described in hardware/DESIGN.md. Reference designators match DESIGN.md and should match the KiCad schematic in hardware/schematic/.

The cost columns (`Unit_Cost_PKR`, `Total_Cost_PKR`) and `Supplier` are left blank until they're filled in from dated quotes or invoices, as described below.

## Columns

| Column | Content |
|---|---|
| `Component` | reference designator(s), matching DESIGN.md |
| `Description` | part type |
| `Value` | value, rating or part number |
| `Footprint` | package or mounting |
| `Quantity` | per logger |
| `Unit_Cost_PKR` | price per unit in Pakistani rupees, from a dated quote |
| `Total_Cost_PKR` | `Quantity` × `Unit_Cost_PKR` |
| `Supplier` | where the quote came from |
| `Notes` | purpose and constraints |

`tests/test_bom.py` checks the header, the quantities and, once costs are filled in, the totals.

## Sensing PCB cost

The sensing PCB cost **₨1,850 (PKR 1,850) per board**. When filling in the full bill of materials, keep the board as its own line so the other parts (adapters, cell, card, enclosure) can be compared against it.

## Filling in costs

1. **Quotes.** Obtain a written quote for each line, with its date. Keep the quotes in the project archive.
2. **Entering costs.** Enter `Unit_Cost_PKR` and `Supplier`, set `Total_Cost_PKR` = `Quantity` × `Unit_Cost_PKR`, and record the quote date in `Notes`.
3. **Totals.** State the total, the quote dates and the scope (parts only, or parts with PCB and assembly) in this README.
4. **Supplier names.** Name suppliers by business only, never by an individual person.

Prices of plug-in adapters and Li-ion cells are not enough on their own: the certification of each adapter and the measured capacity of each cell matter more than their price (hardware/DESIGN.md §5.3, docs/SAFETY.md).
