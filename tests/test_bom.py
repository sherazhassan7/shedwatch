"""Bill of materials (hardware/bom/BOM.csv): schema and arithmetic.

The BOM is provisional: costs and suppliers may be blank. Once a cost is
entered, the row must be complete and its total consistent.
"""

from __future__ import annotations

import csv
import re

import pytest

BOM_COLUMNS = ["Component", "Description", "Value", "Footprint", "Quantity", "Unit_Cost_PKR", "Total_Cost_PKR",
               "Supplier", "Notes"]


@pytest.fixture(scope="module")
def bom_rows(repo_root):
    with open(repo_root / "hardware" / "bom" / "BOM.csv", newline="", encoding="utf-8") as f:
        reader = csv.reader(f)
        header = next(reader)
        rows = [dict(zip(header, r, strict=True)) for r in reader]
    return header, rows


def test_header_is_exact(bom_rows):
    header, _ = bom_rows
    assert header == BOM_COLUMNS


def test_rows_have_designator_description_and_positive_integer_quantity(bom_rows):
    _, rows = bom_rows
    assert rows, "BOM is empty"
    for r in rows:
        assert r["Component"].strip(), r
        assert r["Description"].strip(), r
        assert re.fullmatch(r"[1-9]\d*", r["Quantity"]), f"{r['Component']}: quantity {r['Quantity']!r}"


def test_designators_are_unique(bom_rows):
    _, rows = bom_rows
    seen: set[str] = set()
    for r in rows:
        for ref in (part.strip() for part in r["Component"].split(",")):
            assert ref not in seen, f"designator {ref} listed twice"
            seen.add(ref)


def test_multi_designator_rows_match_quantity(bom_rows):
    """'R5, R6' with quantity 2: one part per listed designator (sets such as 'U6, Q4' are exempt)."""
    _, rows = bom_rows
    for r in rows:
        refs = [p.strip() for p in r["Component"].split(",")]
        if len(refs) > 1 and len({re.sub(r"\d+$", "", ref) for ref in refs}) == 1:
            assert int(r["Quantity"]) == len(refs), r["Component"]


def test_costs_blank_or_consistent(bom_rows):
    _, rows = bom_rows
    for r in rows:
        unit, total = r["Unit_Cost_PKR"].strip(), r["Total_Cost_PKR"].strip()
        if not unit and not total:
            continue  # provisional row: no quote yet
        assert unit and total, f"{r['Component']}: unit and total cost must be given together"
        assert r["Supplier"].strip(), f"{r['Component']}: a cost needs its supplier"
        assert float(total) == pytest.approx(float(unit) * int(r["Quantity"]), abs=0.01), r["Component"]
