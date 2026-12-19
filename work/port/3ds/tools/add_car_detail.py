"""Create car detail meshes, registration plates and driver assets."""
import hashlib
import math
import struct
import sys
import tempfile
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))
sys.path.insert(0, str(TOOLS.parents[2] / "scripts"))

import add_rosters  # noqa: E402
import area_textures  # noqa: E402
import car_plate  # noqa: E402
import driver_wheel  # noqa: E402
import pica_tex  # noqa: E402
from area_to_msh import write_msh  # noqa: E402
from car_model import decode, race_model_level  # noqa: E402
from car_paint import read_colours, remap  # noqa: E402
from carpose_parts import WHEEL_NAMES, rebased_origin, wheel_pose_text, wheel_radius  # noqa: E402
from prepare_car_params import load_cars  # noqa: E402
from prepare_window import geometry, write_normals  # noqa: E402

LEVELS = (2, 3, 4, 5)
BRAKE_NAMES = tuple(prefix + wheel[1:] for prefix in ("D", "B") for wheel in WHEEL_NAMES)
PART_NAMES = WHEEL_NAMES + BRAKE_NAMES                    # draw slot = 1 + index
LAMP_NAMES = ("HLM", "RLM", "BLM", "RVL")                 # the four the draw 0x8c0371c4 uses
# Taken out of the body's part chain by name: 0x8c033d38 (and NP/NP2 by 0x8c034984). Everything else (the body, LST,
# RST, STW, RSM, ...) stays in the chain and is drawn with the body. PUH is taken out by day only.
UNLINKED = frozenset(PART_NAMES + LAMP_NAMES + ("FFL", "ILL", "ILR", "ENV", "WSM", "WS2", "HLC", "PUH", "NPM", "N2M",
                                                "NP", "NP2"))
# A level without one of these keeps the previous level's (0x8c033d38, 0x8c0340f4..0x8c03412e and its wheel loop).
INHERITED = PART_NAMES + ("WS2", "HLC", "plate")
ATLASES = {"uk": ("REG_UK_F", "REG_UK", 3), "sf": ("REG_SF", "REG_SF", 4), "jp": ("REG_JP", "REG_JP", 4)}
UV_FACTOR, UV_VERSION = 2048, 2                           # race models, as prepare_car.py


class DetailError(Exception):
    pass


def plate_key(text):
    return add_rosters.fnv(text.encode("ascii"))


def runtime_plate_strings():
    # Generated plate labels in quick_race.c, one per opponent.
    return [f"STREET {i}" for i in range(1, 6)] + [f"DEMO {i}" for i in range(1, 4)]


def plate_names(text):
    """The two detail/plates/ file names of one registration string."""
    return "%08x_f.tex" % plate_key(text), "%08x_r.tex" % plate_key(text)


def plate_pairs(atlases, region, texts, encoded):
    """{detail-relative name: bytes} of the registration pairs of these strings: the builder's own text path
    (car_plate.compose on the region's atlas)."""
    row = 3 if region == "uk" else 4
    files = {}
    for text in sorted(set(texts)):
        files["plates/" + plate_names(text)[0]], files["plates/" + plate_names(text)[1]] = plate_images(atlases, text, row, encoded)
    return files


def level_records(levels, region):
    """The original's per level part table (0x8c034984, 0x8c033d38) from {level: decoded model or None}.
    Returns {level: {"chain": [parts], "night": [parts], "shade": ..., name: (part, texture table owner) or None}}
    and the lamps. "shade" is the darkening copy of WSM: unlike WSM itself it is not carried down to a level that has a
    model of its own without WSM."""
    plate_name = "NP" if region == "uk" else "NP2"
    records, lamps, previous = {}, {}, None
    for level in range(1, 6):
        model = levels.get(level)
        if model is None:                                 # absent level: the previous level's record
            if previous is None:
                raise DetailError("no level 1 model")
            records[level] = previous
            continue
        named = {}
        for part in model["parts"][1:]:
            if part["name"] in UNLINKED:
                if part["name"] in named:
                    raise DetailError(f"level {level}: two {part['name']} parts")
                named[part["name"]] = (part, model)
        record = {"chain": [(p, model) for i, p in enumerate(model["parts"]) if not i or p["name"] not in UNLINKED],
                  "night": [named["PUH"]] if "PUH" in named else [], "shade": named.get("WSM")}
        for name in INHERITED:
            own = named.get(plate_name if name == "plate" else name)
            record[name] = own or (previous[name] if previous else None)
        for name in LAMP_NAMES:
            if name in named and name not in lamps:
                lamps[name] = named[name]
        records[level] = previous = record
    return records, lamps


def triangles(part, low, texture_count, shift=(0.0, 0.0, 0.0)):
    """{material: [triangle]} of one part, in the car mesh's coordinates, as prepare_car.py converts them."""
    out = {}
    cx, cy, cz = part["centre"]
    uv_min, uv_max = -32768 / UV_FACTOR, 32767 / UV_FACTOR
    for batch in part["batches"]:
        material = batch["material"]
        if material >= texture_count:
            raise DetailError(f"{part['name']}: material {material} outside the texture table")
        for strip in batch["strips"]:
            for j in range(2, len(strip)):
                indices = [strip[j - 2], strip[j - 1], strip[j]]
                if j & 1:
                    indices[0], indices[1] = indices[1], indices[0]
                if len(set(indices)) < 3:
                    continue
                tri = []
                for i in indices:
                    x, y, z, _, u, v = batch["vertices"][i]
                    if u != u:
                        u = struct.unpack("<f", struct.pack("<I", struct.unpack("<I", struct.pack("<f", u))[0] & 255))[0]
                    if v != v:
                        v = 0.0
                    tri.append((-(x + cx) + shift[0], y + cy - low + shift[1], -(z + cz) + shift[2],
                                (u, v, 0xffffffff, i)))
                tv = [1 - c[3][1] for c in tri]
                if not all(math.isfinite(value) for value in tv):
                    raise DetailError(f"{part['name']}: nonfinite V coordinate")
                if min(tv) < uv_min or max(tv) > uv_max:
                    k = math.floor(min(tv))
                    if max(tv) - k <= uv_max:
                        tri = [(a, b, c, (d[0], d[1] + k) + d[2:]) for a, b, c, d in tri]
                if any(not (uv_min <= d[0] <= uv_max and uv_min <= 1 - d[1] <= uv_max) for _, _, _, d in tri):
                    raise DetailError(f"{part['name']}: UV outside the runtime range")
                out.setdefault(material, []).append(tri)
    return out


def tex_bytes(fmt, width, height, rgba):
    _, _, payload = pica_tex.encode(fmt, width, height, rgba, premul=False)
    with tempfile.TemporaryDirectory(prefix="msr-tex-") as work:
        path = Path(work) / "t.tex"
        pica_tex.write_tex(path, fmt, width, height, payload)
        return path.read_bytes()


def two_sided_materials(model):
    """Retail 0x8c033d38 -> 0x8c08ecca and 0x8c0d207c: wheel textures and flag-0x1000 entries are two-sided."""
    cached = model.get("_two_sided")
    if cached is None:
        cached = ({b["material"] for p in model["parts"][1:] if p["name"] in WHEEL_NAMES for b in p["batches"]} |
                  {i for i, entry in enumerate(model["textures"]) if entry[2] & 0x1000})
        model["_two_sided"] = cached
    return cached


class Surfaces:
    """A textured corner mesh: triangles appended in material batches, textures shared by content."""

    def __init__(self, paint, files, encoded):
        self.paint, self.files, self.encoded = paint, files, encoded
        self.triangles, self.rows = [], []

    def texture(self, model, material):
        entry = remap(model["textures"][material], self.paint)
        key = hashlib.sha1(repr(entry).encode()).digest()
        if key not in self.encoded:                      # converting is the slow part: once per pack run
            width, height, rgba = area_textures.decode(entry)
            fmt = area_textures.pica_format(rgba)
            blob = tex_bytes(fmt, width, height, rgba)
            self.encoded[key] = blob, {"rgb565": 0, "rgba5551": 1, "rgba4": 2}[fmt]
        blob, mode = self.encoded[key]
        name = "textures/%s.tex" % hashlib.sha1(blob).hexdigest()[:16]
        self.files[name] = blob
        return name, mode, 1 if material in two_sided_materials(model) else 0

    def add(self, pieces, name=None):
        """pieces: [(model, {material: triangles})]; appends them batched by texture. Returns (first, count)."""
        first = 3 * len(self.triangles)
        batches = {}
        for model, groups in pieces:
            for material, tris in sorted(groups.items()):
                key = name(material) if name else self.texture(model, material)
                batches.setdefault(key, []).extend(tris)
        for (texture, mode, two_sided), tris in batches.items():
            self.rows.append("%d %d %s %d %d\n" % (3 * len(self.triangles), 3 * len(tris), texture, mode, two_sided))
            self.triangles.extend(tris)
        return first, 3 * len(self.triangles) - first

    def mesh(self, prefix, mesh, lighting, materials):
        if not self.triangles or len(self.triangles) > 20000:
            raise DetailError(f"{mesh}: {len(self.triangles)} triangles")
        corners = [struct.pack("<I2f", struct.unpack("<I", struct.pack("<f", u))[0] & 255, u, v)
                   for tri in self.triangles for _, _, _, (u, v, _, _) in tri]
        self.files[prefix + mesh] = mesh_bytes(self.triangles)
        self.files[prefix + lighting] = struct.pack("<4sHHII", b"MSVL", UV_VERSION, 12, len(corners), 0) + b"".join(corners)
        self.files[prefix + materials] = ("MSRM3\n" + "".join(self.rows)).encode("ascii")


def mesh_bytes(tris):
    with tempfile.TemporaryDirectory(prefix="msr-msh-") as work:
        path = Path(work) / "m.msh"
        write_msh(path, tris, diagnostic_lighting=False, unindexed=True)
        return path.read_bytes()


def race_models(blob):
    """{level: decoded model with its texture table} of an unpacked GAME/CARS container."""
    out = {}
    for level in range(1, 6):
        try:
            data = race_model_level(blob, level)
        except ValueError as error:
            if "no drawable geometry" in str(error):
                continue
            raise
        model = decode(data)
        header = model["header"]
        offset = header + 8 + struct.unpack_from("<I", data, header + 8)[0]
        model["data"] = data
        model["textures"] = area_textures.entries(data, offset, model["texture_count"])
        out[level] = model
    return out


def plate_images(atlases, text, row, encoded):
    key = "plate", text, row, hash(tuple(atlases[0])), hash(tuple(atlases[1]))
    if key not in encoded:
        encoded[key] = [tex_bytes("rgb565", 64, 16, car_plate.rgba(car_plate.compose(words, text, row)))
                        for words in atlases]
    return encoded[key]


def car_hand_flags(cars_ini_bytes):
    """Return {Ident: (lhd, rhd)} from unpacked FRONTEND/CARS.INI (0x8c013756)."""
    out, cur = {}, {}
    def flush():
        if cur.get("_sec") == "[CAR]" and "Ident" in cur:
            out[cur["Ident"]] = (int(cur.get("LHD", "0")) != 0, int(cur.get("RHD", "0")) != 0)
    for line in cars_ini_bytes.decode("latin1").splitlines():
        s = line.split(";", 1)[0].strip()
        if s.startswith("["):
            flush()
            cur = {"_sec": s}
        elif "=" in s:
            k, v = s.split("=", 1)
            cur[k.strip()] = v.strip()
    flush()
    return out


def driver_on_right(lhd, rhd, region):
    """Original 0x8c013756: DriverOnRight is 0 in San Francisco ('sf'), 1 in London ('uk') and Tokyo ('jp')."""
    return (not lhd) if region == "sf" else bool(rhd)


def driver_mount(blob, lhd, rhd, region):
    """Driver mount origin (seatX, seatY - 0.05, seatZ - 0.05) in original car space (0x8c034984, 0x8c0aa07e),
    or None when the model's header bit 0x10 at 0x178 is clear (0x8c036350)."""
    if len(blob) < 380 or struct.unpack_from("<I", blob)[0] != 380:
        raise DetailError("unsupported car parameter prefix for driver mount")
    if not (struct.unpack_from("<I", blob, 0x178)[0] & 0x10):
        return None
    sx, sy, sz = struct.unpack_from("<3f", blob, 0xdc)
    if not all(math.isfinite(v) for v in (sx, sy, sz)):
        raise DetailError("nonfinite driver seat position")
    if not driver_on_right(lhd, rhd, region) and sx > 0.0:
        sx = -sx
    return sx, sy - 0.05, sz - 0.05


def driver_geometry(drv_blob):
    """Seated-pose (extra pose 0, 0x8c0a74b8) body triangles for levels 1..5, wheel-local triangles,
    wheel origin in driver space, and (body_tex, wheel_tex) from an unpacked GAME/DRIVERS/MALE*.DRV."""
    alt_poses = [driver_wheel.basis_from_record(struct.unpack_from("<12f", drv_blob, 528 + 64 * s)) for s in range(8)]
    posed_levels = {}
    body_tex = wheel_tex = wheel_tris = None
    for level in range(1, 6):
        wtex, _, wgroups, body = driver_wheel.read_wheel(drv_blob, level)
        if len(body) != 1:
            raise DetailError(f"driver group {level}: expected 1 body texture, got {len(body)}")
        _, btex, tris = body[0]
        if body_tex is None:
            body_tex, wheel_tex = btex, wtex
            wverts = [(*local, (*uv, 0xffffffff, index)) for index, _, uv, _, local in wgroups[level]]
            wheel_tris = list(driver_wheel.strip_triangles(wverts))
            if len(wheel_tris) != 4:
                raise DetailError(f"driver wheel: expected 4 triangles, got {len(wheel_tris)}")
        posed = []
        for tri in tris:
            ptri = []
            for _, _, _, (u, v, _, idx), slot, loc in tri:
                if max(abs(u), abs(1.0 - v)) * 4096 > 32767:
                    raise DetailError("driver UV outside attachment stream range")
                o, b = alt_poses[slot]
                vx = o[0] + loc[0] * b[0][0] + loc[1] * b[1][0] + loc[2] * b[2][0]
                vy = o[1] + loc[0] * b[0][1] + loc[1] * b[1][1] + loc[2] * b[2][1]
                vz = o[2] + loc[0] * b[0][2] + loc[1] * b[1][2] + loc[2] * b[2][2]
                ptri.append((vx, vy, vz, (u, v, 0xffffffff, idx)))
            posed.append(ptri)
        posed_levels[level] = posed
    return posed_levels, wheel_tris, alt_poses[6][0], body_tex, wheel_tex


def _driver_uv_bytes(triangles):
    payload = bytearray(struct.pack("<4sHHII", b"MSVL", 1, 12, len(triangles) * 3, 0))
    for tri in triangles:
        for _, _, _, (u, v, _, _) in tri:
            payload.extend(struct.pack("<I2f", 0, u, v))
    return bytes(payload)


def _driver_tex(entry, encoded):
    key = "driver_tex", hashlib.sha1(repr(entry).encode()).digest()
    if key not in encoded:
        width, height, rgba = area_textures.decode(entry)
        fmt = area_textures.pica_format(rgba)
        encoded[key] = tex_bytes(fmt, width, height, rgba), {"rgb565": 0, "rgba5551": 1, "rgba4": 2}[fmt]
    return encoded[key]


def build_player_driver(geom, hands, encoded=None):
    """Shared driver-local level-1 body + steering wheel + CARS.INI LHD/RHD table for player cars without detail/.
    Files live under <pack>/player_driver/ (~39 KiB total for every Garage vehicle in the pack)."""
    encoded = {} if encoded is None else encoded
    posed_levels, wheel_tris, wheel_orig, body_tex, wheel_tex = geom
    body_blob, body_mode = _driver_tex(body_tex, encoded)
    wheel_blob, wheel_mode = _driver_tex(wheel_tex, encoded)
    level_tris = [[(-vx, vy, -vz, attrs) for vx, vy, vz, attrs in tri] for tri in posed_levels[1]]
    bc, wc = 3 * len(level_tris), 3 * len(wheel_tris)
    wx, wy, wz = -wheel_orig[0], wheel_orig[1], -wheel_orig[2]
    lines = ["MSRPDRV1\n", "driver_corners %d %d %.9g %.9g %.9g\n" % (bc, wc, wx, wy, wz)]
    for ident, (lhd, rhd) in sorted(hands.items()):
        lines.append("hand %s %d %d\n" % (ident, int(bool(lhd)), int(bool(rhd))))
    return {
        "driver.txt": "".join(lines).encode("ascii"),
        "models/driver.msh": mesh_bytes(level_tris),
        "models/driver_lighting.bin": _driver_uv_bytes(level_tris),
        "models/driver_materials.txt": ("MSRM3\n0 %d textures/driver_body.tex %d 0\n" % (bc, body_mode)).encode("ascii"),
        "models/driver_wheel.msh": mesh_bytes(wheel_tris),
        "models/driver_wheel_lighting.bin": _driver_uv_bytes(wheel_tris),
        "models/driver_wheel_materials.txt": (
            "MSRM3\n0 %d textures/driver_wheel.tex %d 1\n" % (wc, wheel_mode)
        ).encode("ascii"),
        "textures/driver_body.tex": body_blob,
        "textures/driver_wheel.tex": wheel_blob,
    }


def build_detail(levels, identity, paint, region, plates, atlases, env, encoded=None, *, driver=None):
    """{path below detail/: bytes} for one car folder.
    levels: race_models(); identity: (Ident, "<model>.<roof>", paint slot); paint: the CARS.INI colour values;
    plates: registration strings; atlases: (front words, rear words); env: the folder's textures/vehicle_env.tex."""
    records, lamps = level_records(levels, region)
    first = levels.get(1)
    if first is None:
        raise DetailError("no level 1 model")
    wheels = {name: records[1][name] for name in WHEEL_NAMES}
    if not all(wheels.values()):
        raise DetailError("level 1 lacks a wheel part")
    body = first["parts"][0]
    low = min(v[1] + p["centre"][1] for p in [body] + [wheels[n][0] for n in WHEEL_NAMES]
              for b in p["batches"] for v in b["vertices"])
    pivots = {name: rebased_origin(wheels[name][0], low) for name in WHEEL_NAMES}

    encoded = {} if encoded is None else encoded
    files = {"carpose_parts.txt": wheel_pose_text(first).encode("ascii")}
    surfaces = Surfaces(paint, files, encoded)
    rows, done = [], {}
    glass, hlc, hlc_normals, glass_done = [], [], [], {}

    def block(key, pieces, name=None):
        if key not in done:
            done[key] = surfaces.add(pieces, name)
        return done[key]

    def plate_texture(material):
        if material not in (0, 1):
            raise DetailError("unknown registration surface")
        return ("textures/plate_%s.tex" % "fr"[material], 0, 0)

    for level in LEVELS:
        record = records[level]
        pieces = [(m, triangles(p, low, m["texture_count"])) for p, m in record["chain"]]
        span = block(("body", tuple(id(p) for p, _ in record["chain"])), pieces)
        rows.append("part %d 0 %d %d 0 %.9g 0 0\n" % (level, span[0], span[1], -low))
        for p, m in record["night"]:
            span = block(("night", id(p)), [(m, triangles(p, low, m["texture_count"]))])
            rows.append("night %d %d %d\n" % (level, *span))
        if record["plate"]:
            p, m = record["plate"]
            surfaces_of_plate = triangles(p, low, 2)      # material 0 front, 1 rear
            for material, side in enumerate("fr"):
                if material in surfaces_of_plate:
                    span = block(("plate", id(p), side), [(m, {material: surfaces_of_plate[material]})], plate_texture)
                    rows.append("plate %d %s %d %d\n" % (level, side, *span))
        for slot, name in enumerate(PART_NAMES, start=1):
            if not record[name]:
                if slot <= 4:
                    raise DetailError(f"level {level} has no {name}")
                continue
            p, m = record[name]
            wheel = "W" + name[1:]
            if slot <= 4:
                # The original re-bases each level's wheel on its own box centre; the game places all of them on the
                # level 1 pivot (carpose_parts.txt), so the difference goes into the vertices.
                own = rebased_origin(p, low)
                shift = tuple(pivots[name][i] - own[i] for i in range(3))
                origin, radius = pivots[name], wheel_radius(p)
            else:
                disc = record["D" + name[1:]]
                if not disc:
                    raise DetailError(f"level {level}: caliper {name} without its disc")
                shift = (0.0, 0.0, 0.0)
                origin = rebased_origin(disc[0], low)
                radius = wheel_radius(record[wheel][0]) if slot <= 8 else 0.0
            span = block(("part", id(p), name), [(m, triangles(p, low, m["texture_count"], shift))])
            rows.append("part %d %d %d %d %.9g %.9g %.9g %.9g\n" % (level, slot, *span, *origin, radius))
        for kind, name in (("shade", "shade"), ("ws2", "WS2"), ("hlc", "HLC")):
            if not record[name]:
                continue
            p = record[name][0]
            key = kind, id(p)
            if key not in glass_done:
                if kind == "hlc":
                    tris, normals = geometry(p, low, reflected=True, colour=0x20202020)
                    glass_done[key] = 3 * len(hlc), 3 * len(tris)
                    hlc.extend(tris)
                    hlc_normals.extend(normals)
                else:
                    tris, _ = geometry(p, low, reflected=False, colour=0xffffffff)
                    glass_done[key] = 3 * len(glass), 3 * len(tris)
                    glass.extend(tris)
            if glass_done[key][1]:
                rows.append("%s %d %d %d\n" % (kind, level, *glass_done[key]))

    surfaces.mesh("", "models/levels.msh", "models/levels_lighting.bin", "car_materials.txt")
    if glass:
        files["models/glass.msh"] = mesh_bytes(glass)
    if hlc:
        if env is None:
            raise DetailError("the model has a reflecting window but the car folder has no textures/vehicle_env.tex")
        files["models/hlc.msh"] = mesh_bytes(hlc)
        with tempfile.TemporaryDirectory(prefix="msr-nrm-") as work:
            write_normals(Path(work) / "n.nrm", hlc_normals)
            files["models/hlc.nrm"] = (Path(work) / "n.nrm").read_bytes()
        files["textures/env.tex"] = env

    if lamps:
        lamp_surfaces = Surfaces(paint, files, encoded)
        parts = ["MSRVL1\n"]
        for name in LAMP_NAMES:
            if name in lamps:
                p, m = lamps[name]
                span = lamp_surfaces.add([(m, triangles(p, low, m["texture_count"]))])
                if span[1]:
                    parts.append("%s %d %d\n" % (name, *span))
        lamp_surfaces.mesh("", "models/lamps.msh", "models/lamps_lighting.bin", "models/lamps_materials.txt")
        files["models/lamps_parts.txt"] = "".join(parts).encode("ascii")

    # every roster plate, the empty plate (the loader's fallback) and every string the game builds itself (D45)
    files.update(plate_pairs(atlases, region, set(plates) | {""} | set(runtime_plate_strings()), encoded))
    files["textures/plate_f.tex"] = files["plates/" + plate_names("")[0]]
    files["textures/plate_r.tex"] = files["plates/" + plate_names("")[1]]

    head = ["MSRD1\n", "car %s %s %d\n" % identity,
            "corners %d %d %d\n" % (3 * len(surfaces.triangles), 3 * len(glass), 3 * len(hlc))]
    if driver is not None:
        mount, geom = driver
        sx, sy, sz = mount
        posed_levels, wheel_tris, wheel_orig, body_tex, wheel_tex = geom
        body_blob, body_mode = _driver_tex(body_tex, encoded)
        wheel_blob, wheel_mode = _driver_tex(wheel_tex, encoded)
        files["textures/driver_body.tex"] = body_blob
        files["textures/driver_wheel.tex"] = wheel_blob
        drv_tris, drv_mats = [], ["MSRM3\n"]
        drv_rows = []
        for level in range(1, 6):
            first_corner = 3 * len(drv_tris)
            level_tris = [[(-(sx + vx), sy + vy - low, -(sz + vz), attrs) for vx, vy, vz, attrs in tri]
                          for tri in posed_levels[level]]
            count_corners = 3 * len(level_tris)
            drv_tris.extend(level_tris)
            drv_mats.append("%d %d textures/driver_body.tex %d 0\n" % (first_corner, count_corners, body_mode))
            drv_rows.append("driver %d %d %d\n" % (level, first_corner, count_corners))
        files["models/driver.msh"] = mesh_bytes(drv_tris)
        files["models/driver_lighting.bin"] = _driver_uv_bytes(drv_tris)
        files["models/driver_materials.txt"] = "".join(drv_mats).encode("ascii")
        files["models/driver_wheel.msh"] = mesh_bytes(wheel_tris)
        files["models/driver_wheel_lighting.bin"] = _driver_uv_bytes(wheel_tris)
        files["models/driver_wheel_materials.txt"] = (
            "MSRM3\n0 %d textures/driver_wheel.tex %d 1\n" % (3 * len(wheel_tris), wheel_mode)
        ).encode("ascii")
        wx, wy, wz = -(sx + wheel_orig[0]), sy + wheel_orig[1] - low, -(sz + wheel_orig[2])
        head.append("driver_corners %d %d %.9g %.9g %.9g\n" % (3 * len(drv_tris), 3 * len(wheel_tris), wx, wy, wz))
        rows.extend(drv_rows)
    files["levels.txt"] = "".join(head + rows).encode("ascii")
    return files


# ---------------------------------------------------------------- whole pack

def roster_cars(out, pack, root, manifest, path):
    """Adds the car folders one roster names to out {folder relative to the pack ('' or ending in '/'):
    (plate region, set of roster plates)}."""
    roster = add_rosters.parse_roster(path.read_bytes())
    region = add_rosters.pack_all.vehicle_plate_region(circuit_of(pack / root, manifest))
    for row in roster["opponents"]:
        for car in (row["car"], row["night_car"]):
            where = root if car == add_rosters.SCENE else f"vehicles/{car}/{region}/"
            have = out.setdefault(where, (region, set()))
            if have[0] != region:
                raise DetailError(f"{where}: used in two plate regions")
            have[1].add(row["plate"])


def car_folders(pack):
    out = {}
    for root, manifest in add_rosters.scene_roots(pack).items():
        for path in sorted((pack / root).glob("events/*.opponents")):
            roster_cars(out, pack, root, manifest, path)
    return out


def quick_car_folders(pack):
    """Quick Race and Watch Demo use colour zero. The chosen roof varies with the hour, plates with the city.
    See menus_flow.c (quickOppColour), quick_race.c (qrFindVehicleSlug) and ai_opponents.c (aiFieldLoadQuickRace).
    """
    for path in sorted(pack.glob("vehicles/*/*/vehicle_export.txt")):
        identity = add_rosters.manifest_identity(path.read_text(encoding="utf-8"))
        if not identity:
            raise DetailError(f"{path}: no vehicle identity")
        if identity[2] == 0:
            where = path.parent.relative_to(pack).as_posix() + "/"
            yield where, folder_region(pack, where)


def detail_folders(pack):
    """Relative folders ('' or ending in '/') of the pack that hold a detail/ : every vehicles/<slug>/<region>/ and every
    scene root (the pack root, circuits/<c>/, circuits/<c>/night/) that has one (a quick race falls back to the scene
    car, "@scene", when no vehicle folder matches)."""
    found = set()
    for pattern in ("vehicles/*/*/detail", "circuits/*/detail", "circuits/*/night/detail", "night/detail", "detail"):
        for path in pack.glob(pattern):
            if path.is_dir():
                parent = path.parent.relative_to(pack).as_posix()
                found.add("" if parent == "." else parent + "/")
    return sorted(found)


def folder_region(pack, where):
    """The registration plate region (uk, sf, jp) of a car folder: the folder's own name for vehicles/<slug>/<region>/,
    else the region of the scene's circuit."""
    parts = where.rstrip("/").split("/")
    if len(parts) == 3 and parts[0] == "vehicles":
        if parts[2] not in ("uk", "sf", "jp"):
            raise DetailError(f"{where}: unknown plate region {parts[2]!r}")
        return parts[2]
    manifest = pack / where / "manifest.txt"
    if not manifest.is_file():
        raise DetailError(f"{where}: no manifest.txt, so no plate region")
    return add_rosters.pack_all.vehicle_plate_region(circuit_of(pack / where, manifest.read_text(encoding="utf-8")))


def circuit_of(folder, manifest):
    for line in manifest.splitlines():
        if line.startswith("circuit_id="):
            return line.partition("=")[2].strip()
    import json
    return json.loads((folder / "course-research.json").read_text(encoding="utf-8"))["selected"]["route"]["Ident"]


class Disc:
    def __init__(self, files):
        self.files = Path(files).resolve()
        self.cars = load_cars(self.files / "FRONTEND/CARS.INI")
        self.hands = car_hand_flags(self.cars)
        self.models, self.headers, self.drivers, self.atlases, self.encoded = {}, {}, {}, {}, {}

    def unpacked(self, relative):
        from pak_unpack import unpak
        data = (self.files / relative).read_bytes()
        return unpak(data) if data[:4] == b"Pak\x1b" else data

    def model(self, name):
        if name not in self.models:
            raw = self.unpacked("GAME/CARS/" + name)
            self.headers[name] = raw[:380]
            self.models[name] = race_models(raw)
        return self.models[name]

    def driver_archive(self, index):
        if index not in self.drivers:
            letter = chr(ord("A") + (index % 11))
            self.drivers[index] = driver_geometry(self.unpacked(f"GAME/DRIVERS/MALE{letter}.DRV"))
        return self.drivers[index]

    def player_driver(self):
        # D41, E124 (0x8c033968). The six drivers share all five poses,
        # the steering wheel, UVs and material mode. Only the suit varies.
        # Keep the seat offset in each car's meshes, share the six textures.
        base = self.driver_archive(0)
        files = build_player_driver(base, self.hands, self.encoded)
        _, mode = _driver_tex(base[3], self.encoded)
        for index, letter in enumerate("BCDEF", 1):
            geom = self.driver_archive(index)
            blob, material = _driver_tex(geom[3], self.encoded)
            if geom[:3] != base[:3] or geom[4] != base[4] or mode != material or blob[:20] != files["textures/driver_body.tex"][:20]:
                raise DetailError(f"MALE{letter}.DRV cannot share the car's driver meshes")
            files[f"textures/driver_{letter}.tex"] = blob
        return files

    def atlas(self, region):
        if region not in self.atlases:
            self.atlases[region] = tuple(car_plate.read_atlas(self.unpacked(f"IMAGES/{name}.TGA"))
                                         for name in ATLASES[region][:2])
        return self.atlases[region]

    def detail(self, directory, region, plates):
        """The detail files of one car folder of a pack."""
        descriptor = directory / "vehicle_export.txt"
        if not descriptor.is_file():
            descriptor = directory / "manifest.txt"
        identity = add_rosters.manifest_identity(descriptor.read_text(encoding="utf-8"))
        if identity is None:
            raise DetailError(f"{descriptor}: no vehicle identity")
        ident, render_model, slot = identity
        name = render_model.rsplit("_", 1)[0]             # CAR.HRD_FEC -> CAR.HRD
        colours = read_colours(self.cars, ident)
        if not 0 <= slot < len(colours):
            raise DetailError(f"{descriptor}: paint slot {slot}")
        env = directory / "textures/vehicle_env.tex"
        try:
            levels = self.model(name)
            lhd, rhd = self.hands.get(ident, (True, True))
            mount = driver_mount(self.headers[name], lhd, rhd, region)
            driver = None
            if mount is not None:
                # A is the neutral fallback for older readers. The grid slot
                # selects the actual suit when the pack is loaded.
                driver = (mount, self.driver_archive(0))
            return build_detail(levels, (ident, name, slot), colours[slot][1], region, plates,
                                self.atlas(region), env.read_bytes() if env.is_file() else None,
                                self.encoded, driver=driver)
        except (DetailError, ValueError, OSError) as error:
            raise DetailError(f"{directory} ({name}): {error}") from error
