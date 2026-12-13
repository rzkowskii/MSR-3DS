"""Extract the art used by the front-end screens."""
import glob
import hashlib
import os
import struct
import sys
import zlib

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import frontend_bg_pack as bgpack  # noqa: E402
import frontend_dump as fd  # noqa: E402

EXE_SHA256 = "7780f031bc7124dd68e2b411daf5e6fb636589ab4ea9b36427531d95517d9888"
BASE = fd.LOAD_BASE
# PAK page format -> PICA format number used in TEXF. Loader FUN_8c08660a / FUN_8c0d3f70.
PAGE_FORMAT = {0: 3, 1: 4, 2: 2, 3: 3}          # RGB565, ARGB1555, ARGB4444, RGB565
BACKDROP_SPRITE, WORDMARK_SPRITE, SLOTS = 110, 70, 6
# Identified by looking at the decoded sprites and the lane 1.4 captures.
ICONS = (("up", 58), ("down", 59), ("left", 60), ("right", 61), ("a", 62), ("b", 63), ("x", 64),
         ("y", 65), ("clockdial", 77))
# Mode records at 0x8c1a2970, stride 0x18: +0x0c short art, +0x10 title art (tail of FUN_8c0145e4,
# read from the decompilation; ids are the game-mode ids of frontend_dump.MODE_NAMES).
MODE_ART = {0: (49, 40), 1: (47, 38), 2: (52, 43), 3: (48, 39), 4: (49, 40), 5: (51, 42),
            6: (50, 41), 7: (53, 44), 8: (49, 45)}


class Fail(Exception):
    pass


def need(cond, msg):
    if not cond:
        raise Fail(msg)


# ------------------------------------------------------------------------- loader tables

def badge_tables(exe):
    """Follow FUN_8c0145e4: strcmp(ident, name), then store the slot word for that name.

    The slot words are filled by FUN_8c054d98(1): word 0x8c536950+2k holds sprite 5+k,
    word 0x8c5369de+2k holds MEMI bitmap k (checked by running it, see the evidence note)."""
    reg, stack = [None] * 16, {}
    name = None
    badge, word, car = {}, {}, {}

    def h16(a):
        return struct.unpack_from("<H", exe, a - BASE)[0]

    def step(a):
        i = h16(a)
        n, m = (i >> 8) & 15, (i >> 4) & 15
        if i >> 12 == 0xD:                                   # mov.l @(disp,pc),Rn
            v = fd.u32(exe, (a & ~3) + 4 + (i & 255) * 4)
            reg[n] = v
            if 0x8C536950 <= v < 0x8C536992:
                k = (v - 0x8C536950) // 2 + 5
                (badge if k <= 21 else word).setdefault(name, k)
            elif 0x8C5369DE <= v < 0x8C536A50:
                car.setdefault(name, (v - 0x8C5369DE) // 2)
        elif i & 0xF00F == 0x6003:                           # mov Rm,Rn
            reg[n] = reg[m]
        elif i >> 12 == 1 and n == 15:                       # mov.l Rm,@(d,r15)
            stack[i & 15] = reg[m]
        elif i >> 12 == 5 and m == 15:                       # mov.l @(d,r15),Rn
            reg[n] = stack.get(i & 15)
        elif i & 0xF00F == 0x2002 and n == 15:               # mov.l Rm,@r15
            stack[0] = reg[m]
        elif i & 0xF00F == 0x6002 and m == 15:               # mov.l @r15,Rn
            reg[n] = stack.get(0)

    a = 0x8C0145E4
    while a < 0x8C015100:
        if h16(a) & 0xF0FF == 0x400B:                        # jsr: r5 is the strcmp name
            step(a + 2)
            v = reg[5]
            if v and 0x8C0E0000 <= v < 0x8C100000:
                name = fd.cstr(exe, v)
            a += 4
            continue
        step(a)
        a += 2
    need((len(badge), len(word), len(car)) == (17, 17, 56),
         "badge tables: %d/%d/%d, expected 17/17/56" % (len(badge), len(word), len(car)))
    return badge, word, car


def text_records(exe):
    """Every {english, (2,de), (3,fr), (4,es), (6,us), (0,ja), -1} record in the executable.

    The pointer table at 0x8c116e1c lists only some of them (it feeds the Japanese glyph cache)."""
    out = []
    for o in range(0, len(exe) - 48, 4):
        w = struct.unpack_from("<12I", exe, o)
        if w[1:10:2] != (2, 3, 4, 6, 0) or w[11] != 0xFFFFFFFF:
            continue
        ptrs = w[0:11:2]
        if all(BASE <= p < BASE + len(exe) for p in ptrs):
            rec = [(lang, exe[p - BASE:exe.index(b"\0", p - BASE)])
                   for lang, p in zip(("en", "de", "fr", "es", "us", "ja"), ptrs)]
            out.append((BASE + o, rec))
    return out


def strings_blob(records):
    def esc(b):
        return b.replace(b"\\", b"\\\\").replace(b"\n", b"\\n").replace(b"\r", b"\\r").replace(b"\t", b"\\t")
    return b"".join(b"%08x\t%s\t%s\n" % (addr, lang.encode(), esc(text))
                    for addr, rec in records for lang, text in rec)


# ------------------------------------------------------------------------------ textures

def morton(x, y, bits):
    t = 0
    for b in range(bits):
        t |= ((x >> b) & 1) << (2 * b) | ((y >> b) & 1) << (2 * b + 1)
    return t


def source_rows(px, w, h):
    """u16 texels as rows. Square pages are PVR twiddled (y in the even bits); others are linear."""
    v = struct.unpack("<%dH" % (w * h), px)
    if w != h:
        return [list(v[y * w:(y + 1) * w]) for y in range(h)]
    bits = w.bit_length() - 1
    return [[v[morton(y, x, bits)] for x in range(w)] for y in range(h)]


def to_pica(v, picafmt):
    if picafmt == 2:                                          # ARGB4444 -> RGBA4444
        return ((v << 4) | (v >> 12)) & 0xFFFF
    if picafmt == 4:                                          # ARGB1555 -> RGBA5551
        return ((v << 1) | (v >> 15)) & 0xFFFF
    return v


def from_pica(v, picafmt):
    if picafmt == 2:
        return ((v >> 4) | (v << 12)) & 0xFFFF
    if picafmt == 4:
        return ((v >> 1) | (v << 15)) & 0xFFFF
    return v


def tiled_index(x, y, w, h):
    # Memory row 0 = image TOP. On the console (and in Azahar) v = 1 - row/h, so a sub-texture with
    # top = 1 - sy/h reads image row sy. The first version stored the image bottom first and drew every
    # glyph upside down and from the wrong row (T6 12 Dec: 10_setup.png, "5" "$" "?" flipped).
    my = y
    return ((my // 8) * (w // 8) + x // 8) * 64 + morton(x & 7, my & 7, 3)


def texf(rows, picafmt):
    h, w = len(rows), len(rows[0])
    payload = bytearray(w * h * 2)
    for y in range(h):
        for x in range(w):
            struct.pack_into("<H", payload, 2 * tiled_index(x, y, w, h), to_pica(rows[y][x], picafmt))
    return struct.pack("<4s6HII", b"TEXF", 1, picafmt, w, h, 2, 1, len(payload),
                       zlib.crc32(payload)) + bytes(payload)


def read_texf(path):
    d = open(path, "rb").read()
    need(len(d) >= 24, "%s: short file" % path)
    magic, ver, picafmt, w, h, bpp, tiling, length, crc = struct.unpack_from("<4s6HII", d)
    payload = d[24:]
    need((magic, ver, bpp, tiling) == (b"TEXF", 1, 2, 1) and length == len(payload) == w * h * 2
         and zlib.crc32(payload) == crc, "%s: bad TEXF" % path)
    v = struct.unpack("<%dH" % (w * h), payload)
    return picafmt, [[from_pica(v[tiled_index(x, y, w, h)], picafmt) for x in range(w)] for y in range(h)]


# --------------------------------------------------------------------------------- model

def load(files):
    disc = fd.Disc(files)
    exe = disc.msr()
    need(hashlib.sha256(exe).hexdigest() == EXE_SHA256, "MSR.BIN is not the executable these addresses are for")
    pak = disc.read("FRONTEND.PAK")
    info = fd.pak_info(pak)
    by = {c["tag"]: c for c in info["chunks"]}
    need((len(info["pages"]), len(info["sprites"]), info["font_count"], len(info["memi"])) == (33, 116, 8, 57),
         "FRONTEND.PAK counts differ from 33 pages / 116 sprites / 8 fonts / 57 MEMI")
    m = {"sprites": info["sprites"]}

    slot_of = {}
    for kind, first in (("backdrop", BACKDROP_SPRITE), ("wordmark", WORDMARK_SPRITE)):
        for i in range(first, first + SLOTS):
            slot_of[info["sprites"][i]["page"]] = kind
    m["pages"] = []
    for n, p in enumerate(info["pages"]):
        kind = slot_of.get(n, "static")
        rows = None
        if kind == "static":
            rows = source_rows(pak[p["offset"]:p["offset"] + p["w"] * p["h"] * 2], p["w"], p["h"])
        m["pages"].append((kind, PAGE_FORMAT[p["format"]], p["w"], p["h"], rows))

    o = by["FONT"]["offset"]
    m["fonts"] = [pak[o + 4 + 780 * i:o + 4 + 780 * (i + 1)] for i in range(8)]

    q = by["MEMI"]["offset"] + 4 + 8 * len(info["memi"])
    m["memi"] = []
    for w, h in info["memi"]:                                 # linear ARGB1555
        v = struct.unpack_from("<%dH" % (w * h), pak, q)
        m["memi"].append([list(v[y * w:(y + 1) * w]) for y in range(h)])
        q += w * h * 2

    badge, word, car = badge_tables(exe)

    def ini(name, section):
        return [dict(s["kv"]) for s in fd.parse_ini(disc.read(name).decode("latin1")) if s["name"] == section]

    m["cars"] = [(c["Ident"], car.get(c["Ident"])) for c in ini("CARS.INI", "CAR")]
    m["makers"] = [(c["Ident"], badge.get(c["Badge"]), word.get(c["Badge"]))
                   for c in ini("MANUFACTURER.INI", "MANUFACTURER")]
    need(all(i is not None and i < len(m["memi"]) for _, i in m["cars"]), "a car in CARS.INI has no wordmark")
    need(all(None not in r for r in m["makers"]), "a manufacturer has no badge or name sprite")

    pics = fd.pak_info(disc.read("BACK_IMAGE.PAK"))["pics"]
    have = {os.path.basename(p).lower()[:16]: os.path.basename(p)[:-4]
            for p in glob.glob(os.path.join(files, "ASYNC", "PIC_*.IMG"))}
    need(len(pics) == 54 and all(p[:16] in have for p in pics), "a backdrop of BACK_IMAGE.PAK is not in ASYNC")
    m["backdrops"] = [have[p[:16]] for p in pics]             # PICS keeps only 16 characters of a name
    m["records"] = text_records(exe)
    need(len(m["records"]) == 164, "%d text records, expected 164" % len(m["records"]))

    for i, s in enumerate(m["sprites"]):
        _, _, pw, ph, _ = m["pages"][s["page"]]
        need(s["x"] + s["w"] <= pw and s["y"] + s["h"] <= ph, "sprite %d leaves its page" % i)
    for f, rec in enumerate(m["fonts"]):
        for c in range(33, 127):
            g = rec[c]
            if g < 128 and rec[0x80 + g] != 0xFE:
                page = struct.unpack_from("<H", rec, 0x200 + 2 * g)[0]
                need(page == 0xFFFF or (page < 33 and m["pages"][page][0] == "static"),
                     "font %d glyph %d is on page %d, which the pack does not carry" % (f, g, page))
    return m


def write_index(m):
    L = ["MSRFEART 1", "FONTS fe_fonts.bin 8", "STRINGS fe_strings.tsv %d" % len(m["records"]),
         "SLOT backdrop %d %d" % (BACKDROP_SPRITE, SLOTS), "SLOT wordmark %d %d" % (WORDMARK_SPRITE, SLOTS)]
    for n, (kind, picafmt, w, h, _) in enumerate(m["pages"]):    # P page kind picafmt w h file
        L.append("P %d %s %d %d %d %s" % (n, kind, picafmt, w, h, "fe_page%02d.texf" % n if kind == "static" else "-"))
    for n, s in enumerate(m["sprites"]):                         # S sprite page x y w h
        L.append("S %d %d %d %d %d %d" % (n, s["page"], s["x"], s["y"], s["w"], s["h"]))
    for n, rows in enumerate(m["memi"]):                         # W wordmark w h file
        L.append("W %d %d %d fe_car%02d.texf" % (n, len(rows[0]), len(rows), n))
    L += ["C %s %d" % c for c in m["cars"]]                      # C car-ident wordmark
    L += ["M %s %d %d" % r for r in m["makers"]]                 # M maker-ident badge-sprite name-sprite
    L += ["O %d %d %d" % (k, a, t) for k, (a, t) in sorted(MODE_ART.items())]   # O mode short title
    L += ["I %s %d" % i for i in ICONS]                          # I icon sprite
    L += ["B %d %s" % b for b in enumerate(m["backdrops"])]      # B backdrop-id name (bg/<name>.t|b.msbg)
    return ("\n".join(L) + "\n").encode("latin1")


def fonts_blob(m):
    return b"HUDF" + struct.pack("<I", 8) + b"".join(m["fonts"]) + struct.pack("<I", 0)


def textures(m):
    for n, (kind, picafmt, _, _, rows) in enumerate(m["pages"]):
        if kind == "static":
            yield "fe_page%02d.texf" % n, picafmt, rows
    for n, rows in enumerate(m["memi"]):
        yield "fe_car%02d.texf" % n, 4, rows


def build(m, out, files, backdrops):
    os.makedirs(out, exist_ok=True)

    def write(name, data):
        with open(os.path.join(out, name), "wb") as f:
            f.write(data)

    for name, picafmt, rows in textures(m):
        write(name, texf(rows, picafmt))
    write("fe_fonts.bin", fonts_blob(m))
    write("fe_strings.tsv", strings_blob(m["records"]))
    write("fe_art.txt", write_index(m))
    if backdrops:
        need(not bgpack.main(["frontend_bg_pack", os.path.join(out, "bg"), "--disc", files]),
             "frontend_bg_pack failed")


def check(m, out):
    def read(name):
        with open(os.path.join(out, name), "rb") as f:
            return f.read()

    for name, data in (("fe_art.txt", write_index(m)), ("fe_fonts.bin", fonts_blob(m)),
                       ("fe_strings.tsv", strings_blob(m["records"]))):
        need(read(name) == data, "%s differs from the disc" % name)
    n = size = 0
    for name, picafmt, rows in textures(m):
        got_fmt, got = read_texf(os.path.join(out, name))
        need(got_fmt == picafmt and got == rows, "%s: texels differ from the disc" % name)
        n += 1
        size += len(rows) * len(rows[0]) * 2
    bg = glob.glob(os.path.join(out, "bg", "*.msbg"))
    need(len(bg) in (0, 108), "bg holds %d files, expected 108 or none" % len(bg))
    for p in bg:
        need(os.path.getsize(p) == 12 + 512 * 256 * 2, "%s: wrong size" % p)
    pages = sum(w * h * 2 for k, _, w, h, _ in m["pages"] if k == "static")
    print("fe_art_pack: %d textures (texel bytes: fixed pages %d, wordmarks %d), %d fonts, %d sprites, "
          "%d cars, %d makers, %d text records, %d backdrop files"
          % (n, pages, size - pages, len(m["fonts"]), len(m["sprites"]), len(m["cars"]), len(m["makers"]),
             len(m["records"]), len(bg)))
    print("FE-ART-RESULT: PASS")
