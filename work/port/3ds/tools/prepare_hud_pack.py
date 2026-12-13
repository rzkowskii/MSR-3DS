#!/usr/bin/env python3
"""Make the race HUD files of an owner pack from the owner's disc file FRONTEND/MAIN.PAK.

Retail art: output stays local and untracked (never commit, never publish).

  prepare_hud_pack.py MAIN.PAK OUT_DIR              the pack files (pack root: sdmc:/3ds/msr3ds/)
  prepare_hud_pack.py MAIN.PAK --host-blob FILE     fonts + raw pages for the host test tools/test_hud.c

hud_fonts.bin     "HUDF", u32 nfonts, nfonts * 780 byte FONT records, u32 0 (no pixel pages)
hud_page<N>.texf  TEXF v1 (24 byte header) + RGBA4, 8x8 tiles with Morton order, one per format-2 TPAG page N.
                  Memory row 0 is the image's TOP row, as tex3ds stores it, so a citro2d sub-texture with
                  top = 1 - y/h addresses image row y (checked against tex3ds in tools/test_hud_pack.py).
The game reads these with proto/source/hud_top3ds.c; without them it keeps the port's own minimal top HUD.
"""
import hashlib
import os
import struct
import sys
import zlib

import frontend_dump as fd

FONT_RECORD = 780
EXE_BASE = 0x8C010000
ATTRACT_BANNERS_ADDR = 0x8C114618
ATTRACT_BANNER_COUNT = 6


def extract_attract_banners(exe_bytes):
    """Read the 6 Attract Demo banner strings at 0x8c114618 from the owner's MSR.BIN (no strings in repo)."""
    table_off = ATTRACT_BANNERS_ADDR - EXE_BASE
    if table_off < 0 or table_off + ATTRACT_BANNER_COUNT * 4 > len(exe_bytes):
        return None
    out = []
    for i in range(ATTRACT_BANNER_COUNT):
        ptr = struct.unpack_from("<I", exe_bytes, table_off + i * 4)[0]
        off = ptr - EXE_BASE
        if off < 0 or off >= len(exe_bytes):
            return None
        end = exe_bytes.find(b"\x00", off, min(len(exe_bytes), off + 64))
        if end < 0 or end == off:
            return None
        raw = exe_bytes[off:end]
        if not all(32 <= b < 127 for b in raw):
            return None
        out.append(raw.decode("ascii"))
    return out


def load(path):
    """(pages, font records): pages are (format, width, height, PVR-twiddled u16 bytes)."""
    data = open(path, "rb").read()
    data = fd.unpak(data)
    if isinstance(data, tuple):
        data = data[0]
    pages, fonts = [], []
    for chunk in fd.chunks(data):
        body = data[chunk["offset"]:chunk["offset"] + chunk["size"]]
        if chunk["tag"] == "TPAG":
            pos = 4
            for _ in range(chunk["count"]):
                fmt, w, h = struct.unpack_from("<3I", body, pos)
                pages.append((fmt, w, h, bytes(body[pos + 12:pos + 12 + w * h * 2])))
                pos += 12 + w * h * 2
        elif chunk["tag"] == "FONT":
            for i in range(chunk["count"]):
                fonts.append(bytes(body[4 + i * FONT_RECORD:4 + (i + 1) * FONT_RECORD]))
    return pages, fonts


def pvr_texel(px, x, y):
    """ARGB4444 value at (x, y) of a PVR-twiddled square page (y in the even bits)."""
    t = 0
    for b in range(10):
        t |= ((y >> b) & 1) << (2 * b) | ((x >> b) & 1) << (2 * b + 1)
    return struct.unpack_from("<H", px, t * 2)[0]


def texf_rgba4(w, h, get):
    """get(x, y) -> ARGB4444 (y counts down from the top). Returns the TEXF file bytes."""
    payload = bytearray(w * h * 2)
    for y in range(h):
        for x in range(w):
            v = get(x, y)
            m = 0
            for bit in range(3):
                m |= ((x >> bit) & 1) << (2 * bit) | ((y >> bit) & 1) << (2 * bit + 1)
            tile = (y // 8) * (w // 8) + x // 8
            struct.pack_into("<H", payload, 2 * (tile * 64 + m), ((v << 4) & 0xfff0) | (v >> 12))
    return struct.pack("<4s6HII", b"TEXF", 1, 2, w, h, 2, 1, len(payload),
                       zlib.crc32(payload) & 0xffffffff) + bytes(payload)


def texf_rgb565(w, h, get):
    """get(x, y) -> RGB565 (y counts down from the top). Returns the TEXF file bytes (picafmt 3 = GPU_RGB565)."""
    payload = bytearray(w * h * 2)
    for y in range(h):
        for x in range(w):
            v = get(x, y)
            m = 0
            for bit in range(3):
                m |= ((x >> bit) & 1) << (2 * bit) | ((y >> bit) & 1) << (2 * bit + 1)
            tile = (y // 8) * (w // 8) + x // 8
            struct.pack_into("<H", payload, 2 * (tile * 64 + m), v)
    return struct.pack("<4s6HII", b"TEXF", 1, 3, w, h, 2, 1, len(payload),
                       zlib.crc32(payload) & 0xffffffff) + bytes(payload)


def font_blob(fonts):
    return b"HUDF" + struct.pack("<I", len(fonts)) + b"".join(fonts)


def main(argv):
    if len(argv) == 4 and argv[2] == "--host-blob":
        pages, fonts = load(argv[1])
        blob = font_blob(fonts) + struct.pack("<I", len(pages))
        for fmt, w, h, px in pages:
            blob += struct.pack("<III", fmt, w, h) + px
        open(argv[3], "wb").write(blob)
        print("hud host blob: %d fonts, %d pages, %d bytes" % (len(fonts), len(pages), len(blob)))
        return 0
    if len(argv) < 3 or len(argv) > 5 or (len(argv) == 4) or (len(argv) == 5 and argv[3] != "--exe"):
        print(__doc__)
        return 2
    pages, fonts = load(argv[1])
    if len(fonts) < 3:
        print("%s: expected at least 3 FONT records, got %d (is this MAIN.PAK?)" % (argv[1], len(fonts)))
        return 1
    out = argv[2]
    os.makedirs(out, exist_ok=True)
    files = {"hud_fonts.bin": font_blob(fonts) + struct.pack("<I", 0)}
    for i, (fmt, w, h, px) in enumerate(pages):
        if fmt == 2:
            files["hud_page%d.texf" % i] = texf_rgba4(w, h, lambda x, y, px=px: pvr_texel(px, x, y))
        elif fmt == 0:
            files["hud_page%d.texf" % i] = texf_rgb565(w, h, lambda x, y, px=px: pvr_texel(px, x, y))
    exe_path = argv[4] if len(argv) == 5 else os.path.join(
        os.path.dirname(os.path.dirname(os.path.abspath(argv[1]))), "MSR.BIN"
    )
    if os.path.isfile(exe_path):
        banners = extract_attract_banners(open(exe_path, "rb").read())
        if banners:
            files["hud_attract.txt"] = ("\n".join(banners) + "\n").encode("ascii")
    for name, data in sorted(files.items()):
        open(os.path.join(out, name), "wb").write(data)
        print("%s %d %s" % (name, len(data), hashlib.sha256(data).hexdigest()[:16]))
    n_pages = sum(1 for name in files if name.startswith("hud_page"))
    print("hud pack: %d fonts, %d pages in %s" % (len(fonts), n_pages, out))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
