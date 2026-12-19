"""Record the plate geometry span for the night lighting pass."""
import hashlib
from pathlib import Path
import sys

NAME = "models/vehicle_plate.txt"


def texture_counts(files, wanted):
    """Look up source digests, never names inferred from a paint or a circuit.

    A race export records the SHA of level 1 in single-model layout, exactly
    as check_vehicle_submission.verify_owner_source reconstructs it.
    """
    from car_model import decode, race_model_level

    counts = {}
    missing = set(wanted)

    def match(data):
        digest = hashlib.sha256(data).hexdigest()
        if digest in missing:
            counts[digest] = decode(data)["texture_count"]
            missing.remove(digest)

    for model in sorted((files / "ASYNC").iterdir()):
        if not missing:
            break
        if model.is_file():
            match(model.read_bytes())

    cars = files / "GAME/CARS"
    if missing and cars.is_dir():
        sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "scripts"))
        from pak_unpack import unpak
        for archive in sorted(cars.iterdir()):
            if not missing:
                break
            if not archive.is_file() or archive.suffix not in (".NRM", ".HRD", ".SFT"):
                continue
            try:
                model = race_model_level(unpak(archive.read_bytes()), 1)
            except ValueError:
                # Empty/invalid levels cannot satisfy a digest. Both callers
                # report a failure for every requested model still missing.
                continue
            match(model)
    return counts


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
            path.write_text(text, encoding="ascii", newline="\n")
        stamp = root / "PACK.txt"
        # restamp when the folder's stamp does not list the file yet (also after an earlier run without --stamp)
        if changed is not None and stamp.is_file() and (rewrote or (" " + NAME + "\n") not in stamp.read_text(encoding="utf-8")):
            changed.append(root)
    return span
