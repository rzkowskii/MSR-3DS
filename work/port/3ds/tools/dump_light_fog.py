#!/usr/bin/env python3
"""Extract MSR's race fog / light profiles from the owner's MSR.BIN and LOCATIONS.INI.

The keyframes are not a data table on the disc: they are stored by straight-line code
(0x8c045408 and 0x8c012bd2). This script interprets exactly those two routines from the
owner's executable with a tiny SH-4 subset (any other opcode is an error), so no game
value is written into this file.

The load profiles (0x8c012bd2) are only what the race holds before its first tick;
in a running race the profile is FOGSETUP (day blend or night) plus RAINDROPS weather.

The output is game data: keep it private, never commit it.

  dump_light_fog.py MSR.BIN LOCATIONS.INI --out light_fog.json
  dump_light_fog.py MSR.BIN LOCATIONS.INI --pack <pack root>/fog_race.bin
  dump_light_fog.py MSR.BIN LOCATIONS.INI --msrfog scene.fog --area STJAMES \
        --date 6-21 --time 12:00:00 [--rain N] [--fog N]
"""
import argparse
import hashlib
import json
import struct
import sys
from pathlib import Path

BASE = 0x8C010000
MSR_SHA256 = "7780f031bc7124dd68e2b411daf5e6fb636589ab4ea9b36427531d95517d9888"
GAME = 0x8C186044            # game-state base used by the original
CITY_RECORDS = 0x8C1987A0    # 0x54 bytes each
AREA_RECORDS = 0x8C19889C    # 0xb4 bytes each, +0x14 FogColour
KEYS = 0x8C4B1980            # 7 keyframes, 0x34 bytes
STATE = 0x8C4B1AEC           # live profile, 0x30 bytes
KEY_COPY = 0x8C528964
NIGHT_KEY = 0x8C528AD4
STOP = 0xFFFFFFF0


class Machine:
    def __init__(self, image):
        self.image = image
        self.mem = {}

    def load(self, address, size):
        out = 0
        for i in range(size):
            a = address + i
            if a in self.mem:
                b = self.mem[a]
            elif BASE <= a < BASE + len(self.image):
                b = self.image[a - BASE]
            else:
                b = 0
            out |= b << (8 * i)
        return out

    def store(self, address, value, size=4):
        for i in range(size):
            self.mem[address + i] = (value >> (8 * i)) & 0xFF

    def run(self, entry, skip=()):
        """Run until rts to the caller. `skip` lists bsr targets treated as no-ops."""
        r = [0] * 16
        fr = [0] * 16
        r[15] = 0x8CFF0000
        pr, macl, t, pc, delayed = STOP, 0, 0, entry, None
        for _ in range(5000):
            if pc == STOP:
                return
            w = self.load(pc, 2)
            n, m, low = (w >> 8) & 15, (w >> 4) & 15, w & 15
            imm = w & 0xFF
            simm = imm - 256 if imm & 0x80 else imm
            target = None          # branch with a delay slot
            jump = None            # branch without one
            top = w >> 12
            if w == 0x0009:
                pass
            elif w == 0x000B:
                target = pr
            elif top == 0xD:
                r[n] = self.load((pc & ~3) + 4 + imm * 4, 4)
            elif top == 0x9:
                v = self.load(pc + 4 + imm * 2, 2)
                r[n] = (v - 0x10000 if v & 0x8000 else v) & 0xFFFFFFFF
            elif w >> 8 == 0xC7:
                r[0] = (pc & ~3) + 4 + imm * 4
            elif top == 0xE:
                r[n] = simm & 0xFFFFFFFF
            elif top == 0x7:
                r[n] = (r[n] + simm) & 0xFFFFFFFF
            elif top == 0x6 and low == 3:
                r[n] = r[m]
            elif top == 0x6 and low == 2:
                r[n] = self.load(r[m], 4)
            elif top == 0x6 and low == 6:      # mov.l @Rm+,Rn
                r[n] = self.load(r[m], 4)
                r[m] = (r[m] + 4) & 0xFFFFFFFF
            elif top == 0x6 and low == 0xB:    # neg
                r[n] = (-r[m]) & 0xFFFFFFFF
            elif top == 0x5:
                r[n] = self.load(r[m] + low * 4, 4)
            elif top == 0x1:
                self.store(r[n] + low * 4, r[m])
            elif top == 0x2 and low == 2:
                self.store(r[n], r[m])
            elif top == 0x2 and low == 0:
                self.store(r[n], r[m], 1)
            elif top == 0x2 and low == 6:
                r[n] -= 4
                self.store(r[n], r[m])
            elif top == 0x2 and low == 8:
                t = int((r[n] & r[m]) == 0)
            elif top == 0x0 and low == 0xE:
                r[n] = self.load((r[0] + r[m]) & 0xFFFFFFFF, 4)
            elif top == 0x0 and low == 0xC:
                v = self.load((r[0] + r[m]) & 0xFFFFFFFF, 1)
                r[n] = (v - 256 if v & 0x80 else v) & 0xFFFFFFFF
            elif top == 0x0 and low == 7:      # mul.l
                macl = (r[n] * r[m]) & 0xFFFFFFFF
            elif w & 0xF0FF == 0x001A:         # sts macl,Rn
                r[n] = macl
            elif w & 0xF0FF == 0x4022:         # sts.l pr,@-Rn
                r[n] -= 4
                self.store(r[n], pr)
            elif w & 0xF0FF == 0x4026:         # lds.l @Rn+,pr
                pr = self.load(r[n], 4)
                r[n] += 4
            elif top == 0x3 and low == 0xC:
                r[n] = (r[n] + r[m]) & 0xFFFFFFFF
            elif top == 0x3 and low == 8:
                r[n] = (r[n] - r[m]) & 0xFFFFFFFF
            elif w & 0xF0FF == 0x4011:         # cmp/pz
                t = int(r[n] < 0x80000000)
            elif top == 0x3 and low == 7:      # cmp/gt (signed)
                s = lambda v: v - (1 << 32) if v & 0x80000000 else v
                t = int(s(r[n]) > s(r[m]))
            elif top == 0xF and low == 8:      # fmov.s @Rm,FRn
                fr[n] = self.load(r[m], 4)
            elif top == 0xF and low == 9:
                fr[n] = self.load(r[m], 4)
                r[m] += 4
            elif top == 0xF and low == 0xA:
                self.store(r[n], fr[m])
            elif top == 0xF and low == 0xB:
                r[n] -= 4
                self.store(r[n], fr[m])
            elif top == 0xF and low == 7:      # fmov.s FRm,@(R0,Rn)
                self.store((r[n] + r[0]) & 0xFFFFFFFF, fr[m])
            elif top == 0xF and low == 6:
                fr[n] = self.load((r[m] + r[0]) & 0xFFFFFFFF, 4)
            elif top == 0xF and low == 0xC:
                fr[n] = fr[m]
            elif w & 0xF0FF == 0xF08D:
                fr[n] = 0
            elif w & 0xF0FF == 0xF09D:
                fr[n] = 0x3F800000
            elif top in (0xA, 0xB):            # bra / bsr
                d = w & 0xFFF
                d = d - 0x1000 if d & 0x800 else d
                dest = pc + 4 + d * 2
                if top == 0xA:
                    target = dest
                elif dest not in skip:
                    raise ValueError("unexpected call to %08x at %08x" % (dest, pc))
                else:
                    target = pc + 4
            elif w >> 8 in (0x89, 0x8B, 0x8D, 0x8F):
                taken = bool(t) == (w >> 8 in (0x89, 0x8D))
                if taken:
                    if w >> 8 in (0x89, 0x8B):
                        jump = pc + 4 + simm * 2
                    else:
                        target = pc + 4 + simm * 2
            else:
                raise ValueError("unsupported opcode %04x at %08x" % (w, pc))
            if delayed is not None:
                pc, delayed = delayed, None
            elif target is not None:
                delayed, pc = target, pc + 2
            elif jump is not None:
                pc = jump
            else:
                pc += 2
        raise ValueError("instruction budget exceeded at %08x" % pc)


def f32(word):
    return struct.unpack("<f", struct.pack("<I", word))[0]


def profile(machine, address):
    """curve[10] = five (position, fog amount) knots; rgb = 0x00RRGGBB; density = FOG_DENSITY."""
    words = [machine.load(address + 4 * i, 4) for i in range(12)]
    return {"curve": [f32(v) for v in words[:10]], "curve_bits": ["%08x" % v for v in words[:10]],
            "rgb": words[10] & 0xFFFFFF, "argb_word": words[10], "density": words[11] & 0xFFFF}


def keyframes(image):
    machine = Machine(image)
    machine.run(0x8C045408, skip=(0x8C045FA4,))   # 0x8c045fa4 only writes key times
    keys = [profile(machine, KEYS + 0x34 * i) for i in range(7)]
    # +0x2c of each key is not read by the update; density comes from [0x8c528ad0].
    density = machine.load(0x8C528AD0, 4) & 0xFFFF
    for key in keys:
        key["density"] = density
    night = profile(machine, NIGHT_KEY)
    night["density"] = density
    return keys, night, machine


def load_profile(image, night, rain, fog, area_rgb):
    """0x8c012bd2: the profile the circuit loader installs before the first FOGSETUP tick."""
    machine = Machine(image)
    machine.store(GAME + 0x1DEEC, night)
    machine.store(GAME + 0x1DEF0, rain)
    machine.store(GAME + 0x1DEF4, fog)
    machine.store(GAME + 0x1DEE4, 0)
    machine.store(AREA_RECORDS + 0x14, area_rgb)
    machine.run(0x8C012BD2)
    out = profile(machine, STATE)
    # 0x8c1122f0 gets 1 - night, then 0 for daytime fog; 0x8c1123b4 gets the rain byte.
    out["flag_8c1122f0"] = machine.load(0x8C1122F0, 4) & 0xFFFFFFFF
    return out


def unpak(data):
    """Pak streams (MSR.BIN 0x8c097000/0x8c097054)."""
    if data[:4] != b"Pak\x1b":
        return data
    size = struct.unpack_from("<I", data, 4)[0]
    pos, out, nflag, remaining, flags, shift, mask, dist = 8, bytearray(), 0, 0, 0, 0, 0, 0
    while len(out) < size:
        if remaining == 0 and nflag == 0:
            flags = int.from_bytes(data[pos:pos + 4], "big")
            pos += 4
            shift, mask = 14 - (flags & 3), 0x3FFF >> (flags & 3)
        if flags & 0x80000000:
            if remaining == 0:
                w = data[pos] << 8 | data[pos + 1]
                pos += 2
                remaining, dist = (w >> shift) + 3, (w & mask) + 1
            if dist > len(out):
                raise ValueError("bad Pak match")
            out.append(out[-dist])
            remaining -= 1
        else:
            out.append(data[pos])
            pos += 1
        if remaining == 0:
            nflag, flags = (nflag + 1) % 30, (flags << 1) & 0xFFFFFFFF
    return bytes(out)


MONTHS = ("JANUARY", "FEBRUARY", "MARCH", "APRIL", "MAY", "JUNE", "JULY", "AUGUST",
          "SEPTEMBER", "OCTOBER", "NOVEMBER", "DECEMBER")


def locations(data):
    sections, current = [], None
    for line in unpak(data).decode("latin-1").splitlines():
        line = line.strip()
        if not line or line.startswith(";"):
            continue
        if line.startswith("["):
            current = {"_section": line.strip("[]")}
            sections.append(current)
        elif current is not None and "=" in line:
            key, value = line.split("=", 1)
            current[key.strip()] = value.strip().strip('"')
    cities, areas = [], []
    for s in sections:
        if s["_section"] == "CITY":
            # the INI reader stores these 1-based (JUNE 21 -> 172), seen in retail RAM
            day = lambda v: sum((31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31)
                                [:MONTHS.index(v.split()[0].upper())]) + int(v.split()[1])
            cities.append({"ident": s["Ident"], "gmt": int(s["GMT"]),
                           "longest": {"date": s["LongestDay"], "day_of_year": day(s["LongestDay"]),
                                       "dawn": float(s["LongestDawn"]), "dusk": float(s["LongestDusk"])},
                           "shortest": {"date": s["ShortestDay"], "day_of_year": day(s["ShortestDay"]),
                                        "dawn": float(s["ShortestDawn"]), "dusk": float(s["ShortestDusk"])}})
        elif s["_section"] == "AREA":
            rgb = [int(v) for v in s["FogColour"].split()]   # "%d %d %d" at 0x8c0168cc type 3
            areas.append({"ident": s["Ident"], "city": s["City"],
                          "fog_colour": rgb[0] << 16 | rgb[1] << 8 | rgb[2],
                          "ingame_draw_distance": float(s["IngameDrawDistance"]),
                          "presentation_draw_distance": float(s["PresentationDrawDistance"])})
    if len(cities) != 3 or len(areas) != 9:
        raise ValueError("expected 3 cities and 9 areas")
    return cities, areas


# --- the arithmetic of 0x8c045fa4 / 0x8c04597e (same as proto/source/citytime.c) ----

def seconds(hhmm):
    value = struct.unpack("<f", struct.pack("<f", hhmm))[0]
    hours = int(value)
    return hours * 3600 + int(struct.unpack("<f", struct.pack("<f", (value - hours) * 100.0))[0]) * 60


def cdiv(a, b):
    q = abs(a) // abs(b)
    return -q if (a < 0) != (b < 0) else q


def key_times(city, month, day):
    doy = sum((31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31)[:month - 1]) + day - 1
    a, b = sorted((city["longest"], city["shortest"]), key=lambda r: r["day_of_year"])
    lo, hi = a["day_of_year"], b["day_of_year"]
    ad, ak, bd, bk = seconds(a["dawn"]), seconds(a["dusk"]), seconds(b["dawn"]), seconds(b["dusk"])
    if lo <= doy < hi:
        d, n = doy - lo, hi - lo - 1
        dawn, dusk = ad + cdiv((bd - ad) * d, n), ak + cdiv((bk - ak) * d, n)
    else:
        d, n = doy - hi, lo - hi + 364
        if d < 0:
            d += 365
        dawn, dusk = bd + cdiv((ad - bd) * d, n), bk + cdiv((ak - bk) * d, n)
    return [int((dusk - dawn) * f + dawn) for f in (0, 0.0625, 0.25, 0.5, 0.75, 0.9375, 1)]


def blend(keys, times, now):
    """0x8c04597e interpolating path (night flag clear)."""
    clamped = min(max(now - times[0], 0), times[6] - times[0]) + times[0]
    seg = max(i for i in range(6) if times[i] <= clamped <= times[i + 1])
    dt, dn = clamped - times[seg], times[seg + 1] - times[seg]
    single = lambda v: struct.unpack("<f", struct.pack("<f", v))[0]
    a, b = keys[seg], keys[seg + 1]
    curve = [single(single(single(single(y - x) * dt) / dn) + x)
             for x, y in zip(a["curve"], b["curve"])]
    rgb = 0
    for shift in (16, 8, 0):
        x, y = a["rgb"] >> shift & 255, b["rgb"] >> shift & 255
        rgb |= (x + cdiv((y - x) * dt, dn)) << shift
    return {"curve": curve, "rgb": rgb, "density": a["density"]}


def weather_tables(image):
    """RAINDROPS (race task 34): targets 0x8c1123b8 (rain) / 0x8c1123e8 (fog) and the two
    blend factors its init 0x8c04c378 stores at 0x8c52af80/84."""
    word = lambda a: struct.unpack_from("<I", image, a - BASE)[0]
    target = lambda a: {"curve": [f32(word(a + 4 * i)) for i in range(10)], "rgb": word(a + 40)}
    return {"rain": dict(target(0x8C1123B8), levels=5, blend=f32(word(0x8C04C40C))),
            "fog": dict(target(0x8C1123E8), levels=2, blend=f32(word(0x8C04C410)))}


def apply_weather(base, tables, rain, fog):
    """0x8c04c7bc: rain first, then fog, over the profile FOGSETUP wrote this tick."""
    single = lambda v: struct.unpack("<f", struct.pack("<f", v))[0]
    out = dict(base, curve=list(base["curve"]))
    for level, table in ((rain, tables["rain"]), (fog, tables["fog"])):
        if not level:
            continue
        k, f = single(level / table["levels"]), table["blend"]
        goal = [single(k * v) for v in table["curve"]]           # positions are scaled too
        out["curve"] = [single(single(f * single(g - c)) + c) for c, g in zip(out["curve"], goal)]
        rgb = 0
        for shift in (16, 8, 0):
            c, g = out["rgb"] >> shift & 255, table["rgb"] >> shift & 255
            rgb |= (int(single(single(f * (g - c)) + c)) & 255) << shift
        out["rgb"] = rgb
    return out


def msrfog(p, passes=3):
    """The packet proto/source/scene_fog.c loads. Near-clear count 2 is [0x8c10a904]."""
    return b"MSRFOG1\0" + struct.pack("<IHBB10f", p["rgb"], p["density"], 2, passes, *p["curve"])


def pack(data):
    """fog_race.bin for the pack root, read by proto/source/fog_race.c (game data: never commit)."""
    prof = lambda p: struct.pack("<10fI", *p["curve"], p["rgb"] & 0xFFFFFF)
    out = bytearray(b"MSRFOGR1")
    out += struct.pack("<HBB", data["day_keys"][0]["density"], data["near_clear_entries"], 0)
    for key in data["day_keys"]:
        out += prof(key)
    out += prof(data["night_profile"])
    for name in ("rain", "fog"):
        w = data["weather"][name]
        out += prof(w) + struct.pack("<If", w["levels"], w["blend"])
    idents = [c["ident"] for c in data["cities"]]
    for c in data["cities"]:
        a, b = c["longest"], c["shortest"]
        out += struct.pack("<iiffiff", c["gmt"], a["day_of_year"], a["dawn"], a["dusk"],
                           b["day_of_year"], b["dawn"], b["dusk"])
    for area in data["areas"]:
        name = area["ident"].encode("ascii")
        if len(name) > 11:
            raise ValueError("area name too long")
        out += struct.pack("<12sIf", name, idents.index(area["city"]), area["ingame_draw_distance"])
    if len(out) != 732:
        raise ValueError("fog_race.bin layout changed")
    return bytes(out)


def build(image, ini):
    if hashlib.sha256(image).hexdigest() != MSR_SHA256:
        raise ValueError("MSR.BIN is not the analysed executable (USA Rev A)")
    keys, night, _ = keyframes(image)
    cities, areas = locations(ini)
    weather = []
    for is_night in (0, 1):
        for rain, fog in ((0, 0), (1, 0), (0, 1)):
            for area in areas:
                p = load_profile(image, is_night, rain, fog, area["fog_colour"])
                if (rain or fog or is_night) and area is not areas[0]:
                    continue    # only the clear-day profile reads the area colour
                weather.append({"night": is_night, "rain": bool(rain), "fog": bool(fog),
                                "area": area["ident"] if not (rain or fog or is_night) else None,
                                "profile": p})
    return {"format": "msr-light-fog-1", "msr_sha256": MSR_SHA256,
            "key_fractions": [0, 0.0625, 0.25, 0.5, 0.75, 0.9375, 1],
            "day_keys": keys, "night_profile": night, "load_profiles": weather,
            "weather": weather_tables(image),
            "near_clear_entries": struct.unpack_from("<i", image, 0x8C10A904 - BASE)[0],
            "far_clip_per_draw_distance": 150.0, "near_clip": 0.1,
            "split_screen_distance_scale": struct.unpack_from("<f", image, 0x8C10A030 - BASE)[0],
            "cities": cities, "areas": areas}


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("msr_bin", type=Path)
    ap.add_argument("locations_ini", type=Path)
    ap.add_argument("--out", type=Path, help="write the JSON tables (private game data)")
    ap.add_argument("--msrfog", type=Path, help="write one MSRFOG1 packet")
    ap.add_argument("--pack", type=Path, help="write fog_race.bin for the pack root")
    ap.add_argument("--area", default="STJAMES")
    ap.add_argument("--date", default="6-21", help="city date month-day")
    ap.add_argument("--time", default="12:00:00", help="city time")
    ap.add_argument("--rain", type=int, default=0)
    ap.add_argument("--fog", type=int, default=0)
    args = ap.parse_args()
    image = args.msr_bin.read_bytes()
    data = build(image, args.locations_ini.read_bytes())
    if args.out:
        args.out.write_text(json.dumps(data, indent=1) + "\n")
    if args.pack:
        args.pack.write_bytes(pack(data))
    if args.msrfog:
        area = next(a for a in data["areas"] if a["ident"] == args.area)
        city = next(c for c in data["cities"] if c["ident"] == area["city"])
        month, day = (int(v) for v in args.date.split("-"))
        h, m, s = (int(v) for v in args.time.split(":"))
        times = key_times(city, month, day)
        now = h * 3600 + m * 60 + s
        is_night = int(now < times[0] or now > times[6])
        p = data["night_profile"] if is_night else blend(data["day_keys"], times, now)
        p = apply_weather(p, data["weather"], args.rain, args.fog)
        args.msrfog.write_bytes(msrfog(p))
        print("MSRFOG1 night=%d rgb=%06x density=%04x" % (is_night, p["rgb"], p["density"]))
    print("light/fog: 7 day keys, 1 night profile, %d load profiles, %d areas"
          % (len(data["load_profiles"]), len(data["areas"])), file=sys.stderr)


if __name__ == "__main__":
    main()
