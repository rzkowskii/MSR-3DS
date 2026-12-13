"""Record the plate geometry span for the night lighting pass."""
from pathlib import Path

NAME = "models/vehicle_plate.txt"


def plate_span(materials_text, texture_count):
    """(first, count) of the rows whose texture id is past the model's own table (prepare_car.py puts the two
    registration images there), or None. The rows must be contiguous."""
    lines = materials_text.split("\n")
    if lines[0] not in ("MSRM2", "MSRM3"):
        raise ValueError("unknown car material table")
    rows = []
    for line in lines[1:]:
        if not line:
            continue
        first, count, texture, _mode, *_ = line.split()
        if int(Path(texture).stem.rsplit("_", 1)[1]) >= texture_count:
            rows.append((int(first), int(count)))
    if not rows:
        return None
    rows.sort()
    end = rows[0][0]
    for first, count in rows:
        if first != end:
            raise ValueError("number plate corners are not contiguous")
        end += count
    return rows[0][0], end - rows[0][0]


def write_plate(root, texture_count, changed=None):
    span = plate_span((root / "car_materials.txt").read_text(encoding="ascii"), texture_count)
    if span:
        text = "MSRNP1 %d %d\n" % span
        path = root / NAME
        rewrote = not path.is_file() or path.read_text(encoding="ascii") != text
        if rewrote:
            path.write_text(text, encoding="ascii")
        stamp = root / "PACK.txt"
        # restamp when the folder's stamp does not list the file yet (also after an earlier run without --stamp)
        if changed is not None and stamp.is_file() and (rewrote or (" " + NAME + "\n") not in stamp.read_text(encoding="utf-8")):
            changed.append(root)
    return span
