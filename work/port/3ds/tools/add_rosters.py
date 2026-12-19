"""Build race line, speed and car roster files."""
import collections
import ctypes as C
import hashlib
import json
import re
import struct
import sys
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
PORT = TOOLS.parent
PROTO = PORT / "proto" / "source"
sys.path.insert(0, str(TOOLS))
sys.path.insert(0, str(TOOLS.parents[2] / "scripts"))

import pack_all  # noqa: E402

SCENE_MANIFEST = re.compile(r"(?:vehicles/[^/]+/)?(?:circuits/[^/]+/)?(?:night/)?manifest\.txt")
EVENT_NAME = re.compile(r"R([0-9]{3})_C([0-9]|1[0-5])\.bin")
ROOF_KEYS = ("topless", "hard", "soft")                  # D+0x24 values 0, 1, 2
MAX_OPPONENTS = 5
SCENE = "@scene"
MAGENTA = (0xff00ff00, 0x285a1914)                       # 0x8c013518 "no such colour"
G = 0x8c186044


class RosterError(Exception):
    pass


# ---------------------------------------------------------------- pure parts (no game data)

def fnv(data):
    value = 2166136261
    for byte in data:
        value = ((value ^ byte) * 16777619) & 0xffffffff
    return value


def read_packet(data, race, stage):
    if (len(data) != 192 or data[:8] != b"MSRE\x02\0\0\0" or
            struct.unpack_from("<i", data, 140)[0] != race or data[130] != stage or stage >= data[131]):
        raise RosterError(f"R{race:03d}_C{stage}.bin is not the version 2 packet of that race and stage")
    return {"mode": data[128], "rain": data[132], "opponents": struct.unpack_from("<I", data, 160)[0],
            "fnv": fnv(data)}


def colour_words(values):
    """CARS.INI Colour numbers (R G B shift highlight shadow pivot) as the two words the game stores."""
    r, g, b, e, f, h, i = (v & 255 for v in values)
    return r << 16 | g << 8 | b, e | f << 8 | h << 16 | i << 24


def frontend_catalog(text):
    """frontend.msrfe -> {(car id, render model, paint slot): shared Garage slug}."""
    out = {}
    for line in text.split("\n"):
        f = line.split("\t")
        if f[0] == "G" and len(f) == 7 and f[6] == "shared":
            out[(f[3], f[5], int(f[4]))] = f[1]
    return out


def manifest_identity(text):
    rows = dict(line.split("=", 1) for line in text.splitlines() if "=" in line and not line.startswith("#"))
    try:
        return rows["vehicle_id"], rows["vehicle_render_model"], int(rows["vehicle_paint_slot"])
    except (KeyError, ValueError):
        return None


def pick_car(identity, catalog, scene_identity):
    if identity in catalog:
        return catalog[identity]
    if identity == scene_identity:
        return SCENE
    raise RosterError("no car export for %s %s paint slot %d (pack built without --garage-roster, "
                      "or this variant is missing)" % identity)


def check_export(directory, identity, rating=None, brake=None):
    """Problems of one car folder: a vehicles/<slug>/<region> export, or a scene root."""
    descriptor = directory / "vehicle_export.txt"
    if not descriptor.is_file():
        descriptor = directory / "manifest.txt"
    if not descriptor.is_file():
        return [f"{directory}: no car export"]
    problems = []
    if manifest_identity(descriptor.read_text(encoding="utf-8")) != identity:
        problems.append(f"{descriptor}: not {identity[0]} {identity[1]} paint slot {identity[2]}")
    for name in ("models/vehicle_source.msh", "models/vehicle_lighting.bin", "car_materials.txt", "car_parts.txt",
                 "carpose_parts.txt", "selected_body.bin", "selected_carparams.bin"):
        if not (directory / name).is_file():
            problems.append(f"{directory / name}: missing")
    materials = directory / "car_materials.txt"
    if materials.is_file():
        for token in sorted(set(re.findall(r"textures/\S+\.tex", materials.read_text(encoding="ascii")))):
            if not (directory / token).is_file():
                problems.append(f"{directory / token}: missing")
    params = directory / "selected_carparams.bin"
    if params.is_file():
        data = params.read_bytes()
        if len(data) != 696 or data[:4] != b"MSRC":
            problems.append(f"{params}: not a car parameter packet")
        else:
            for offset, name, want in ((0x20, "Scale", rating), (0xec, "AIBrakeForce", brake)):
                if want is not None and struct.pack("<f", want) != data[8 + offset:12 + offset]:
                    problems.append(f"{params}: {name} differs from CARS.INI")
    return problems


def format_roster(event_fnv, chapter_scale, rows):
    if not 1 <= len(rows) <= MAX_OPPONENTS:
        raise RosterError(f"{len(rows)} opponents")
    out = ["MSROPP3", f"event_fnv {event_fnv:08x}", "pairs 1", "chapter_scale %.9g" % chapter_scale]
    for r in rows:
        line = "opponent %s %d %d %d %08x %08x %g %s %d" % (
            r["car"], r["cardef"], r["grid"], r["roof"], r["colour"][0], r["colour"][1], r["lane"],
            r["night_car"], r["night_roof"])
        if r["plate"]:
            if not all(32 <= ord(c) < 127 for c in r["plate"]):
                raise RosterError("plate is not printable ASCII")
            line += " " + r["plate"]
        out.append(line)
    return ("\n".join(out) + "\n").encode("ascii")


ROW = re.compile(r"opponent (@scene|[A-Za-z0-9_-]{1,31}) (\d{1,2}) (\d) ([012]) ([0-9a-f]{8}) ([0-9a-f]{8}) "
                 r"(-?[0-9.]+) (@scene|[A-Za-z0-9_-]{1,31}) ([012])(?: (.*))?")


def parse_roster(data):
    """Strict reader of format_roster's output (reference for the runtime loader)."""
    lines = data.decode("ascii").split("\n")
    if len(lines) < 6 or lines[0] != "MSROPP3" or lines[-1]:
        raise RosterError("not an MSROPP3 roster")
    head = [re.fullmatch(p, line) for p, line in
            zip((r"event_fnv ([0-9a-f]{8})", r"pairs ([01])", r"chapter_scale ([0-9.]+)"), lines[1:4])]
    rows = [ROW.fullmatch(line) for line in lines[4:-1]]
    if not all(head) or not all(rows) or len(rows) > MAX_OPPONENTS:
        raise RosterError("bad MSROPP3 row")
    out = [{"car": m[1], "cardef": int(m[2]), "grid": int(m[3]), "roof": int(m[4]),
            "colour": (int(m[5], 16), int(m[6], 16)), "lane": float(m[7]), "night_car": m[8],
            "night_roof": int(m[9]), "plate": m[10] or ""} for m in rows]
    if sorted(r["grid"] for r in out) != list(range(len(out))):
        raise RosterError("grid slots are not 0..N-1")
    return {"event_fnv": int(head[0][1], 16), "pairs": int(head[1][1]),
            "chapter_scale": float(head[2][1]), "opponents": out}


def grid_slots(scales):
    """Rank opponents by float32 Scale, preserving source order on ties (0x8c01b978)."""
    order = sorted(range(len(scales)), key=lambda i: C.c_float(scales[i]).value)
    return [order.index(i) for i in range(len(scales))]


def scene_roots(pack):
    """{relative folder ('' or ending in '/'): manifest text}"""
    found = [path for trees in ("", "vehicles/*/") for tail in ("", "night/", "circuits/*/", "circuits/*/night/")
             for path in pack.glob(trees + tail + "manifest.txt")]
    out = {}
    for path in sorted(found):
        rel = path.relative_to(pack).as_posix()
        if path.is_file() and SCENE_MANIFEST.fullmatch(rel):
            out[rel[:-len("manifest.txt")]] = path.read_text(encoding="utf-8")
    return out


def speed_records(data, offsets, slot):
    """Area slot = u32 size, container of that size, then the speed records up to the next slot."""
    start = offsets[slot]
    end = offsets[slot + 1] if slot + 1 < len(offsets) else len(data)
    size = struct.unpack_from("<I", data, start)[0]
    return data[start + 4 + size:end]


# ---------------------------------------------------------------- retail data

class Retail:
    """The original race data, run through the verified C port proto/source/ai_roster.c."""

    def __init__(self, disc, workdir):
        disc = Path(disc).resolve()
        if disc.name != "files" or disc.parent.name != "work":
            raise RosterError("--disc must be the extracted files folder .../work/files")
        import roster_memory as H
        import make_ai_data
        import opponents_roster as R
        import aidriver_path
        import area_routes
        import frontend_dump
        import prepare_user_assets
        import route_pack
        self.H, self.R, self.AP, self.U, self.RP = H, R, aidriver_path, prepare_user_assets, route_pack
        self.disc, self.source = disc, disc.parents[1]
        binary = (disc / "MSR.BIN").read_bytes()
        if hashlib.sha256(binary).hexdigest()[:32] != make_ai_data.SHA:
            raise RosterError("unexpected MSR.BIN (not the analysed USA Rev A image)")
        H.BIN = binary
        R.FRONT = disc / "FRONTEND"
        self.cars, self.opps, self.chapters, self.races = R.load_ini()
        self.ai_data = make_ai_data.pack(binary, [c["scale"] for c in self.chapters])
        self.model = frontend_dump.build_model(frontend_dump.Disc(str(disc)))["races"]
        # The model also lists CAR_CHALLENGES.INI after the roster loader's files; those have no opponents.
        if (len(self.model) < len(self.races) or
                any(m["section"] != r["section"] or len(m["opponents"]) != len(r["opponents"])
                    for m, r in zip(self.model, self.races)) or
                any(m["opponents"] for m in self.model[len(self.races):])):
            raise RosterError("the two race list readers disagree")
        areas = disc / "GAME/AREAS"
        routes = area_routes.load_routes(aidriver_path.load_area(areas / "ROUTES.INI"),
                                         aidriver_path.load_area(areas / "ROUTES.PTS"))
        self.slots, per_area = {}, collections.Counter()
        for r in routes:
            self.slots[r["Ident"]] = (r["Area"], per_area[r["Area"]])
            per_area[r["Area"]] += 1
        self.per_area, self.area_files = per_area, {}
        self.lib = R.build_lib(str(workdir))
        self.render_models = {}

    def ai_path(self, circuit, night, area_slot):
        area, slot = self.slots[circuit]
        if area_slot is not None and area_slot != slot:
            raise RosterError(f"{circuit}: pack says area slot {area_slot}, ROUTES.INI says {slot}")
        key = area, "NTR" if night else "DYR"
        if key not in self.area_files:
            data = self.AP.load_area(self.disc / "GAME/AREAS" / f"{key[0]}.{key[1]}")
            if len(self.AP.area_slots(data)) != self.per_area[area]:
                raise RosterError(f"{key}: slot count differs from ROUTES.INI")
            self.area_files[key] = data
        container = self.AP.container(self.area_files[key], slot)
        main = [i for i in self.AP.items(container) if i["index"] == 0]
        if len(main) != 1 or main[0]["count"] <= 2:
            raise RosterError(f"{circuit}: no AI main line")
        return container

    def ai_speed(self, circuit, night):
        """The bytes of the area slot after the container (call ai_path first: it loads and checks the file)."""
        area, slot = self.slots[circuit]
        data = self.area_files[area, "NTR" if night else "DYR"]
        records = speed_records(data, self.AP.area_slots(data), slot)
        if not records:
            raise RosterError(f"{circuit}: no speed records after the AI line")
        return records

    def render_model(self, cardef, roof):
        key = cardef, roof
        if key not in self.render_models:
            ident = self.cars[cardef]["d"]["Ident"]
            self.render_models[key] = self.U.packed_car(self.source, ident, ROOF_KEYS[roof])[1]
        return self.render_models[key]

    def stage_records(self, race):
        return self.RP.race_record(self.model[race]["section"], self.model[race]["kv"])

    def run(self, race, wet, night):
        reg, _ = self.R.retail_regions(self.cars, self.opps, self.chapters, self.races[race], 8, 0)
        struct.pack_into("<II", reg[G + 0x1dee0], 0xc, int(night), int(wet))   # G+0x1deec, G+0x1def0
        return self.R.run_race(self.lib, reg)

    def opponents(self, race, wet):
        """(chapter scale, rows) for one race stage; rows carry the day and the night roof."""
        R = self.R
        count = len(self.races[race]["opponents"])
        day, night = self.run(race, wet, False), self.run(race, wet, True)
        rows = []
        for k in range(1, count + 1):
            d = k * 0x28c
            cardef, = struct.unpack_from("<I", day[R.DREC], d)
            colour = struct.unpack_from("<II", day[R.DREC], d + 0xc)
            record, = struct.unpack_from("<I", day[R.RACES], 0x20)
            opp, = struct.unpack_from("<I", day[R.HEAP], record - R.HEAP + 4 * (k - 1))
            name_at, = struct.unpack_from("<I", day[R.OPPS], opp - R.OPPS + 12)
            heap = day[R.HEAP]
            paint = heap[name_at - R.HEAP:heap.index(b"\0", name_at - R.HEAP)].decode("latin1")
            slot = next((j for j, (name, n) in enumerate(self.cars[cardef]["colours"])
                         if name.lower() == paint.lower() and
                         colour == colour_words(n)), None)
            if slot is None or colour == MAGENTA:
                raise RosterError(f"race {race} opponent {k}: paint {paint!r} not found on "
                                  f"{self.cars[cardef]['d']['Ident']}")
            plate = day[R.DREC][d + 0x34:day[R.DREC].index(b"\0", d + 0x34)].decode("latin1")
            fields = self.cars[cardef]["d"]
            rows.append({"cardef": cardef, "ident": fields["Ident"], "colour": colour, "slot": slot, "plate": plate,
                         "roof": struct.unpack_from("<I", day[R.DREC], d + 0x24)[0],
                         "night_roof": struct.unpack_from("<I", night[R.DREC], d + 0x24)[0],
                         "rating": R.atof(fields.get("Scale", "0")),
                         "brake": R.atof(fields.get("AIBrakeForce", "0")), "lane": 0.0})
        for row, grid in zip(rows, grid_slots([r["rating"] for r in rows])):
            row["grid"] = grid
        scale, = struct.unpack_from("<f", day[0x8c53bb00], 0xc)          # P[2] after 0x8c07f1dc, mode 8
        return scale, rows


# ---------------------------------------------------------------- whole pack

def stage_roster(pack, folder, retail, catalog, manifest, circuit, race, stage, packet, checked, problems):
    """(roster bytes, rows) of one event packet that has opponents; folder is its scene root."""
    record = retail.stage_records(race)
    if (packet["opponents"] != len(retail.races[race]["opponents"]) or packet["mode"] != record["mode"] or
            record["circuits"][stage]["circuit"] != circuit or
            packet["rain"] != record["circuits"][stage]["rain"]):
        raise RosterError(f"{folder}/events/R{race:03d}_C{stage}.bin: packet disagrees with the disc's race {race}")
    scale, rows = retail.opponents(race, packet["rain"] != 0)
    region = pack_all.vehicle_plate_region(circuit)
    scene_identity = manifest_identity(manifest)
    for row in rows:
        for roof_key, car_key in (("roof", "car"), ("night_roof", "night_car")):
            model = retail.render_model(row["cardef"], row[roof_key])
            # Match the Garage builder's family without relaxing the exact model, roof or paint check.
            if scene_identity and scene_identity[1].endswith("_RAC") and model.endswith("_FEC"):
                model = model[:-4] + "_RAC"
            identity = row["ident"], model, row["slot"]
            try:
                row[car_key] = pick_car(identity, catalog, scene_identity)
            except RosterError as error:
                problems.append(str(error))
                row[car_key] = SCENE
                continue
            directory = folder if row[car_key] == SCENE else pack / "vehicles" / row[car_key] / region
            if (directory, identity) not in checked:
                checked.add((directory, identity))
                problems += check_export(directory, identity, row["rating"], row["brake"])
    return format_roster(packet["fnv"], scale, rows), rows


def plan(pack, retail, rosters=True):
    """All files to write, and a report. Raises before anything is written."""
    roots = scene_roots(pack)
    if "" not in roots:
        raise RosterError(f"{pack} has no manifest.txt")
    frontend = pack / "frontend.msrfe"
    catalog = frontend_catalog(frontend.read_text(encoding="latin1")) if frontend.is_file() else {}
    outputs = {"ai_data.bin": retail.ai_data}
    report = collections.Counter()
    problems, checked, stages, circuits = [], set(), set(), set()
    for root, manifest in roots.items():
        folder = pack / root
        match = re.search(r"^circuit_id=(.+)$", manifest, re.M)
        research = folder / "course-research.json"
        selected = json.loads(research.read_text(encoding="utf-8"))["selected"] if research.is_file() else {}
        circuit = match[1].strip() if match else selected.get("route", {}).get("Ident")
        if circuit not in retail.slots:
            raise RosterError(f"{root or '.'}: unknown circuit {circuit!r}")
        night = root.endswith("night/")
        outputs[root + "ai_path.bin"] = retail.ai_path(circuit, night, selected.get("area_slot"))
        outputs[root + "ai_speed.bin"] = retail.ai_speed(circuit, night)
        report["ai_path files"] += 1
        circuits.add(circuit)
        for path in sorted(folder.glob("events/*.bin")):
            name = EVENT_NAME.fullmatch(path.name)
            if not name:
                continue
            race, stage = int(name[1]), int(name[2])
            packet = read_packet(path.read_bytes(), race, stage)
            stages.add((race, stage))
            if not packet["opponents"]:
                report["packets without opponents"] += 1
                continue
            if not rosters:
                report["packets with opponents left without a roster"] += 1
                continue
            data, rows = stage_roster(pack, folder, retail, catalog, manifest, circuit, race, stage, packet,
                                      checked, problems)
            outputs[f"{root}events/R{race:03d}_C{stage}.opponents"] = data
            report["rosters"] += 1
            report["opponent rows"] += len(rows)
            report["rows whose night body differs"] += sum(r["roof"] != r["night_roof"] for r in rows)
    if problems:
        unique = sorted(set(problems))
        raise RosterError("%d car export problems, nothing written:\n  %s" % (len(unique), "\n  ".join(unique[:40])))
    report["car folders checked"] = len(checked)
    report["circuits"] = len(circuits)
    # Opponent race stages of the disc that this pack cannot offer.
    skipped = collections.defaultdict(list)
    total = 0
    for race, entry in enumerate(retail.races):
        if not entry["opponents"]:
            continue
        for stage, c in enumerate(retail.stage_records(race)["circuits"]):
            total += 1
            if (race, stage) in stages:
                continue
            if c["circuit"] not in circuits:
                why = "circuit not installed"
            elif not c["laps"] and not retail.stage_records(race)["time_ms"]:
                why = "no Laps and no Time in the race data"
            else:
                why = "circuit installed but no event packet (rebuild its events)"
            skipped[why].append(f"R{race:03d}_C{stage}")
    stale = [p for p in pack.rglob("events/*_opp[0-9]_carparams.bin")]
    return outputs, {"counts": dict(report), "opponent_stages_on_disc": total,
                     "stages_without_packet": {k: v for k, v in sorted(skipped.items())},
                     "unreferenced_old_opponent_param_files": len(stale) if rosters else 0}
