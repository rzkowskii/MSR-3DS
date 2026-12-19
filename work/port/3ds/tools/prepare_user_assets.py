"""Build validated vehicle and city packs from an extracted disc."""
import convert

import json
import re
import shutil
import struct
import sys
import tempfile
import zlib
from pathlib import Path

ROOF_FIELDS = {"topless": ("Topless", "NRM"), "hard": ("Hard", "HRD"), "soft": ("Soft", "SFT")}
LAUNCHER_FILES = {"msr3ds.3dsx", "msr3ds.smdh"}


HERE = Path(__file__).resolve()


AREAS = ("PACIFIC", "STJAMES", "FINANCIAL", "WESTMINSTER", "TRAFALGAR", "ASAKUSA", "SHINJUKU", "SHIBUYA", "FISHERMANS")
SCENE_VARIANTS = ("day", "night")
MAX_CITY_BATCHES = 1024
MATERIAL_LINE_LIMIT = 255
MESH_HEADER = struct.Struct('<4sHHIIII4sI')
TEXF_HEADER = struct.Struct('<4s6H2I')
TEXTURE_ARCHIVE = 'city_textures.bin'


def city_corner_count(city):
    with city.open('rb') as mesh:
        header = mesh.read(MESH_HEADER.size)
    if len(header) != MESH_HEADER.size:
        raise ValueError('city mesh header is truncated')
    magic, version, _, vertices, indices, _, primitive, magic2, reserved = MESH_HEADER.unpack(header)
    if magic != b'MSHM' or magic2 != b'MSH1' or primitive or reserved:
        raise ValueError('invalid city mesh header for material coverage')
    if version == 2 and indices == 0 and 3 <= vertices <= 600000 and vertices % 3 == 0:
        return vertices
    if version == 1 and 3 <= vertices <= 65536 and 3 <= indices <= 300000 and indices % 3 == 0:
        return indices
    raise ValueError('invalid city mesh corner count')


def city_material_paths(materials, corners):
    limit = (MAX_CITY_BATCHES + 1) * MATERIAL_LINE_LIMIT
    with materials.open('rb') as source:
        table = source.read(limit + 1)
    if len(table) > limit or not table.isascii() or not table.endswith(b'\n'):
        raise ValueError('city material table must use bounded ASCII with LF line endings')
    version, *rows = table[:-1].split(b'\n')
    if version not in (b'MSRM1', b'MSRM2', b'MSRM3') or not 1 <= len(rows) <= MAX_CITY_BATCHES:
        raise ValueError('city material table needs an MSRM1, MSRM2 or MSRM3 header and 1 to 1024 rows')
    field_count = 5 if version == b'MSRM3' else 4 if version == b'MSRM2' else 3
    paths = []
    next_corner = 0
    for index, row in enumerate(rows, 1):
        fields = row.split()
        if (len(row) >= MATERIAL_LINE_LIMIT or any(byte != 9 and not 32 <= byte <= 126 for byte in row)
                or len(fields) != field_count or not all(field.isdigit() for field in fields[:2])
                or (field_count >= 4 and fields[3] not in (b'0', b'1', b'2'))
                or (field_count == 5 and fields[4] not in (b'0', b'1'))):
            raise ValueError(f'invalid city material row {index}')
        first, count = map(int, fields[:2])
        if first != next_corner or count <= 0 or count % 3 or count > corners - next_corner:
            raise ValueError(f'invalid city material geometry range at row {index}')
        token = fields[2]
        if (len(token) > 191 or b'..' in token or b':' in token or b'\\' in token
                or any(part in (b'', b'.') for part in token.split(b'/'))):
            raise ValueError(f'invalid relative city texture path at row {index}')
        paths.append(token)
        next_corner += count
    if next_corner != corners:
        raise ValueError('city materials do not cover the full mesh')
    return table, paths


def read_texf_record(path, *, allow_mipmaps=False):
    with path.open('rb') as source:
        header = source.read(TEXF_HEADER.size)
        if len(header) != TEXF_HEADER.size:
            raise ValueError('TEXF header is truncated')
        magic, version, picafmt, width, height, bpp, tiling, length, crc = TEXF_HEADER.unpack(header)
        sides_valid = all(8 <= side <= 1024 and (side & (side - 1)) == 0 for side in (width, height))
        fmt_ok = ((picafmt in (2, 3, 4) and bpp == 2)
                  or (picafmt == 12 and bpp == 0)
                  or (picafmt == 13 and bpp == 1))
        if magic != b'TEXF' or not fmt_ok or tiling != 1 or not sides_valid:
            raise ValueError('invalid TEXF header')
        def level_bytes(side_w, side_h):
            return (side_w * side_h // 2) if picafmt == 12 else (side_w * side_h * bpp)
        expected = level_bytes(width, height)
        if version == 2 and allow_mipmaps and width == height and width >= 16:
            expected = sum(level_bytes(width >> level, width >> level) for level in range(width.bit_length() - 3))
        elif version != 1:
            raise ValueError('invalid TEXF version or dimensions')
        if length != expected:
            raise ValueError('invalid TEXF header')
        payload = source.read(length + 1)
        if len(payload) != length or zlib.crc32(payload) != crc:
            raise ValueError('invalid TEXF payload size or CRC')
    return header, payload


def car_materials_crc(root):
    # Match loadMaterials: table header, then each row and the CRC of its
    # validated TEXF header (which carries the payload CRC).
    table = (root / "car_materials.txt").read_bytes().splitlines(keepends=True)
    if not table or table[0] not in (b"MSRM1\n", b"MSRM2\n", b"MSRM3\n"):
        raise ValueError("invalid car material table header")
    crc = zlib.crc32(table[0])
    texture_header_crcs = {}
    for row in table[1:]:
        fields = row.split()
        if len(fields) < 3 or not re.fullmatch(rb"textures/car_[0-9]+\.tex", fields[2]):
            raise ValueError("invalid car material texture path")
        texture = fields[2].decode("ascii")
        if texture not in texture_header_crcs:
            header, _ = read_texf_record(root / texture)
            texture_header_crcs[texture] = struct.pack("<I", zlib.crc32(header))
        crc = zlib.crc32(row, crc)
        crc = zlib.crc32(texture_header_crcs[texture], crc)
    return crc


def city_texture_archive_records(staging, table, paths):
    yield None, (struct.pack('<4sII', b'MTX1', len(paths), zlib.crc32(table)),)
    for index, token in enumerate(paths, 1):
        path = staging / token.decode('ascii')
        if path.resolve(strict=True) != path or not path.is_file():
            raise ValueError(f'city texture row {index} needs a regular staging file')
        try:
            header, payload = read_texf_record(path, allow_mipmaps=True)
        except ValueError as error:
            raise ValueError(f'city texture row {index}: {error}') from error
        yield path, (struct.pack('<I', zlib.crc32(token)), header, payload)


def write_city_texture_archive(staging, city, materials, archive):
    table, paths = city_material_paths(materials, city_corner_count(city))
    referenced = set()
    with archive.open('xb') as output:
        for path, blocks in city_texture_archive_records(staging, table, paths):
            output.writelines(blocks)
            if path is not None:
                referenced.add(path)
    return referenced


def packed_car(source, car_id, roof):
    sys.path.insert(0, str(HERE.parent))
    from prepare_car_params import car_sections, load_cars

    if not re.fullmatch(r"[A-Z0-9_]{1,31}", car_id):
        raise ValueError("invalid retail car identifier")
    _, entries = car_sections(load_cars(source / "work/files/FRONTEND/CARS.INI"), car_id)
    fields = dict(entries)
    model = fields["Model"]
    if not re.fullmatch(r"[A-Z0-9_]+", model):
        raise ValueError(f"invalid retail model for {car_id}")

    # MSR.BIN 0x8c035ae8, also implemented by carRoofVariant in car_groups.c.
    available = {key: suffix for key, (field, suffix) in ROOF_FIELDS.items() if int(fields[field])}
    fec = next((available[key] for key in (roof, "topless", "soft", "hard") if key in available), None)
    cth = next((available[key] for key in ("hard", "soft", "topless") if key in available), None)
    if fec is None or cth is None:
        raise ValueError(f"no retail roof geometry declared for {car_id}")
    name = "Astra Sport" if car_id == "ASTRA_SPORT" else fields["Name"]
    return name, f"{model}.{fec}_FEC", f"{model}.{cth}_CTH"


def vehicle_plate_region(circuit):
    area = circuit.split(" ", 1)[0]
    for region, areas in (
        ("uk", {"STJAMES", "TRAFALGAR", "WESTMINSTER"}),
        ("sf", {"PACIFIC", "FINANCIAL", "FISHERMANS"}),
        ("jp", {"ASAKUSA", "SHINJUKU", "SHIBUYA"}),
    ):
        if area in areas:
            return region
    raise ValueError(f"unknown registration region for {circuit}")


def valid_circuit(name):
    return re.fullmatch(r"(%s) \d\d" % "|".join(AREAS), name) is not None


def vehicle_build_environment(source, car_id, roof, paint_name, render_family):
    car_name, frontend_model, physics_model = packed_car(source, car_id, roof)
    from car_model import physics_only

    model_dir = source / "work/files/ASYNC"
    render_model = physics_model if render_family == "cth" else frontend_model
    if render_family == "race":
        render_model = frontend_model.removesuffix("_FEC") + "_RAC"
    extent_model = physics_model
    with (model_dir / physics_model).open("rb") as stream:
        if physics_only(stream.read(389)):
            if render_family == "cth":
                raise ValueError(f"{car_id}: retail CTH {physics_model} has no drawable geometry")
            # The packet's geometry extents are inferred by the port. Use
            # the selected car's render geometry when its CTH has no mesh.
            extent_model = frontend_model
            print(f"{car_id}: {physics_model} has no geometry. Deriving extents from {extent_model}", flush=True)
    if paint_name is None:
        # Keep the first-colour default without an empty shell argument array.
        from car_paint import read_colours
        from prepare_car_params import load_cars

        cars = load_cars(source / "work/files/FRONTEND/CARS.INI")
        paint_name = read_colours(cars, car_id)[0][0]
    env = {}
    env.update(MSR_SOURCE_ROOT=str(source), MSR_PACK_CAR_ID=car_id, MSR_PACK_PAINT_NAME=paint_name,
               MSR_PACK_RENDER_MODEL=render_model, MSR_PACK_PHYSICS_MODEL=extent_model)
    return env, car_name, render_model, extent_model


VEHICLE_LAYER_FILES = {
    "secondary_window": ("models/vehicle_secondary_window.msh",),
    "window": ("models/vehicle_window.msh", "models/vehicle_window.nrm"),
    "player_window": ("models/vehicle_player_window.msh", "models/vehicle_player_window.nrm",
                      "models/vehicle_window_shade.msh"),
    "highlight": ("models/vehicle_highlight.msh", "models/vehicle_highlight.nrm",
                  "models/vehicle_highlight.grp", "textures/vehicle_highlight.tex"),
    "steering_wheel": ("models/vehicle_steering.msh", "models/vehicle_steering_lighting.bin",
                       "models/vehicle_steering_materials.txt", "models/vehicle_steering_pivot.txt"),
    "vehicle_interior": ("models/vehicle_interior.msh", "models/vehicle_interior_lighting.bin",
                         "models/vehicle_interior_materials.txt", "models/vehicle_interior_parts.txt"),
    "vehicle_lamps": ("models/vehicle_lamps.msh", "models/vehicle_lamps_lighting.bin",
                      "models/vehicle_lamps_materials.txt", "models/vehicle_lamps_parts.txt"),
}


def vehicle_layers_at(root):
    layer_manifest = {}
    vehicle_layer_files = [root / "models/vehicle_lighting.bin"]
    for key, names in VEHICLE_LAYER_FILES.items():
        paths = [root / name for name in names]
        if not any(path.exists() for path in paths):
            continue
        if not all(path.is_file() for path in paths):
            raise ValueError(f"incomplete vehicle layer: {key}")
        layer_manifest[key] = names[0]
        vehicle_layer_files.extend(paths)
    plate = root / "models/vehicle_plate.txt"   # optional, no manifest field
    if plate.is_file():
        vehicle_layer_files.append(plate)
    env_texture = root / "textures/vehicle_env.tex"
    if "window" in layer_manifest or "player_window" in layer_manifest:
        vehicle_layer_files.append(env_texture)
    elif env_texture.exists():
        raise ValueError("environment texture generated without a window layer")
    if not all(path.is_file() for path in vehicle_layer_files):
        raise ValueError("incomplete vehicle lighting or environment texture")
    return layer_manifest, vehicle_layer_files


def vehicle_manifest_fields(root, circuit, car_id, paint, render_model, extent_model, layers, source):
    from prepare_race_event import fnv

    paint_slot, paint_name = paint
    source_sha, plate_part, driver_mounts = source
    render_hash = fnv((root / "models/vehicle_source.msh").read_bytes())
    params_hash = fnv((root / "selected_carparams.bin").read_bytes())
    pose_hash = fnv((root / "carpose_parts.txt").read_bytes())
    materials_crc = car_materials_crc(root)
    return (
        f"circuit_id={circuit}\n"
        f"vehicle_id={car_id}\n"
        f"vehicle_paint_slot={paint_slot}\n"
        f"vehicle_paint_name={paint_name}\n"
        f"vehicle_render_model={render_model}\n"
        f"vehicle_extent_model={extent_model}\n"
        f"vehicle_source_sha256={source_sha}\n"
        f"vehicle_plate_part={plate_part}\n"
        f"vehicle_mesh_fnv={render_hash:08x}\n"
        f"vehicle_params_fnv={params_hash:08x}\n"
        f"vehicle_pose_fnv={pose_hash:08x}\n"
        f"vehicle_materials_crc={materials_crc:08x}\n"
        "vehicle=models/vehicle_source.msh\n"
        "lighting=models/vehicle_lighting.bin\n"
        "vehicle_pose=carpose_parts.txt\n"
        + (f"vehicle_driver_mounts={driver_mounts}\n" if driver_mounts else "")
        + "".join(f"{key}={value}\n" for key, value in layers.items())
    )


def exported_vehicle_source(root):
    records = (root / "vehicle_source.txt").read_text(encoding="ascii").splitlines()
    match = re.fullmatch(r"([0-9a-f]{64}) (NP|NP2|none)", records[0]) if records else None
    if not match or len(records) > 2:
        raise ValueError("invalid vehicle source record")
    driver_mounts = records[1] if len(records) == 2 else None
    if driver_mounts is not None:
        from car_model import validate_driver_mount_record
        validate_driver_mount_record(driver_mounts)
    return (*match.groups(), driver_mounts)


def exported_paint(root, requested):
    slot = (root / "vehicle_paint_slot.txt").read_text(encoding="ascii").strip()
    if not re.fullmatch(r"[0-9]{1,3}", slot):
        raise ValueError("invalid exported vehicle paint slot")
    names = (root / "vehicle_paint_name.txt").read_text(encoding="utf-8").splitlines()
    if len(names) != 1 or not names[0].strip() or not names[0].isprintable():
        raise ValueError("invalid exported vehicle paint name")
    name = names[0]
    if requested is not None and requested != name:
        raise ValueError(f"requested paint {requested!r} differs from exported paint {name!r}")
    return slot, name


def build_vehicle_only(source, out, circuit, *, car_id, roof, paint_name, render_family):
    env, car_name, render_model, extent_model = vehicle_build_environment(
        source, car_id, roof, paint_name, render_family)
    with tempfile.TemporaryDirectory(prefix="msr3ds-vehicle-prep-") as tmp:
        out.mkdir(parents=True)
        env.update(MSR_PORT_ROOT=str(out), MSR_TMP_ROOT=tmp, MSR_CIRCUIT=circuit, MSR_VEHICLE_ONLY="1")
        convert.vehicle(env)
    layers, _ = vehicle_layers_at(out)
    paint = exported_paint(out, paint_name)
    fields = vehicle_manifest_fields(out, circuit, car_id, paint, render_model, extent_model,
                                     layers, exported_vehicle_source(out))
    (out / "vehicle_export.txt").write_text("MSRVEXPORT1\n" + fields, encoding="utf-8", newline="\n")
    print(f"Vehicle assets ready at {out}")
    return paint, car_name, render_model


def scene_sky_name(circuit, phase, variant):
    if not valid_circuit(circuit) or phase not in (1, 2, 3, 4) or variant not in (1, 2, 3):
        raise ValueError(f"invalid sky selection: {circuit!r}, phase {phase}, variant {variant}")
    city = {"sf": 1, "uk": 2, "jp": 3}[vehicle_plate_region(circuit)]
    return f"Sky{city}{phase}{variant}"


def scene_inputs(source, circuit, variant, sky_variant=1):
    if not valid_circuit(circuit) or variant not in SCENE_VARIANTS:
        raise ValueError(f"invalid scene selection: {circuit!r} {variant!r}")
    area = circuit.split(" ", 1)[0]
    suffix = "NT" if variant == "night" else "DY"
    phase = 4 if variant == "night" else 2
    archives = source / "work/files/GAME/AREAS"
    inputs = {f"{area}.DY{kind}": archives / f"{area}.{suffix}{kind}" for kind in "PTR"}
    for path in inputs.values():
        if not path.is_file():
            raise ValueError(f"missing {variant} scene archive {path.name} for {circuit}")
    return inputs, scene_sky_name(circuit, phase, sky_variant)


def ground_milestone_standalone(source, staging, unpacked, car_id):
    """Carry the validated R001 ground height into the standalone event and its score binding."""
    from prepare_kudos import bind_named_packet, packet

    event = staging / "selected_event.bin"
    kudos = staging / "selected_kudos.bin"
    original, context = event.read_bytes(), kudos.read_bytes()
    named = (staging / "events/R001_C0.bin").read_bytes()
    vehicle = (staging / "models/vehicle_source.msh").read_bytes()
    route = (staging / "selected_route.txt").read_bytes()
    bind_named_packet(context, original, named, vehicle, route, 1)
    grounded = original[:36] + named[36:40] + original[40:]
    if grounded != original:
        manifest = json.loads((source / "work/manifest.json").read_text())
        grounded_context = packet((unpacked / "CARS.INI.unpak").read_bytes(), manifest, grounded,
                                  vehicle, car_id, 1)
        event.write_bytes(grounded)
        kudos.write_bytes(grounded_context)


def build_assets(track, source, out, circuit, *, accept_caveats=False, city_texture_archive=False,
                 paint_name=None, car_id="ASTRA_SPORT", roof="hard", render_family="fec",
                 scene_variant="day", sky_variant=1, twilight_skies=False):
    from prepare_race_event import fnv

    inputs, sky_selection = scene_inputs(source, circuit, scene_variant, sky_variant)
    if twilight_skies and scene_variant != "day":
        raise ValueError("twilight skies require the day area archives")
    twilight = {phase: scene_sky_name(circuit, digit, sky_variant)
                for phase, digit in (("dawn", 1), ("dusk", 3))} if twilight_skies else {}
    if scene_variant == "night" and (out.is_symlink() or (out.exists() and any(out.iterdir()))):
        raise ValueError("night scene conversion requires an empty output directory")
    env, car_name, render_model, extent_model = vehicle_build_environment(
        source, car_id, roof, paint_name, render_family)
    out.mkdir(parents=True, exist_ok=True)
    print(f"== Convert {scene_variant} scene for {circuit} ({', '.join(path.name for path in inputs.values())})",
          flush=True)
    env.update({
        "MSR_MANIFEST": str(source / "work" / "manifest.json"),
        "MSR_PORT_ROOT": str(out),
        "MSR_TMP_ROOT": str(out / "tmp"),
        "MSR_CIRCUIT": circuit,
        "MSR_RUNTIME_PACK_ONLY": "1",
    })
    if accept_caveats:
        env["MSR_ACCEPT_CAVEATS"] = "1"
    convert.scene(env, inputs)
    staging = out / "romfs"
    model = staging / "models" / "vehicle_source.msh"
    proxy = staging / "models" / "vehicle_proxy.msh"
    texture = staging / "textures" / "dptex_c_m_s.tex"
    city = staging / "models" / "stjames_city.msh"
    keep = {model, proxy, texture, city}
    paint = exported_paint(staging, paint_name)
    vehicle_source = exported_vehicle_source(staging)
    sky_receipt = staging / "sky_selection.txt"
    expected_sky = f"MSRSKY1\n{sky_selection}\n".encode("ascii")
    if twilight or not sky_receipt.is_file() or sky_receipt.read_bytes() != expected_sky:
        area = circuit.split(" ", 1)[0]
        extra = [argument for name in twilight.values() for argument in ("--extra-texture", name)]
        convert.tool("area_sky", out / "tmp" / "pak" / f"{area}.DYP.unpak",
                     source / "work/files/GAME/OTHER/COMMON.GHD", staging, "--texture", sky_selection, *extra)
    if sky_receipt.read_bytes() != expected_sky:
        raise ValueError(f"sky selection differs from {scene_variant} scene for {circuit}")
    sky_textures = {"sky": staging / "textures/stjames_sky.tex"}
    sky_textures.update({f"sky_{phase}": staging / f"textures/{name}.tex" for phase, name in twilight.items()})
    sky_files=[staging/'models/stjames_sky.msh',staging/'sky_selection.txt',*sky_textures.values()]
    if not all(path.is_file() for path in sky_files):
        raise RuntimeError('selected source sky was not generated')
    sky_fields = f"scene_sky_variant={sky_variant}\n"
    for field, path in sky_textures.items():
        header, _ = read_texf_record(path)
        sky_fields += f"{field}_crc={zlib.crc32(header):08x}\n"
    keep.update(sky_files)
    layer_manifest, vehicle_layer_files = vehicle_layers_at(staging)
    keep.update(vehicle_layer_files)
    car_materials = staging / 'car_materials.txt'
    if not car_materials.is_file():
        raise RuntimeError('source car materials were not generated')
    keep.add(car_materials)
    car_parts = staging / 'car_parts.txt'
    if not car_parts.is_file():
        raise RuntimeError('source car parts were not generated')
    keep.add(car_parts)
    car_pose_parts = staging / "carpose_parts.txt"
    keep.add(car_pose_parts)
    selected_body=staging/'selected_body.bin'
    if not selected_body.is_file():
        raise RuntimeError('selected vehicle body was not generated')
    keep.add(selected_body)
    selected_carparams = staging / 'selected_carparams.bin'
    if not selected_carparams.is_file():
        raise RuntimeError('selected vehicle parameters were not generated')
    keep.add(selected_carparams)
    keep.update((staging / 'textures').glob('car_*.tex'))
    selected_route = staging / 'selected_route.txt'
    if not selected_route.is_file():
        raise RuntimeError('selected route was not generated')
    keep.add(selected_route)
    selected_event=staging/'selected_event.bin'
    selected_kudos=staging/'selected_kudos.bin'
    event_dir = staging / 'events'
    event_packets = sorted(event_dir.glob('R*_C*.bin'))
    time_attack = event_dir / 'time_attack.bin'
    if time_attack.is_file():
        event_packets.append(time_attack)
    event_packets.extend(path.with_suffix('.kudos') for path in event_packets[:]
                         if path.with_suffix('.kudos').is_file())
    if circuit == 'STJAMES 27':
        if not selected_event.is_file():
            raise RuntimeError('selected event packet was not generated')
        keep.add(selected_event)
        if not selected_kudos.is_file():
            raise RuntimeError('selected Kudos inputs were not generated')
        keep.add(selected_kudos)
        named_kudos = event_dir / 'R001_C0.kudos'
        if not named_kudos.is_file():
            raise RuntimeError('named Chapter Kudos input was not generated')
        ground_milestone_standalone(source, staging, out / "tmp/pak", car_id)
    else:
        # Generalised circuits carry an event packet when a dry FASTEST HOTLAP
        # exists. Standalone Kudos stays specific to St James 27.
        if circuit != 'STJAMES 01' and selected_event.is_file():
            keep.add(selected_event)
    keep.update(event_packets)
    selected_collision = staging / 'selected_collision.bin'
    if not selected_collision.is_file():
        raise RuntimeError('selected collision grid was not generated')
    keep.add(selected_collision)
    selected_ground = staging / 'selected_ground_colour.bin'   # written beside the grid by area_collision.py when the area has a ground colour table
    if selected_ground.is_file():
        keep.add(selected_ground)
    materials = staging / 'city_materials.txt'
    if not materials.is_file():
        raise RuntimeError('city material pack was not generated')
    archive = staging / TEXTURE_ARCHIVE
    if materials.is_file():
        keep.add(materials)
        loose_city = set((staging / 'textures').glob('city_*.tex'))
        if city_texture_archive:
            loose_city.difference_update(write_city_texture_archive(staging, city, materials, archive))
            keep.add(archive)
        keep.update(loose_city)
    for path in sorted(staging.rglob("*"), reverse=True):
        if path.is_file() and path not in keep:
            path.unlink()
        elif path.is_dir() and not any(path.iterdir()):
            path.rmdir()
    if not all(path.is_file() for path in keep):
        missing = [str(path.relative_to(out)) for path in keep if not path.is_file()]
        raise RuntimeError("selected user assets were not generated: " + ", ".join(missing))
    (out / "models").mkdir(exist_ok=True)
    (out / "textures").mkdir(exist_ok=True)
    shutil.move(str(model), str(out / "models" / model.name))
    shutil.move(str(proxy), str(out / "models" / proxy.name))
    shutil.move(str(texture), str(out / "textures" / texture.name))
    shutil.move(str(city), str(out / "models" / city.name))
    for path in sky_files:
        shutil.move(str(path),str(out/path.relative_to(staging)))
    for path in vehicle_layer_files:
        shutil.move(str(path),str(out/path.relative_to(staging)))
    shutil.move(str(car_materials), str(out / car_materials.name))
    shutil.move(str(car_parts), str(out / car_parts.name))
    shutil.move(str(car_pose_parts), str(out / car_pose_parts.name))
    shutil.move(str(selected_body),str(out/selected_body.name))
    shutil.move(str(selected_carparams), str(out / selected_carparams.name))
    for path in (staging / 'textures').glob('car_*.tex'):
        shutil.move(str(path), str(out / 'textures' / path.name))
    shutil.move(str(selected_route), str(out / selected_route.name))
    if selected_event.is_file():
        shutil.move(str(selected_event),str(out/selected_event.name))
    if selected_kudos.is_file():
        shutil.move(str(selected_kudos),str(out/selected_kudos.name))
    shutil.move(str(selected_collision), str(out / selected_collision.name))
    if selected_ground.is_file():
        shutil.move(str(selected_ground), str(out / selected_ground.name))
    if event_packets:
        (out / 'events').mkdir()
        for path in event_packets:
            shutil.move(str(path), str(out / 'events' / path.name))
    if materials.is_file():
        shutil.move(str(materials), str(out / materials.name))
        if city_texture_archive:
            shutil.move(str(archive), str(out / archive.name))
        for path in (staging / 'textures').glob('city_*.tex'):
            shutil.move(str(path), str(out / 'textures' / path.name))
    shutil.rmtree(staging, ignore_errors=True)
    shutil.rmtree(out / "preview", ignore_errors=True)
    shutil.rmtree(out / "tmp", ignore_errors=True)

    route_hash = fnv((out / selected_route.name).read_bytes())
    collision_hash = fnv((out / selected_collision.name).read_bytes())
    manifest = out / "manifest.txt"
    manifest.write_text(
        "MSR3\n"
        "# Generated from the user's own Track 3 image; do not redistribute the pack.\n"
        + vehicle_manifest_fields(out, circuit, car_id, paint, render_model, extent_model, layer_manifest, vehicle_source)
        + f"scene_variant={scene_variant}\n"
        f"route_fnv={route_hash:08x}\n"
        f"collision_fnv={collision_hash:08x}\n"
        "texture=textures/dptex_c_m_s.tex\n"
        "city=models/stjames_city.msh\n"
        "sky=models/stjames_sky.msh\n"
        "sky_texture=textures/stjames_sky.tex\n"
        + sky_fields
        + (f"city_texture_archive={TEXTURE_ARCHIVE}\n" if city_texture_archive else ""),
        encoding="utf-8", newline="\n",
    )
    print(f"== Pack ready for {circuit}")
    print("manifest: %s" % manifest)
    return paint, car_name, render_model
