"""Rebuild the circuit list from the verified disc while preserving the game's slot order."""
import argparse
import hashlib
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "work/scripts"), str(ROOT / "work/port/3ds/tools")]
from area_routes import load_routes
from pak_unpack import unpak

# Area display order for this port. Slot numbers include unused zero-point records.
AREAS = ("PACIFIC", "STJAMES", "FINANCIAL", "WESTMINSTER", "TRAFALGAR",
         "ASAKUSA", "SHINJUKU", "SHIBUYA", "FISHERMANS")
# Only these two verified USA Rev A route tables are supported.
TABLES = {
    "ROUTES.INI": "7e431e8f0b7d82ba94be3d59c44104f1526857d4d026bc8e2a8f0ad2886a33c6",
    "ROUTES.PTS": "650df8ddbb28d99df0353c252c2ae96b65f969cb59497415dcffacf75068768b",
}


def _table(files, name):
    data = (Path(files) / "GAME" / "AREAS" / name).read_bytes()
    if hashlib.sha256(data).hexdigest() != TABLES[name]:
        raise ValueError(f"{name} does not match the supported USA Rev A disc.")
    return unpak(data)


def _entries(files):
    entries = load_routes(_table(files, "ROUTES.INI"), _table(files, "ROUTES.PTS"))
    slots = dict.fromkeys(AREAS, 0)
    rows = []
    for entry in entries:
        area = entry["Area"]
        if area not in slots or not re.fullmatch(area + r" [0-9]{2}", entry["Ident"]):
            raise ValueError("Invalid area or route identifier in the route catalogue.")
        slot = slots[area]
        slots[area] += 1
        if entry["points"]:
            row = dict(circuit=entry["Ident"], name=entry["Name"], slot=slot, status="verified")
            rows.append((row, area, len(entry["points"])))
    if len(rows) != 253:
        raise ValueError("The data track must have 253 playable circuits.")
    return sorted(rows, key=lambda item: (AREAS.index(item[1]), item[0]["circuit"]))


def routes(files):
    """Return the ordered route records consumed by the frontend pack builder."""
    return [row for row, _, _ in _entries(files)]


def write(files, out):
    """Write the local route catalogue in the packer's table format."""
    lines = ["# Circuit catalogue", "", "| Circuit | Name | Slot | Points | Area | Order | Status |",
             "|---|---|---|---|---|---|---|"]
    for order, (row, area, points) in enumerate(_entries(files), 1):
        lines.append(f"| {row['circuit']} | {row['name']} | {row['slot']} | {points} | {area} | {order} | {row['status']} |")
    out = Path(out)
    out.parent.mkdir(parents=True, exist_ok=True)
    with out.open("x", encoding="utf-8") as target:
        target.write("\n".join(lines) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", type=Path, help="Extracted work/files directory")
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    try:
        write(args.files, args.out)
    except (OSError, ValueError) as exc:
        parser.exit(1, f"Cannot create the circuit catalogue. {exc}\n")
    print("Verified 253 playable circuits")
