"""Generate the runtime garage and challenge table."""
import re
import sys
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import frontend_dump as fd  # noqa: E402

FILE_NAME = "car_groups.txt"
MAGIC = "MSRCARS1"
CAR_KEYS = ("Model", "Name", "Ident", "Style", "Group", "Topless", "Hard", "Soft")
CAR_STR = 40            # proto/source/car_groups.h CAR_STR: strings are cut at 39 bytes, so refuse longer ones
CAR_LIST_MAX = 64
CAR_CHALLENGE_MODE = 8  # frontend_dump.MODE_NAMES[8]
TRAILER = re.compile(r"^;END cars=(\d+) challenges=(\d+) first=(\d+) crc=([0-9a-f]{8})$")


def _clean(value, what):
    if not value or len(value) >= CAR_STR or any(c in value for c in ";\r\n\t="):
        raise ValueError("%s: unusable value %r" % (what, value))
    value.encode("latin1")
    return value


COLOUR_MAX = 13         # proto/source/car_options.h CAO_COLOURS_MAX (CARS.INI colour table, 13 entries of 12 bytes)
PLATE_MAX = 8           # CAO_PLATE_MAX


def retail_cars(disc):
    """CARS.INI cars with the colour tables the game builds: [{'d': fields, 'colours': [(name, [7 numbers])]}], file order.
    A
    "Colour = 0" entry takes the same slot of the previous car when both share a Group, else it ends the list (0x8c015a60)."""
    import opponents_roster as R
    R.FRONT = Path(disc.root) / "FRONTEND"
    return R.load_ini()[0]


def colour_pairs(values):
    """The two words of a CARS.INI colour entry (R G B shift highlight shadow pivot): add_rosters.colour_words, the packing the
    opponent packets of the original use (add_rosters picks each roster car's colour by these words)."""
    import add_rosters
    return add_rosters.colour_words(values)


def _clean_plate(value, what):
    if not value or len(value) > PLATE_MAX:
        raise ValueError("%s: RegPlate %r is not 1..%d characters" % (what, value, PLATE_MAX))
    return _clean(value, what)


def build_text(disc, events=None):
    """The car_groups.txt text for the owner's disc (a fd.Disc).

    events: optional [(race index, mode)] of the frontend catalog being written (the E rows of frontend.msrfe), so the
    file is built from the very rows the catalog holds and the race model is not rebuilt."""
    cars = []
    for section in fd.parse_ini(disc.read("CARS.INI").decode("latin1")):
        if section["name"] != "CAR":
            continue
        kv = {}
        for key, value in section["kv"]:
            if key in CAR_KEYS:
                kv[key] = value               # last wins, as the string-key loader overwrites
        for key in CAR_KEYS:
            kv.setdefault(key, "0" if key in ("Topless", "Hard", "Soft") else "")
        for key in ("Model", "Name", "Ident", "Style", "Group"):
            _clean(kv[key], "CARS.INI car %d %s" % (len(cars), key))
        for key in ("Topless", "Hard", "Soft"):
            int(kv[key])
        cars.append(kv)
    retail = retail_cars(disc)
    if len(retail) != len(cars) or [c["d"].get("Ident") for c in retail] != [kv["Ident"] for kv in cars]:
        raise ValueError("CARS.INI: the colour loader and the frontend loader disagree on the car list")
    for kv, car in zip(cars, retail):
        what = "CARS.INI car %s" % kv["Ident"]
        kv["RegPlate"] = _clean_plate(car["d"].get("RegPlate", ""), what)
        if not 1 <= len(car["colours"]) <= COLOUR_MAX:
            raise ValueError("%s: %d colours" % (what, len(car["colours"])))
        kv["colours"] = []
        for name, values in car["colours"]:
            c0, c1 = colour_pairs(values)
            kv["colours"].append((_clean(name, what + " colour"), "%08x %08x" % (c0, c1)))
    if not cars or len(cars) > CAR_LIST_MAX:
        raise ValueError("CARS.INI: %d cars" % len(cars))
    challenges = []
    for section in fd.parse_ini(disc.read("CAR_CHALLENGES.INI").decode("latin1")):
        if section["name"] != "CAR CHALLENGE":
            continue
        names = [v for k, v in section["kv"] if k.lower() == "car"]
        if len(names) != 1:
            raise ValueError("CAR_CHALLENGES.INI block %d has %d Car= keys" % (len(challenges), len(names)))
        challenges.append(_clean(names[0], "CAR_CHALLENGES.INI block %d Car" % len(challenges)))
    # global race index of the block: the CAR CHALLENGE races are the consecutive mode-8 races of the loaded table
    if events is None:
        races = [r for r in fd.build_model(disc)["races"] if r["mode"] == CAR_CHALLENGE_MODE]
        files_ok = all(r["file"] == "car_challenges.ini" for r in races)
        indices = [r["index"] for r in races]
    else:
        indices = [i for i, mode in events if mode == CAR_CHALLENGE_MODE]
        races, files_ok = indices, True
    if (len(races) != len(challenges) or not races or
            indices != list(range(indices[0], indices[0] + len(indices))) or not files_ok):
        raise ValueError("the CAR CHALLENGE races of the race table do not match CAR_CHALLENGES.INI "
                         "(%d races, %d blocks)" % (len(races), len(challenges)))
    first = indices[0]
    lines = [MAGIC, "; Generated from the owner's own CARS.INI / CAR_CHALLENGES.INI; keep local, do not redistribute.",
             "FirstCarChallengeRace = %d" % first]
    for kv in cars:
        lines.append("[CAR]")
        lines.extend("%s = %s" % (key, kv[key]) for key in CAR_KEYS)
        lines.append("RegPlate = %s" % kv["RegPlate"])
        for name, words in kv["colours"]:
            lines += ["Colour = %s" % name, "ColourWords = %s" % words]
    for ident in challenges:
        lines.append("[CAR CHALLENGE]")
        lines.append("Car = %s" % ident)
    body = ("\n".join(lines) + "\n").encode("latin1")
    return body + (";END cars=%d challenges=%d first=%d crc=%08x\n" %
                   (len(cars), len(challenges), first, zlib.crc32(body))).encode("latin1")
