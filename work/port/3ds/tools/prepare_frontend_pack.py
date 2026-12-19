"""Compile front-end records for the 3DS menus."""
import re
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import frontend_dump as fd  # noqa: E402
from area_routes import definitions  # noqa: E402
from race_event import time_ms, time_ms_scan  # noqa: E402
from route_pack import race_record  # noqa: E402
from prepare_kudos import opponent_cars  # noqa: E402
from prepare_user_assets import vehicle_plate_region

LANG_IDS = {"en": None, "de": 2, "fr": 3, "es": 4, "us": 6}

# (label id, string address, owner function start or None, explicit pool address or None)
# Owner function = the menu page builder; the pool word must lie in
# [owner, owner + 0x1400). Where the owner is not identified the exact pool address is checked.
LABELS = [
    ("TITLE_METRO", 0x8C0F2A84, 0x8C05A6FA, None),
    ("TITLE_PRESS_START", 0x8C0F2A94, 0x8C05A6FA, None),
    ("TITLE_MODE_SELECT", 0x8C0F2AA8, 0x8C05A6FA, None),
    ("TITLE_SINGLE", 0x8C0F2ABC, 0x8C05A6FA, None),
    ("TITLE_MULTI", 0x8C0F2ACC, 0x8C05A6FA, None),
    ("HOME_GARAGE", 0x8C0F2968, 0x8C058920, None),
    ("HOME_STREET", 0x8C0F2974, 0x8C058920, None),
    ("HOME_TIMEATTACK", 0x8C0F2984, 0x8C058920, None),
    ("HOME_QUICK", 0x8C0F2990, 0x8C058920, None),
    ("HOME_INTERNET", 0x8C0F299C, 0x8C058920, None),
    ("HOME_SAVE", 0x8C0F29A8, 0x8C058920, None),
    ("HOME_OPTIONS", 0x8C0F29B4, 0x8C058920, None),
    ("HOME_QUIT", 0x8C0F29BC, 0x8C058920, None),
    ("HOME_QUIT_GAME", 0x8C0F29C4, 0x8C058920, None),
    ("GARAGE_DRIVE", 0x8C0F2574, 0x8C0559DE, None),
    ("STREET_WELCOME", 0x8C0F76F8, None, 0x8C0AF77C),
    ("CHAPTER_GLOBAL", 0x8C0F7704, 0x8C0AFC36, None),
    ("CHAPTER_FMT", 0x8C0F771C, 0x8C0AFC36, None),
    ("EVENT_WHERE", 0x8C0F45E4, 0x8C0716A6, None),
    ("EVENT_CITY", 0x8C0F45F4, 0x8C0716A6, None),
    ("EVENT_CIRCUITS", 0x8C0F4608, 0x8C0716A6, None),
    ("EVENT_RECORDS_SET", 0x8C0F4620, 0x8C0716A6, None),
    ("PRE_INSTRUCTIONS", 0x8C0F3BA0, 0x8C066B98, None),
    ("PRE_ROUND", 0x8C0F3C78, 0x8C067354, None),
    ("PRE_ABANDON", 0x8C0F3C88, 0x8C0678A0, None),
    ("PRE_START_PRACTICE", 0x8C0F3CB0, 0x8C0678A0, None),
    ("PRE_START_RACE", 0x8C0F3CCC, 0x8C0678A0, None),
    ("PRE_LAPS", 0x8C105818, None, 0x8C0BCED0),
    ("PRE_WEATHER", 0x8C10582C, None, 0x8C0BD064),
    ("PAUSE_PLAYER", 0x8C0F5334, 0x8C08376A, None),
    ("PAUSE_TITLE", 0x8C0F5344, 0x8C08376A, None),
    ("PAUSE_RESTART", 0x8C0F5044, 0x8C080F48, None),
    ("PAUSE_QUIT_RACE", 0x8C0F505C, 0x8C080F48, None),
    ("PAUSE_EXIT", 0x8C0F5068, 0x8C080F48, None),
    ("PAUSE_QUIT_Q", 0x8C0F52D4, 0x8C0819F4, None),
    ("YES", 0x8C0F52E0, 0x8C0819F4, None),
    ("NO", 0x8C0F52E4, 0x8C0819F4, None),
    ("RESULT_TARGET", 0x8C0F786C, 0x8C0B18B2, None),
    ("RESULT_RACE_RECORDS", 0x8C0F7884, 0x8C0B18B2, None),
    ("RESULT_YOUR_KUDOS", 0x8C0F7894, 0x8C0B18B2, None),
    ("RESULT_FAILED", 0x8C1060D4, None, 0x8C0C4480),
    ("RESULT_CHAPTER_DONE", 0x8C10686C, None, 0x8C0C84DC),
    ("RESULT_NEW_RACE", 0x8C106898, None, 0x8C0C84E4),
    ("OPT_SETTINGS", 0x8C0F2934, 0x8C0585B8, None),
    ("OPT_RECORDS", 0x8C0F2940, 0x8C0585B8, None),
    ("OPT_DEMOS", 0x8C0F2948, 0x8C0585B8, None),
    ("OPT_CHEATS", 0x8C0F2960, 0x8C0585B8, None),
    ("BACK", 0x8C0F28E0, 0x8C0585B8, None),
    ("REC_TIMEATTACK", 0x8C0F406C, 0x8C06CB4C, None),
    ("REC_KUDOS", 0x8C0F40D4, 0x8C06DAEA, None),
    ("ATTRACT_DEMO_IN", 0x8C0F03FC, 0x8C01B054, None),
]
# Help-text records used by the home page FUN_8c058920 (decompiled: FUN_8c0641f0(button, record, ...)).
HOME_HELP = {"HELP_GARAGE": 0x8C115058, "HELP_STREET": 0x8C11508C, "HELP_NEED_CAR": 0x8C1151F8,
             "HELP_TIMEATTACK": 0x8C1150C0, "HELP_QUICK": 0x8C1150F4, "HELP_INTERNET_UNREG": 0x8C115128,
             "HELP_INTERNET": 0x8C11515C, "HELP_OPTIONS": 0x8C115190, "HELP_QUIT": 0x8C115024,
             "HELP_SAVE": 0x8C116168}
# Cheat name strings registered by 0x8c05f7d4 (record 0x14 bytes at 0x8c53aa58), in registration order.
CHEAT_NAME_ADDRS = (0x8C0F331C, 0x8C0F3338, 0x8C0F3350, 0x8C0F3360,
                    0x8C0F3374, 0x8C0F337C, 0x8C0F3384, 0x8C0F33A0)
CHEAT_REGISTER = 0x8C05F7D4
BONUS_LIMIT = 50
BONUS_TEXT = 32
GAME_VAR_KEYS = ("RunDemo", "RunFrontend", "SkipIntroScreens", "SkipPresentation", "SkipClockSet",
                 "Skip5060hz", "DefaultCircuit", "DefaultCar", "DefaultFirstName", "DefaultSecondName",
                 "DefaultNickname", "DefaultNumberplate", "CheatMenuEnabled")
EXTRA_KEYS = ("InitialJokers", "JokersEvery", "MaxJokers")
CAR_GROUP_LIMIT = 50
CAR_LIST_LIMIT = 64
RACE_LIMIT = 585
ROUTE_LIMIT = 270
OPEN_CIRCUIT_LIMIT = 10


def clean(s):
    """Pack fields may not contain TAB/CR/LF; the 3DS console shows Latin-1 bytes."""
    return s.replace("\t", " ").replace("\r", " ").replace("\n", " ")


def pool_refs(binary, addr):
    pat, out, i = struct.pack("<I", addr), [], binary.find(struct.pack("<I", addr))
    while i >= 0:
        if i % 4 == 0:
            out.append(fd.LOAD_BASE + i)
        i = binary.find(pat, i + 1)
    return out


def read_labels(binary):
    rows, problems = [], []
    for lid, addr, owner, pool in LABELS:
        o = addr - fd.LOAD_BASE
        text = fd.cstr(binary, addr)
        if binary[o - 1] != 0 or not text or not all(32 <= ord(ch) < 127 for ch in text):
            problems.append("%s: no printable string starting at 0x%08x" % (lid, addr))
            continue
        refs = pool_refs(binary, addr)
        if owner is not None:
            good = any(owner <= r < owner + 0x1400 for r in refs)
            where = "in 0x%08x+0x1400" % owner
        else:
            good = pool in refs
            where = "at 0x%08x" % pool
        if not good:
            problems.append("%s: no literal-pool word for 0x%08x %s (refs %s)" %
                            (lid, addr, where, [hex(r) for r in refs[:4]]))
            continue
        rows.append((lid, text))
    return rows, problems


def cheat_rows(binary):
    rows = []
    for index, addr in enumerate(CHEAT_NAME_ADDRS):
        text = fd.cstr(binary, addr)
        if (binary[addr - fd.LOAD_BASE - 1] != 0 or not re.fullmatch(r"[A-Z0-9_]{1,15}", text) or
                not any(CHEAT_REGISTER <= r < CHEAT_REGISTER + 0x200 for r in pool_refs(binary, addr))):
            raise RuntimeError("cheat name check failed at 0x%08x" % addr)
        rows.append(("H", str(index), text))
    return rows


def car_restriction(name, cars):
    """0x8c013de4 then 0x8c013d70: None if `name` is no car group, else the car index whose Ident
    (then Style) is `name`, 0 when none."""
    if not any(car.get("Group") == name for car in cars):
        return None
    for key in ("Ident", "Style"):
        for index, car in enumerate(cars):
            if car.get(key) == name:
                return index
    return 0


def bonus_rows(extra_sections, car_sections):
    """The [BONUS] records of 0x8c016708 / 0x8c01790e, car restrictions already resolved."""
    cars = [dict(section["kv"]) for section in car_sections if section["name"] == "CAR"]
    sections = [section for section in extra_sections if section["name"] == "BONUS"]
    if len(sections) > BONUS_LIMIT:
        raise ValueError("more than 50 [BONUS] sections")
    rows = []
    for index, section in enumerate(sections):
        chapter = race = start = end = 0
        kudos, car, reward, name = 0.0, -1, "", ""
        for key, value in section["kv"]:
            value = value.strip('"')
            if key == "Name":
                name = value
            elif key == "Reward":
                reward = value
            elif key == "Chapter":
                chapter = int(value)
            elif key == "Race":
                race = int(value)
            elif key == "Kudos":
                kudos = fd.f32(float(value))
            elif key == "Restrict":
                found = car_restriction(value, cars)
                if found is not None:
                    car = found
                    continue
                window = re.match(r"\s*(\d+)-\s*(\d+)", value)
                if not window:
                    raise ValueError(f"[BONUS] {index}: Restrict is neither a car group nor a time window")
                start, end = (int(window[1]) // 10) & 0xff, (int(window[2]) // 10) & 0xff
        if any(clean(text) != text or len(text.encode("latin1", "replace")) >= BONUS_TEXT for text in (name, reward)):
            raise ValueError(f"[BONUS] {index}: Name or Reward does not fit {BONUS_TEXT - 1} characters")
        rows.append(("B", str(index), str(chapter), str(race), repr(kudos), str(car), str(start), str(end),
                     reward, name))
    return rows


def open_rows(extra_sections):
    names = [ident for section in extra_sections if section["name"] == "OPEN CIRCUITS"
             for key, ident in section["kv"] if key == "Circuit"]
    if len(names) > OPEN_CIRCUIT_LIMIT:
        raise ValueError("too many OPEN CIRCUITS")
    return [("O", str(index), clean(name)) for index, name in enumerate(names)]


def area_zones(location_sections):
    """AREA Ident -> GMT of its CITY (LOCATIONS.INI), plus CITY Ident -> GMT."""
    cities = {}
    for section in location_sections:
        if section["name"] == "CITY":
            kv = dict(section["kv"])
            cities[kv["Ident"]] = int(kv["GMT"])
    areas = {}
    for section in location_sections:
        if section["name"] == "AREA":
            kv = dict(section["kv"])
            areas[kv["Ident"]] = cities[kv["City"]]
    return areas, cities


def home_time_zone(home_city):
    """0x8c015c9c..0x8c015d10: the zone depends only on which city HomeCity names."""
    return {"SANFRAN": -8, "LONDON": 0}.get(home_city, 9)


def home_city(game_vars, extra_sections):
    """HomeCity as the game sees it: EXTRAS.INI [GAME VARS], overridden by FRONTEND.INI [GAME VARS] (game_vars)."""
    return dict(game_vars).get("HomeCity") or next((value for section in extra_sections if section["name"] == "GAME VARS"
                                                    for key, value in section["kv"] if key == "HomeCity"), None)


def pack_dir(circuit):
    return "circuits/%s/" % circuit.replace(" ", "_")


def route_definitions(disc):
    path = Path(disc.root) / "GAME" / "AREAS" / "ROUTES.INI"
    if not path.is_file():
        return []
    raw = path.read_bytes()
    if raw.startswith(b"Pak\x1b"):
        decoded, used = fd.unpak(raw)
        if any(raw[used:]):
            raise ValueError("unused non-zero data after ROUTES.INI Pak stream")
        raw = decoded
    return definitions(raw)


def route_save_rows(routes, races, extra_sections, zones=None):
    if not routes:
        return [], {}
    race_base = len(races)
    split_base = sum(race["mode"] == 2 for race in races)
    if race_base + len(routes) > RACE_LIMIT or split_base + len(routes) > ROUTE_LIMIT:
        raise ValueError("Time Attack save slots exceed retail profile capacity")

    circuit_ids = {route["Ident"] for route in routes}
    if (len(circuit_ids) != len(routes) or
            any(not re.fullmatch(r"[A-Z]+ [0-9]{2}", ident) for ident in circuit_ids)):
        raise ValueError("malformed or duplicate ROUTES.INI circuit identity")
    attack_slots = {
        route["Ident"]: (race_base + index, split_base + index, int(fd.f32(route["Length"]) > 0.0))
        for index, route in enumerate(routes)
    }
    open_sections = [section for section in extra_sections if section["name"] == "OPEN CIRCUITS"]
    if not open_sections:
        return [], attack_slots
    declarations = [entry for section in open_sections for entry in section["kv"]]
    open_names = [ident for key, ident in declarations if key == "Circuit"]
    if (len(open_names) != len(declarations) or len(open_names) > OPEN_CIRCUIT_LIMIT or
            len(set(open_names)) != len(open_names) or any(ident not in circuit_ids for ident in open_names)):
        raise ValueError("invalid EXTRAS.INI OPEN CIRCUITS declarations")

    # The retail single-player unlock pass considers the first four names
    # even when the fourth follows the multiplayer-only comment.
    starters = set(open_names[:4])
    rows = [("A", str(slots[0]), ident, "1" if ident in starters else "0")
            for ident, slots in attack_slots.items()]
    if zones is not None:
        rows = [row + (str(zones[route["Area"]]),) for row, route in zip(rows, routes)]
    return rows, attack_slots


def rule_rows(model):
    """R rows: what the pre-race page 0x8c06581c reads for STREET RACE and CHALLENGE."""
    rows = []
    for race in model["races"]:
        if race["mode"] not in (5, 6):
            continue
        record = race_record(race["section"], race["kv"])
        row = ("R", str(race["index"]), str(record["subtype"]), str(record["opponents"]),
               str(record["requested"]), repr(float(record["param"])))
        if race["mode"] == 6 and record["subtype"] == 9:
            # Upper bound of the pre-race choice, stage +0x18: 25 from the section header, MaxOvertake replaces it.
            row += (str(record["max_overtake"] or 25),)
        rows.append(row)
    return rows


def rival_rows(disc, model):
    """S rows: the car (J index) of each opponent of a scored STREET RACE or ONE ON ONE."""
    cars = opponent_cars(disc, model)
    return [("S", str(race["index"]), ",".join(str(car) for car in cars[race["index"]]))
            for race in model["races"]
            if race["mode"] in (3, 5) and race["chapter"] >= 0 and race["index"] in cars]


def car_progression_rows(car_sections, model):
    cars = [dict(section["kv"]) for section in car_sections if section["name"] == "CAR"]
    challenges = [race for race in model["races"]
                  if race["mode"] == 8 and race["file"] == "car_challenges.ini"]
    if not cars or not challenges:
        return []
    if len(cars) > CAR_LIST_LIMIT or len(model["races"]) > RACE_LIMIT:
        raise ValueError("car progression tables exceed profile capacity")

    # The challenge lookup walks the original block in race order. One car
    # can have several declarations and the first exact Ident match wins.
    challenge_slots = {}
    for race in challenges:
        ident = next((value for key, value in race["kv"] if key == "Car"), "")
        if not ident:
            raise ValueError("Car Challenge is missing its car identity")
        challenge_slots.setdefault(ident, race["index"])

    # Owner group order follows the first car with each exact Group key.
    groups = {}
    cars_seen = set()
    car_rows = []
    for car_index, car in enumerate(cars):
        ident, group, style = (car.get(key, "") for key in ("Ident", "Group", "Style"))
        if (not style or any(not value or len(value) >= 40 or clean(value) != value or "\0" in value
                             for value in (ident, group)) or ident in cars_seen):
            raise ValueError(f"missing, malformed or duplicate car identity at index {car_index}")
        cars_seen.add(ident)
        if group in groups:
            first, count, chapter = groups[group]
            if first + count != car_index:
                raise ValueError("cars in a progression group must be contiguous")
            groups[group] = first, count + 1, chapter
        else:
            chapter = -1 if style.startswith("FREE_") else -2
            if style.startswith("CHAPTER_"):
                match = re.fullmatch(r"CHAPTER_([0-9]+)", style)
                if not match or not 1 <= int(match[1]) <= min(25, len(model["chapters"])):
                    raise ValueError("car group refers to an invalid chapter")
                chapter = int(match[1]) - 1
            groups[group] = car_index, 1, chapter
        if len(style) >= 40 or clean(style) != style or "\0" in style:
            raise ValueError(f"malformed car style at index {car_index}")
        row = ("J", str(car_index), ident, str(challenge_slots.get(ident, -1)), style)
        if "Scale" in car:   # the car's score weight (kudos_inputs.h)
            row += (repr(float(car["Scale"])),)
        car_rows.append(row)
    if len(groups) > CAR_GROUP_LIMIT:
        raise ValueError("car progression groups exceed profile capacity")

    group_rows = [("U", str(index), group, str(chapter), str(first), str(count))
                  for index, (group, (first, count, chapter)) in enumerate(groups.items())]
    return group_rows + car_rows


def trial_rows(races, routes, locations, extra, front):
    """Offline pages under Internet. Keep the original route, area and event orders distinct."""
    if not routes:
        return []
    areas = [dict(s["kv"])["Ident"] for s in locations if s["name"] == "AREA"]
    cities = [dict(s["kv"])["Ident"] for s in locations if s["name"] == "CITY"]
    if (len(set(areas)) != len(areas) or not 1 <= len(areas) <= 16 or len(cities) != 3 or
            any(not re.fullmatch("[A-Z]{1,15}", area) for area in areas) or
            any(r["Area"] not in areas or not r["Ident"].startswith(r["Area"] + " ") for r in routes)):
        raise ValueError("trial area table disagrees with the route list")
    rows = [("V", "TrialAreas", ",".join(areas))]
    # 0x8c0b1d18 resolves each city by name, not by the order in EXTRAS.INI.
    for i, city in enumerate(cities):
        matches = [r for r in races if r["mode"] == 2 and dict(r["kv"]).get("Name") == city + " Opel Challenge"]
        if len(matches) != 1 or matches[0]["chapter"] != -1 or len(matches[0]["circuits"]) != 1:
            raise ValueError("missing or ambiguous Speed Challenge for " + city)
        rows.append(("V", "SpeedEvent%d" % i, str(matches[0]["index"])))
    # 0x8c0b2128 uses these two numbered definitions, even when DreamOn itself is off.
    cfg = {k: v for s in extra if s["name"] == "GAME VARS" for k, v in s["kv"]}
    cfg.update(front)
    for key in ("DreamOnCar", "DreamOnCarColour", "DreamOnNumberplate"):
        for suffix in ("1", "2"):
            value = cfg[key + suffix]
            if not value or clean(value) != value:
                raise ValueError("invalid " + key + suffix)
            rows.append(("V", key + suffix, value))
    return rows


def event_row(r):
    """Keep save slot identity separate from the lap count and target used in play."""
    kv = dict(r["kv"])   # a repeated Time replaces the one before (parser 0x8c016bac)
    # Field 5 stays the first Laps=: the save catalog id hashes it, so changing it would set every
    # profile aside. The laps raced are per circuit (a repeated Laps= replaces the one before) in field 9.
    laps = int(next((v for k, v in r["kv"] if k == "Laps"), "0") or 0)
    scanned = None
    try:
        tms = time_ms(kv["Time"]) if "Time" in kv else -1
    except ValueError:
        # Keep the old missing value for the save catalog. The packet reader and
        # the original's type 6 scanner also accept a partial time (e.g. 1.OO).
        tms = -1
        actual = time_ms_scan(kv["Time"])
        if actual > 0:
            scanned = actual
    th = "-" if r.get("threshold") is None else repr(r["threshold"])
    row = ("E", str(r["index"]), str(r["chapter"]), str(r["mode"]), th, str(laps), str(tms),
           ",".join(r["circuits"]))
    circuit_laps = []
    for key, value in r["kv"]:
        if key.lower() == "circuit":
            circuit_laps.append(0)
        elif key.lower() == "laps" and circuit_laps:
            circuit_laps[-1] = int(value)
    if scanned or len(r["circuits"]) > 1 or (len(circuit_laps) == 1 and circuit_laps[0] != laps):
        row += (",".join(str(count) for count in circuit_laps),)
    if scanned:
        row += (str(scanned),)
    return row


def build_records(disc, lang="en", root_circuit=None, installed=(), circuit_packs=None,
                  packed_car=None, packed_car_id=None, packed_paint_slot=None, packed_render_model=None,
                  packed_vehicle_label=None, *, catalog=None):
    if lang not in LANG_IDS:
        raise ValueError("language must be one of %s (Japanese needs a glyph renderer)" % ", ".join(LANG_IDS))
    binary = disc.msr()
    recs = []
    if packed_car:
        recs.append(("V", "PackedCar", clean(packed_car)))
    if packed_vehicle_label:
        recs.append(("V", "PackedVehicleLabel", clean(packed_vehicle_label)))
    if packed_car_id:
        recs.append(("V", "PackedCarId", clean(packed_car_id)))
    if packed_paint_slot is not None:
        recs.append(("V", "PackedPaintSlot", packed_paint_slot))
    if packed_render_model is not None:
        recs.append(("V", "PackedRenderModel", packed_render_model))
    fe = {s["name"]: s for s in fd.parse_ini(disc.read("FRONTEND.INI").decode("latin1"))}
    gv = dict(fe["GAME VARS"]["kv"])
    for k in GAME_VAR_KEYS:
        if k in gv:
            recs.append(("V", k, clean(gv[k])))
    extra_sections = fd.parse_ini(disc.read("EXTRAS.INI").decode("latin1"))
    ex = {}
    for s in extra_sections:
        for k, v in s["kv"]:
            if k in EXTRA_KEYS and k not in ex:
                ex[k] = v
    for k in EXTRA_KEYS:
        if k in ex:
            recs.append(("V", k, clean(ex[k])))
    # HomeCity: [GAME VARS] of EXTRAS.INI, which FRONTEND.INI (loaded after it) may override.
    home = home_city(gv, extra_sections)
    if home:
        recs.append(("V", "HomeTimeZone", str(home_time_zone(home))))
        recs.append(("V", "HomeCity", clean(home)))
    labels, problems = read_labels(binary)
    if problems:
        raise RuntimeError("label table check failed:\n  " + "\n  ".join(problems))
    for lid, text in labels:
        recs.append(("L", lid, clean(text)))
    for name, mode in fd.mode_table(binary):
        if mode >= 0:
            recs.append(("M", str(mode), clean(name)))
    _, texts = fd.text_table(binary)
    code = LANG_IDS[lang]
    for r in texts:
        s = r["en"]
        if code is not None and code in r["tr"]:
            s = fd.decode_text(binary, r["tr"][code], code)
        recs.append(("T", "%08x" % r["addr"], clean(s)))
    car_sections = fd.parse_ini(disc.read("CARS.INI").decode("latin1"))
    for section in car_sections:
        if section["name"] != "GENERAL CAR":
            continue
        general = dict(section["kv"])
        for key in ("BaseTime", "FastestTime"):
            if key in general:
                recs.append(("V", "GeneralCar" + key, clean(general[key])))
        break
    model = fd.build_model(disc)
    for c in model["chapters"]:
        recs.append(("C", str(c["index"]), repr(c["cum_base"]), str(c["races"][0] if c["races"] else 0),
                     str(len(c["races"])), clean(c["name"] or "")))
    recs.extend(event_row(r) for r in model["races"])
    recs.extend(rule_rows(model))
    recs.extend(car_progression_rows(car_sections, model))
    recs.extend(rival_rows(disc, model))
    routes = route_definitions(disc)
    locations = fd.parse_ini(disc.read("LOCATIONS.INI").decode("latin1")) if routes else []
    zones = area_zones(locations)[0] if routes else None
    recs.extend(trial_rows(model["races"], routes, locations, extra_sections, gv))
    route_rows, attack_slots = route_save_rows(routes, model["races"], extra_sections, zones)
    recs.extend(route_rows)
    recs.extend(bonus_rows(extra_sections, car_sections))
    recs.extend(open_rows(extra_sections))
    recs.extend(cheat_rows(binary))
    inst = set(installed)
    if catalog is None:
        raise ValueError("A route catalogue is required")
    for k in catalog:
        flags = 0
        if root_circuit and k["circuit"] == root_circuit:
            flags |= 4
        if k["circuit"] in inst or (circuit_packs and
                                    pack_read(circuit_packs, pack_dir(k["circuit"]) + "manifest.txt") is not None):
            flags |= 8
        row = ("K", k["circuit"], clean(k["name"]), k["status"], str(flags), pack_dir(k["circuit"]))
        if k["circuit"] in attack_slots:
            row += tuple(str(slot) for slot in attack_slots[k["circuit"]])
        recs.append(row)
    for s in fd.parse_ini(disc.read("DEMOS.INI").decode("latin1")):
        if s["name"] == "DEMO":
            kv = dict(s["kv"])
            recs.append(("D", clean(kv.get("Name", "")), clean(kv.get("Circuit", "")), kv.get("Timeout", "90")))
    return recs


def serialise(recs):
    lines = ["MSRFE1", "# Generated from the owner's own FRONTEND data and MSR.BIN; keep local, do not redistribute."]
    lines += ["\t".join(r) for r in recs]
    lines.append("END\t%d" % len(recs))
    return ("\n".join(lines) + "\n").encode("latin1", "replace")


def pack_read(root, rel):
    path = Path(root) / rel
    return path.read_bytes() if path.is_file() else None


def vehicle_manifest(root, rel, circuit):
    data = pack_read(root, rel)
    if data is None:
        raise ValueError(f"{Path(root) / rel} is missing")
    path = Path(root) / rel
    rows = data.decode("utf-8").splitlines()
    result = []
    for key, pattern in (
        ("circuit_id", re.escape(circuit)),
        ("vehicle_id", r"[A-Z0-9_]{1,31}"),
        ("vehicle_paint_slot", r"[0-9]{1,3}"),
        ("vehicle_render_model", r"[A-Z0-9_]{1,31}\.(?:NRM|HRD|SFT)_(?:FEC|CTH|RAC)"),
    ):
        values = [row.partition("=")[2] for row in rows if row.startswith(f"{key}=")]
        if len(values) != 1 or not re.fullmatch(pattern, values[0]):
            raise ValueError(f"{path} has an invalid {key}")
        result.append(values[0])
    return result[1:]
