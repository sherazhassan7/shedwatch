# Bill of materials

There are two lists, one for each stage of the project.

| File | What it is | Costs |
|---|---|---|
| `BOM_as_built.csv` | The parts of the 14 loggers that were built, with suppliers and prices in rupees | filled in |
| `BOM.csv` | The reference design in hardware/DESIGN.md, with designators matching DESIGN.md | not priced |

## As-built list

`BOM_as_built.csv` has ten lines, bought from Hall Road and a local market in Lahore, with the board from a JLCPCB batch. Columns: designator, component, manufacturer, quantity, supplier, unit cost and line total (rupees).

| Line | Cost (PKR) |
|---|---:|
| ESP32-WROOM-32D module | 522 |
| LM358 op-amp (1.65 V bias and conditioning) | 46 |
| DS3231SN RTC with CR2032 holder and cell | 212 |
| AMS1117-3.3 regulator | 24 |
| MicroSD socket | 62 |
| 3.5 mm signal terminal | 28 |
| Resistors, 1 % (6) | 30 |
| Capacitors (6) | 30 |
| Sensing PCB, about 125 x 50 mm | 394 |
| IP65 enclosure, 5 V isolated adapter and 18650 pack | 510 |
| **Total per logger** | **1,858** |

The sensing PCB cost **₨1,850 (PKR 1,850) per board**.

## Reference design

`BOM.csv` lists the parts of one logger as described in hardware/DESIGN.md (AC-AC transformer front end, diode-clamped divider, charger circuit). Its cost columns are blank. `tests/test_bom.py` checks its header, quantities and, if costs are entered, the totals.
