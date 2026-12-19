"""Convert an extracted Dreamcast disc into a private SD data pack.

The executable and icon are installed separately. Only newly created scratch
directories are written, and the finished directory is published after checks.
"""
import argparse
from concurrent.futures import ProcessPoolExecutor
from contextlib import redirect_stdout
from datetime import datetime
import hashlib
import io
import json
import multiprocessing
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
WORK = HERE.parent / "work"
sys.path[:0] = list(map(str, [HERE, HERE / "audio", WORK / "port/3ds/tools", WORK / "scripts"]))
import add_car_detail as detail
import add_rosters as roster
import catalogue
import car_groups_pack
import cells
import disc as disc_reader
from convert import tool
import credits_pack
import lang_pack
import pack_all
import prepare_frontend_pack as frontend
import prepare_kudos
import prepare_user_assets as assets
import vpak
import msr_native
import circuit_maps
import demo_grid
import vms_icon

ROOT = "STJAMES 27"
# Keep the original Quick Race selection and the four routes available to a fresh profile.
TIME_ATTACK_OPEN = ("STJAMES 09", "TRAFALGAR 10", "FISHERMANS 34", "SHINJUKU 16")
STARTER = (ROOT, "PACIFIC 01", "PACIFIC 07", "ASAKUSA 11", *TIME_ATTACK_OPEN)
REGIONS = {"uk": ROOT, "sf": "PACIFIC 01", "jp": "ASAKUSA 01"}
CAR, PAINT = "ASTRA_SPORT", "Aruba Blue"


def report(message):
    print(message, flush=True)


def scene_folder(pack, circuit):
    return pack if circuit == ROOT else pack / frontend.pack_dir(circuit)


def configure(scratch):
    tempfile.tempdir = str(scratch)
    os.environ.update(TMPDIR=str(scratch), MSR_TEXTURE_CACHE=str(scratch / "textures"),
                      MSR_RUNTIME_PACK_ONLY="1")
    os.environ.pop("MSR_BUILT_FROM", None)


def scene(job):
    source, pack, circuit, offset = job
    with redirect_stdout(io.StringIO()):
        return pack_all.build_scenes(None, source, scene_folder(pack, circuit), circuit,
                                     scene_variant="auto", scene_home_gmt=offset, sky_variant=1,
                                     city_texture_archive=True, accept_caveats=True, paint_name=PAINT)


def garage_car(job):
    source, pack, variant = job
    slug, car, roof, paint = variant
    with redirect_stdout(io.StringIO()):
        for region, circuit in REGIONS.items():
            dest = pack / "vehicles" / slug / region
            info = assets.build_vehicle_only(source, dest, circuit, car_id=car, roof=roof,
                                             paint_name=paint, render_family="fec")
        manifest = frontend.vehicle_manifest(pack, f"vehicles/{slug}/uk/vehicle_export.txt", ROOT)
        return ("G", slug, frontend.clean(pack_all.garage_label(info)), *manifest, "shared")


def starter_cars(garage, retail, pack):
    # One choice per car, plus exact paint and weather-dependent roof for
    # every opponent in the installed events.
    needed, seen = set(), set()
    for circuit in STARTER:
        for file in (scene_folder(pack, circuit) / "events").glob("R*_C*.bin"):
            match = roster.EVENT_NAME.fullmatch(file.name)
            if not match:
                continue
            race, stage = map(int, match.groups())
            packet = roster.read_packet(file.read_bytes(), race, stage)
            if packet["opponents"]:
                _, rows = retail.opponents(race, bool(packet["rain"]))
                for row in rows:
                    for roof in (row["roof"], row["night_roof"]):
                        model = retail.render_model(row["cardef"], roof)
                        needed.add((row["ident"], model.rsplit(".", 1)[1].split("_", 1)[0], row["slot"]))
    selected = []
    for variant in garage:
        slug, car, roof, _ = variant
        _, _, body, slot = slug.split("-")
        if car not in seen or (car, body.upper(), int(slot)) in needed:
            selected.append(variant)
        seen.add(car)
    return selected


def check_open_routes(records, circuits):
    # A rows describe progression. K rows list the catalogue, including uninstalled routes.
    opened = {row[2] for row in records if row[0] == "A" and row[3] == "1"}
    if opened != set(TIME_ATTACK_OPEN):
        raise ValueError("The opening Time Attack routes do not match this disc revision")
    missing = opened.difference(circuits)
    if missing:
        raise ValueError("Missing opening Time Attack routes: " + ", ".join(sorted(missing)))


def menus(files, pack, catalog, circuits, primary, garage):
    (slot, _), name, model = primary
    disc = frontend.fd.Disc(files)
    records = frontend.build_records(disc, root_circuit=ROOT, installed=circuits[1:], catalog=catalog,
                                     packed_car=name, packed_car_id=CAR, packed_paint_slot=str(slot),
                                     packed_render_model=model, packed_vehicle_label=pack_all.garage_label(primary))
    check_open_routes(records, circuits)
    records.extend(garage)
    (pack / "frontend.msrfe").write_bytes(frontend.serialise(records))
    events = [(int(r[1]), int(r[3])) for r in records if r[0] == "E"]
    (pack / "car_groups.txt").write_bytes(car_groups_pack.build_text(disc, events))
    with redirect_stdout(io.StringIO()):
        vms_icon.install(pack, files)
        demo_grid.install(pack, disc)
        if len(circuits) == len(catalog):
            circuit_maps.install(pack)
            if not (pack / demo_grid.FILE_NAME).is_file():
                raise ValueError("The Full garage is missing a demo grid")


def write_files(base, files):
    for name, data in files.items():
        path = base / name
        if not path.is_relative_to(base) or ".." in Path(name).parts:
            raise ValueError(f"Invalid output path {name}")
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)


def driving(files, pack, retail):
    outputs, stats = roster.plan(pack, retail)
    write_files(pack, outputs)
    report(f"Prepared {stats['counts'].get('rosters', 0)} event grids")
    _, _, skipped = prepare_kudos.build_pack_contexts(pack, files)
    if skipped or prepare_kudos.missing_companions(pack):
        raise ValueError("Missing Kudos scoring data")


def car_detail(files, pack):
    # Emit each car immediately so RAM usage stays bounded on the full garage.
    disc = detail.Disc(files)
    folders = detail.car_folders(pack)
    quick = set(detail.runtime_plate_strings())
    # Quick Race also needs the standard paint and the weather-specific roof.
    for folder, region in detail.quick_car_folders(pack):
        folders.setdefault(folder, (region, set()))
    paths = sorted(folders)
    for index, rel in enumerate(paths, 1):
        region, plates = folders[rel]
        data = disc.detail(pack / rel, region, plates | quick)
        write_files(pack / rel / "detail", data)
        if index % 50 == 0 or index == len(paths):
            report(f"Car models and plates {index}/{len(paths)}")
    write_files(pack / "player_driver", disc.player_driver())


def graphics(files, pack, scratch, circuits):
    common = files / "GAME/OTHER/COMMON.GHD"
    with redirect_stdout(io.StringIO()):
        tool("prepare_hud_pack", files / "FRONTEND/MAIN.PAK", pack)
        tool("dump_light_fog", files / "MSR.BIN", files / "FRONTEND/LOCATIONS.INI",
             "--pack", pack / "fog_race.bin")
        for area in sorted({c.split()[0] for c in circuits}):
            for name in ("scenery_pack", "lights_pack"):
                tool(name, area, scratch / area, "--files", files)
        for circuit in circuits:
            source = scratch / circuit.split()[0] / "effects"
            if source.is_dir():
                # Only the generated data belongs in the pack, without source file metadata.
                shutil.copytree(source, scene_folder(pack, circuit) / "effects", copy_function=shutil.copyfile)
        for name in ("shadow_skid_pack", "effects_particles_pack"):
            tool(name, common, pack)
        tool("car_lamps_pack", pack, "--files", files)
        tool("prepare_flyby_pack", files, pack)
        tool("area_sky", "--circuit-variants", common, pack)
        (pack / "msr_text.bin").write_bytes(lang_pack.blob(lang_pack.records(lang_pack.load(files))))
    report("Building menu artwork and credits")
    with redirect_stdout(io.StringIO()):
        (pack / "fe").mkdir()
        tool("frontend_bg_pack", pack / "bg", "--disc", files)
    # Keep the native 3DS menus active in both modes. The alternate page
    # renderer uses a separate layout and can show broken glyphs.
    (pack / "fe/hold.txt").write_text("Use the 3DS menus.\n", encoding="ascii", newline="\n")
    exe = (files / "MSR.BIN").read_bytes()
    (pack / "fe/credits.bin").write_bytes(credits_pack.pack_mscr(*credits_pack.extract_tables(exe)))


def finish(pack, circuits, scratch, jobs):
    with redirect_stdout(io.StringIO()):
        for path in sorted((pack / "vehicles").glob("*/*/vehicle_export.txt")):
            pack_all.stamp(path.parent, ["core"])
        for circuit in circuits:
            folder = scene_folder(pack, circuit)
            pack_all.stamp(folder / "night", ["core"])
            if folder != pack:
                pack_all.stamp(folder, ["core", "audio"])

    def verify(path):
        with vpak.Vpak(path) as archive:
            if not archive.grouped:
                raise ValueError("The circuit archive must use the grouped VPAK3 format")
            errors = archive.verify() or archive.verify_against(pack)
            if errors:
                raise ValueError(f"Archive verification failed. {errors[0]}")

    # Smaller chunks can find more common data between scenes. Retry only
    # the layout step if the console could not address the archive.
    chunk = vpak.DEFAULT_CHUNK
    while True:
        try:
            vpak.build(pack, chunk=chunk, jobs=jobs, check=verify, grouped=True)
            break
        except vpak.ArchiveTooLarge:
            if chunk <= 2048:
                raise
            chunk //= 2
            report(f"Retrying the archive with {chunk}-byte blocks")
    for tree in vpak.TREES:
        (pack / tree).rename(scratch / tree)
    with redirect_stdout(io.StringIO()):
        return pack_all.stamp(pack, ["core", "frontend", "audio", "radio"], fresh=True)


def verified_files(source):
    """Also protect direct command-line use with an existing extraction."""
    work = source / "work"
    files, manifest = work / "files", work / "manifest.json"
    if any(p.is_symlink() for p in (work, files, manifest)) or not manifest.is_file():
        raise ValueError("Use the extraction folder produced by builder/disc.py")
    rows = json.loads(manifest.read_bytes())["files"]
    if disc_reader._fingerprint(rows) != disc_reader.CONTENT_ID:
        raise ValueError("Unrecognised disc manifest. Extract a clean USA Rev A image.")
    expected = {row["name"]: row["sha256"] for row in rows}
    for path in files.rglob("*"):
        if path.is_symlink():
            raise ValueError("Symbolic links are not supported in disc data")
        if path.is_dir():
            continue
        if not path.is_file():
            raise ValueError("Expected ordinary files in the disc extraction")
        name = path.relative_to(files).as_posix()
        with path.open("rb") as stream:
            if hashlib.file_digest(stream, "sha256").hexdigest() != expected.pop(name, None):
                raise ValueError(f"Extracted file changed or unexpected. {name}")
    if expected:
        raise ValueError(f"Missing disc file {min(expected)}")
    return files


def build(source, destination, mode="starter", jobs=2):
    source = Path(source).resolve(strict=True)
    destination = Path(destination).absolute()
    if destination.exists() or destination.is_symlink() or not destination.parent.is_dir():
        raise ValueError("Choose a new output folder in an existing directory")
    destination = destination.parent.resolve(strict=True) / destination.name
    if destination.is_relative_to(source / "work"):
        raise ValueError("Choose an output folder outside the extracted data")
    if not msr_native.library() and not shutil.which("cc"):
        raise ValueError("A C compiler named cc is required to convert this disc")
    if mode not in ("starter", "full") or not 1 <= jobs <= 32:
        raise ValueError("Select starter or full, and 1 to 32 workers")
    report("Checking extracted disc files")
    files = verified_files(source)
    catalog = catalogue.routes(files)
    circuits = [ROOT, *(k["circuit"] for k in catalog if k["circuit"] != ROOT)] if mode == "full" else list(STARTER)
    if not set(circuits) <= {k["circuit"] for k in catalog}:
        raise ValueError("The expected circuits were not found on this disc")
    offset = round(datetime.now().astimezone().utcoffset().total_seconds() / 3600)
    old_tempdir, old_environment = tempfile.tempdir, os.environ.copy()
    try:
        with tempfile.TemporaryDirectory(prefix=".msr-build-", dir=destination.parent) as name:
            scratch = Path(name)
            pack = scratch / "pack"
            configure(scratch)
            retail = roster.Retail(files, scratch)
            report(f"Preparing {len(circuits)} circuits with day and night scenery")
            with ProcessPoolExecutor(jobs, mp_context=multiprocessing.get_context("spawn"),
                                     initializer=configure, initargs=(scratch,)) as pool:
                work = [(source, pack, c, offset) for c in circuits]
                for count, result in enumerate(pool.map(scene, work), 1):
                    if count == 1:
                        primary = result
                    report(f"Circuit {count}/{len(work)}  {circuits[count - 1]}")
                variants = pack_all.retail_garage_variants(source, CAR, "hard", PAINT)
                if mode == "starter":
                    variants = starter_cars(variants, retail, pack)
                report(f"Building {len(variants)} garage variants in three regions")
                garage = []
                for row in pool.map(garage_car, ((source, pack, v) for v in variants)):
                    garage.append(row)
                    if len(garage) % 10 == 0 or len(garage) == len(variants):
                        report(f"Garage {len(garage)}/{len(variants)}")
            menus(files, pack, catalog, circuits, primary, garage)
            driving(files, pack, retail)
            car_detail(files, pack)
            report("Creating route visibility data")
            cells.add(pack, files, jobs=jobs)
            report("Converting effects, sky textures and race cameras")
            graphics(files, pack, scratch, circuits)
            subprocess.run([sys.executable, "-I", "-B", str(HERE / "sound.py"),
                            "--files", str(files), "--pack", str(pack)], check=True)
            report("Packaging and verifying the circuit and vehicle archive")
            identifier = finish(pack, circuits, scratch, jobs)
            if destination.exists() or destination.is_symlink():
                raise ValueError("Output folder appeared during the build")
            pack.rename(destination)
    finally:
        tempfile.tempdir = old_tempdir
        for key in ("TMPDIR", "MSR_TEXTURE_CACHE", "MSR_RUNTIME_PACK_ONLY", "MSR_BUILT_FROM"):
            if key in old_environment:
                os.environ[key] = old_environment[key]
            else:
                os.environ.pop(key, None)
    report(f"Verified local pack {identifier}")
    return destination


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, required=True, help="Extraction root containing work/files")
    parser.add_argument("--out", type=Path, required=True, help="New folder for the SD data")
    parser.add_argument("--mode", choices=("starter", "full"), default="starter")
    parser.add_argument("--jobs", type=int, default=2)
    args = parser.parse_args()
    build(args.source, args.out, args.mode, args.jobs)
