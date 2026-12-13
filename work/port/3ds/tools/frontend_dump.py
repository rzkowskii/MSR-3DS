"""Read the English and regional front-end tables from a local disc."""
import os
import struct

LOAD_BASE = 0x8C010000

# ----------------------------------------------------------------------------- Pak

def unpak(data):
    """LZ77 'Pak\\x1b' decoder, transcribed from MSR.BIN 0x8c097000/8c097054."""
    if data[:4] != b"Pak\x1b":
        raise ValueError("no Pak magic")
    size = data[4] | (data[5] << 8) | (data[6] << 16)
    pos, out = 8, bytearray()
    flags = nflag = remaining = shift = mask = dist = 0
    n = len(data)
    while len(out) < size:
        if remaining == 0 and nflag == 0:
            flags = int.from_bytes(data[pos:pos + 4], "big")
            pos += 4
            k = flags & 3
            shift, mask = 14 - k, 0x3FFF >> k
        if flags & 0x80000000:
            if remaining == 0:
                w = (data[pos] << 8) | data[pos + 1]
                pos += 2
                remaining = (w >> shift) + 3
                dist = (w & mask) + 1
            src = len(out) - dist
            if src < 0:
                raise ValueError("match before start")
            out.append(out[src])
            remaining -= 1
        else:
            out.append(data[pos])
            pos += 1
        if remaining == 0:
            nflag += 1
            flags = (flags << 1) & 0xFFFFFFFF
            if nflag == 30:
                nflag = 0
    return bytes(out), pos


class Disc:
    def __init__(self, root):
        self.root = root
        self.fe = os.path.join(root, "FRONTEND")
        self._cache = {}

    def frontend_names(self):
        return sorted(os.listdir(self.fe))

    def read(self, name):
        if name not in self._cache:
            raw = open(os.path.join(self.fe, name), "rb").read()
            if raw[:4] == b"Pak\x1b":
                out, used = unpak(raw)
                if used != len(raw) and any(raw[used:]):
                    raise ValueError("%s: unused non-zero input after Pak stream" % name)
                self._cache[name] = out
            else:
                self._cache[name] = raw
        return self._cache[name]

    def msr(self):
        if "MSR.BIN" not in self._cache:
            self._cache["MSR.BIN"] = open(os.path.join(self.root, "MSR.BIN"), "rb").read()
        return self._cache["MSR.BIN"]


# ------------------------------------------------------------------------- MSR.BIN

def cstr(binary, addr, enc="latin1"):
    o = addr - LOAD_BASE
    if not 0 <= o < len(binary):
        return None
    e = binary.index(b"\0", o)
    return binary[o:e].decode(enc, "replace")


def u32(binary, addr):
    return struct.unpack_from("<I", binary, addr - LOAD_BASE)[0]


# Game-mode table at 0x8c109e48: {char *section, int mode} (mode -1 = not a race section)
def mode_table(binary):
    rows, a = [], 0x8C109E48
    while True:
        p, m = struct.unpack_from("<Ii", binary, a - LOAD_BASE)
        if p == 0:
            return rows
        rows.append((cstr(binary, p), m))
        a += 8


MODE_NAMES = {0: "HOTLAP", 1: "TIMED RUN", 2: "TIMEATTACK", 3: "ONE ON ONE", 4: "HEAD TO HEAD",
              5: "STREET RACE", 6: "CHALLENGE", 7: "CHAMPIONSHIP", 8: "CAR CHALLENGE"}


# --------------------------------------------------------------------------- INI

def parse_ini(text):
    """Sections in file order; keys keep duplicates and order. ';' starts a comment."""
    secs, cur = [], None
    for line in text.replace("\r", "").split("\n"):
        line = line.split(";", 1)[0].strip()
        if not line:
            continue
        if line.startswith("[") and line.endswith("]"):
            cur = {"name": line[1:-1].strip(), "kv": []}
            secs.append(cur)
        elif "=" in line and cur is not None:
            k, v = line.split("=", 1)
            cur["kv"].append((k.strip(), v.strip().strip('"')))
    return secs


def f32(x):
    return struct.unpack("<f", struct.pack("<f", x))[0]


LOAD_ORDER = (["cars.ini", "manufacturer.ini", "opponents.ini", "locations.ini", "demos.ini"] +
              ["chapter%02d.ini" % i for i in range(1, 25)] +
              ["final_chapter.ini", "extras.ini", "frontend.ini", "car_challenges.ini"])
# FUN_8c014270 loop: iVar3=1; do { chapter(i), chapter(i+1), chapter(i+2); i+=3 } while (i < 0x19)
# => CHAPTER01..24 only. CHAPTER25.INI is never opened by the executable.


def build_model(disc):
    binary = disc.msr()
    modes = {n: m for n, m in mode_table(binary) if m >= 0}
    chapters, races = [], []
    base_cum = 0.0
    for fname in LOAD_ORDER:
        secs = parse_ini(disc.read(fname.upper()).decode("latin1"))
        ch = None
        for s in secs:
            if s["name"] == "CHAPTER":
                ch = {"index": len(chapters), "file": fname, "name": None, "base_kudos": 0.0,
                      "ai_scale": None, "kudos": [], "first_race": len(races), "races": []}
                for k, v in s["kv"]:
                    kl = k.lower()
                    if kl == "name":
                        ch["name"] = v
                    elif kl == "aiperformancescale":
                        ch["ai_scale"] = float(v)
                    elif kl == "basekudos":
                        ch["base_kudos"] = float(v)
                    elif kl == "kudos":
                        ch["kudos"].append(float(v))
                # 0x8c017b0e..: chapter[n].base = BaseKudos (+ chapter[n-1].base when n > 0)
                prev = chapters[-1]["cum_base"] if chapters else 0.0
                ch["cum_base"] = f32(ch["base_kudos"] + prev) if chapters else f32(ch["base_kudos"])
                chapters.append(ch)
            elif s["name"] in modes:
                ev = {"index": len(races), "chapter": ch["index"] if ch and fname.startswith(("chapter", "final")) else -1,
                      "file": fname, "section": s["name"], "mode": modes[s["name"]], "kv": s["kv"]}
                circuits = [v for k, v in s["kv"] if k.lower() == "circuit"]
                ev["circuits"] = circuits
                ev["opponents"] = [v for k, v in s["kv"] if k.lower() == "opponent"]
                races.append(ev)
                if ev["chapter"] >= 0:
                    ch["races"].append(ev["index"])
                    slot = len(ch["races"]) - 1
                    # every 'Kudos' line i belongs to the i-th event of the chapter (0x8c017b78..)
                    ev["kudos_line"] = ch["kudos"][slot] if slot < len(ch["kudos"]) else None
                    ev["threshold"] = (f32(ch["cum_base"] + ev["kudos_line"])
                                       if ev["kudos_line"] is not None else None)
    return {"chapters": chapters, "races": races, "modes": modes}


# -------------------------------------------------------------------- unlock mirror

JOKER_DEFAULT_EVERY, JOKER_DEFAULT_MAX = 500.0, 5   # boot defaults 0x8c1ac31c / 0x8c1ac318; EXTRAS.INI overrides


def unlock_state(model, kudos, joker_every=1000.0, joker_max=5, initial_jokers=0):
    """Mirror of FUN_8c0194ac for a fresh profile at total `kudos` (floats are f32).
    Race flag byte0 becomes 1 when kudos >= threshold and mode != CAR CHALLENGE(8);
    chapter flag becomes 1 when kudos >= cumulative base (last chapter only if the
    player's current chapter is nChapters-2). Jokers: +1 per `joker_every` up to max."""
    k = f32(kudos)
    races = []
    for r in model["races"]:
        t = r.get("threshold")
        races.append(bool(t is not None and r["mode"] != 8 and not (k < t)))
    chap_flags, hi = [], -1
    for c in model["chapters"]:
        ok = not (k < c["cum_base"])
        chap_flags.append(ok)
        if ok:
            hi = c["index"]
    jokers, nxt = initial_jokers, f32(joker_every)
    while nxt < k and jokers < joker_max:
        nxt = f32(nxt + joker_every)
        jokers += 1
    return {"races_available": races, "chapters_reached": chap_flags, "highest_chapter": hi,
            "jokers": jokers, "next_joker_at": nxt}


# ----------------------------------------------------------------------- text table

TEXT_TABLE_PTRS = 0x8C116E1C     # null-terminated array of record pointers
LANG_NAMES_ADDR = 0x8C116E00     # 7 name pointers: Japanese English German French Spanish Italian American
LANG_CODES = {0: "ja", 2: "de", 3: "fr", 4: "es", 5: "it", 6: "us"}   # 1 = en is word 0
RECORD_BYTES = 0x34


def text_table(binary):
    langs = [cstr(binary, u32(binary, LANG_NAMES_ADDR + 4 * i)) for i in range(7)]
    recs, a = [], TEXT_TABLE_PTRS
    while True:
        p = u32(binary, a)
        if p == 0:
            break
        a += 4
        w = struct.unpack_from("<13i", binary, p - LOAD_BASE)
        rec = {"addr": p, "en": cstr(binary, w[0] & 0xFFFFFFFF), "tr": {}}
        for i in range(1, 13, 2):
            code, ptr = w[i], w[i + 1] & 0xFFFFFFFF
            if code == -1:
                break
            rec["tr"][code] = ptr
        recs.append(rec)
    return langs, recs


def decode_text(binary, ptr, code):
    enc = "cp932" if code == 0 else "latin1"
    return cstr(binary, ptr, enc)


# ------------------------------------------------------------------------- PAK files

def chunks(data):
    p, out = 0, []
    while p < len(data):
        tag = data[p:p + 4].decode("latin1")
        size = struct.unpack_from("<I", data, p + 4)[0]
        out.append({"tag": tag, "offset": p + 8, "size": size,
                    "count": struct.unpack_from("<I", data, p + 8)[0] if size >= 4 else None})
        p += 8 + size
        if tag == "STOP":
            break
    return out


def pak_info(data):
    ch = chunks(data)
    info = {"chunks": ch}
    by = {c["tag"]: c for c in ch}
    # TPAG: count, then {u32 format, u32 w, u32 h, w*h*2 bytes}
    t = by["TPAG"]
    pages, p = [], t["offset"] + 4
    for _ in range(t["count"]):
        fmt, w, h = struct.unpack_from("<III", data, p)
        pages.append({"format": fmt, "w": w, "h": h, "offset": p + 12})
        p += 12 + w * h * 2
    info["pages"] = pages
    info["tpag_exact"] = (p == t["offset"] + t["size"])
    # SPRS: count, then 14-byte records {u8 x,y,w-1,h-1; u16 junk; u8 w-1; u8 junk; u8 h-1; u8 junk; u16 page; u16 junk}
    s = by["SPRS"]
    spr = []
    for i in range(s["count"]):
        r = data[s["offset"] + 4 + 14 * i: s["offset"] + 4 + 14 * (i + 1)]
        x, y, w1, h1 = r[0], r[1], r[2], r[3]
        page = struct.unpack_from("<H", r, 10)[0]
        # bytes 2/3 saturate to 255 for whole-page sprites; bytes 6/8 always hold the real size-1
        spr.append({"page": page, "x": x, "y": y, "w": r[6] + 1, "h": r[8] + 1,
                    "w_raw": w1 + 1, "h_raw": h1 + 1})
    info["sprites"] = spr
    info["sprs_exact"] = (4 + 14 * s["count"] == s["size"])
    # FONT: count then opaque (see doc)
    info["font_count"] = by["FONT"]["count"]
    m = by.get("MEMI")
    if m and m["count"]:
        # MEMI: count, then count x {u32 w, u32 h}, then the count pixel blocks (w*h*2 bytes each)
        q = m["offset"] + 4
        items = [struct.unpack_from("<II", data, q + 8 * i) for i in range(m["count"])]
        q += 8 * m["count"]
        for w, h in items:
            q += w * h * 2
        info["memi"] = items
        info["memi_exact"] = (q == m["offset"] + m["size"])
    pics = by.get("PICS")
    if pics and pics["count"]:
        names = []
        for i in range(pics["count"]):
            raw = data[pics["offset"] + 8 + 36 * i: pics["offset"] + 8 + 36 * i + 16]
            names.append(raw.split(b"\0")[0].decode("latin1"))
        info["pics"] = names
        info["pics_exact"] = (8 + 36 * pics["count"] == pics["size"])
    return info


# --------------------------------------------------------------------------- SAVE
