"""Create per-scene and installation manifests for the 3DS loader."""
import hashlib, os, re, sys, tempfile, zlib
from pathlib import Path
from prepare_user_assets import LAUNCHER_FILES, build_assets, packed_car, vehicle_plate_region
from prepare_race_event import fnv


SCHEMA = 1
TOOLS = Path(__file__).resolve().parent
STAMP_FILES = {"PACK.txt", "PACK-SHA256.txt"}
CHUNK_BYTES = 1 << 20
sys.path.insert(0, str(TOOLS))
RUNTIME_FILES = set()


def is_runtime_path(relative_name):
    name = relative_name.casefold()
    return name.partition("/")[0] == "save" or name in RUNTIME_FILES or name in LAUNCHER_FILES


def files_of(root):
    out = []
    for p in sorted(root.rglob("*"), key=lambda q: q.relative_to(root).as_posix()):
        rel = p.relative_to(root).as_posix()
        if is_runtime_path(rel):
            continue
        if p.is_file() and rel not in STAMP_FILES and not p.name.startswith("."):
            if ".." in rel or ":" in rel or "\\" in rel or len(rel) >= 160:
                sys.exit("unsafe path for 3DS loader: %s" % rel)
            out.append((rel, p))
    return out

def inventory_id(body, rows):
    return hashlib.sha256((body + "\n".join(rows)).encode()).hexdigest()[:16]


PACK_REV_HEADER = TOOLS.parent / "proto" / "source" / "pack_rev.h"
BUILT_FROM_ENV = "MSR_BUILT_FROM"


def data_rev():
    """The pack data revision this source expects: the one constant in proto/source/pack_rev.h."""
    match = re.search(r"^#define PACK_DATA_REV (\d+)$", PACK_REV_HEADER.read_text(encoding="utf-8"), re.MULTILINE)
    if not match:
        raise ValueError(f"no PACK_DATA_REV in {PACK_REV_HEADER}")
    return int(match.group(1))


def is_pack_root(root):
    """Only the pack root carries data_rev; circuit, night and vehicle sub-packs do not."""
    root = Path(root).resolve()
    return not (root.name == "night" or root.parent.name in ("circuits", "vehicles") or
                root.parent.parent.name == "vehicles" or
                (root / "vehicle_export.txt").is_file())


def requested_built_from(option=None):
    """--built-from, else $MSR_BUILT_FROM, else None; ValueError unless it is 8 lower-case hex digits."""
    value = option or os.environ.get(BUILT_FROM_ENV) or None
    if value and not re.fullmatch(r"[0-9a-f]{8}", value):
        raise ValueError(f"built_from must be 8 lower-case hex digits, not {value!r}")
    return value


def revision_lines(root, built_from=None, fresh=False):
    """Header lines for a new stamp of root. built_from (or $MSR_BUILT_FROM) says these tools built the pack from that
    commit; fresh says they built it without naming one. Otherwise a restamp keeps what the old stamp says, so that
    restamping old data never makes it look current; a first stamp gets the current data_rev."""
    if not is_pack_root(root):
        return ""
    built_from = requested_built_from(built_from)
    old = Path(root) / "PACK.txt"
    if not built_from and not fresh and old.is_file():
        kept = []
        with old.open(encoding="utf-8") as stream:
            for line in stream:
                if line.startswith(("file=", "end=")):
                    break
                if line.startswith(("data_rev=", "built_from=")):
                    kept.append(line.rstrip("\n") + "\n")
        return "".join(kept)
    return "data_rev=%d\n" % data_rev() + ("built_from=%s\n" % built_from if built_from else "")


def stamp_documents(files, parts, revision=""):
    rows, receipt = [], []
    for rel, p in files:
        digest = hashlib.sha256()
        crc, size = 0, 0
        with p.open('rb') as stream:
            for data in iter(lambda: stream.read(CHUNK_BYTES), b''):
                digest.update(data)
                crc = zlib.crc32(data, crc)
                size += len(data)
        rows.append("file=%08x %d %s" % (crc, size, rel))
        receipt.append("%s  %s" % (digest.hexdigest(), rel))
    body = "schema=%d\nparts=%s\n" % (SCHEMA, ",".join(parts))
    pid = inventory_id(body, rows)
    # The revision lines are not part of pack_id: it names the content.
    text = "MSRPACK 1\n" + body + "pack_id=%s\n" % pid + revision + "".join(r + "\n" for r in rows) + "end=%d\n" % len(rows)
    return pid, text.encode(), ("".join(r + "\n" for r in receipt)).encode()


def stamp(root, parts, *, built_from=None, fresh=False):
    files = files_of(root)
    pid, text, receipt = stamp_documents(files, parts, revision_lines(root, built_from, fresh))
    with tempfile.TemporaryDirectory(prefix=".msr-stamp-", dir=root) as scratch:
        staged = Path(scratch)
        documents = (("PACK-SHA256.txt", receipt), ("PACK.txt", text))
        for name, data in documents:
            with (staged / ("." + name)).open("wb") as stream:
                if stream.write(data) != len(data):
                    raise OSError(f"Short write while staging {name}")
                stream.flush()
                os.fsync(stream.fileno())
        # Only replace the loader's stamp after both documents are complete.
        for name, _ in documents:
            os.replace(staged / ("." + name), root / name)
    print("stamped %s: pack_id=%s files=%d parts=%s" % (root, pid, len(files), ",".join(parts)))
    return pid

def retail_garage_variants(source, root_car, root_roof, root_paint):
    from car_paint import read_colours
    from prepare_car_params import load_cars, sections

    cars = load_cars(source / "work/files/FRONTEND/CARS.INI")
    _, root_model, _ = packed_car(source, root_car, root_roof)
    if root_paint is None:
        root_paint = read_colours(cars, root_car)[0][0]
    variants = []
    for car_number, fields in enumerate((dict(rows) for section, rows in sections(cars) if section == "CAR"), 1):
        car_id = fields["Ident"]
        colours = read_colours(cars, car_id)
        seen_models = set()
        for roof in ("hard", "soft", "topless"):
            _, model, _ = packed_car(source, car_id, roof)
            if model in seen_models:
                continue
            seen_models.add(model)
            body = model.rsplit(".", 1)[1].split("_", 1)[0].lower()
            for slot, (paint, _) in enumerate(colours):
                if (car_id, model, paint) == (root_car, root_model, root_paint):
                    continue
                slug = f"retail-{car_number:02d}-{body}-{slot:02d}"
                variants.append((slug, car_id, roof, paint))
    return variants


def garage_label(assets):
    (_, paint), car_name, render_model = assets
    roof_family = render_model.rsplit(".", 1)[1].split("_", 1)[0]
    body = {"NRM": "Normal body", "HRD": "Hard roof", "SFT": "Soft roof"}[roof_family]
    return f"{car_name} / {paint} / {body}"


def build_scenes(track, source, target, circuit, *, scene_variant, scene_home_gmt, sky_variant, **options):
    auto_scene = scene_variant == "auto"
    assets = build_assets(track, source, target, circuit,
                          scene_variant="day" if auto_scene else scene_variant,
                          sky_variant=sky_variant, twilight_skies=auto_scene, **options)
    if auto_scene:
        night = target / "night"
        build_assets(track, source, night, circuit, scene_variant="night", sky_variant=sky_variant, **options)
        night_hash = fnv((night / "manifest.txt").read_bytes())
        with (target / "manifest.txt").open("a", encoding="ascii") as manifest:
            manifest.write(f"scene_home_gmt={scene_home_gmt}\nnight_manifest_fnv={night_hash:08x}\n")
    return assets
