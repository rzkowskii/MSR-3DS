"""Read the staff cards and scrolling end credits."""
import pathlib
import struct
import zlib

BASE = 0x8C010000
CARDS_ADDR = 0x8C1191FC       # 39 x {first, last, role}, terminated by {0, 0, 0} at 0x8c1193d0
SCROLL_ADDR = 0x8C1193DC      # 226 x {left, right}, terminated by {0, 0} at 0x8c119aec
CARD_LIFE_ADDR = 0x8C119B30   # 270.0f
CARD_STEP_ADDR = 0x8C119B34   # 180.0f
ENV_ADDRS = (0x8C119AF4, 0x8C119B08, 0x8C119B1C)
MUSIC_TRACK_ADDR = 0x8C10A050 # 23 ("Club Paris")

HERE = pathlib.Path(__file__).resolve().parent
SRC_DIR = HERE.parent / "proto" / "source"


def r32(exe, addr):
    return struct.unpack_from("<I", exe, addr - BASE)[0]


def rf32(exe, addr):
    return struct.unpack_from("<f", exe, addr - BASE)[0]


def rstr(exe, addr):
    if addr == 0:
        return None
    if addr < BASE or addr >= BASE + len(exe):
        raise ValueError(f"string pointer out of range: {hex(addr)}")
    off = addr - BASE
    end = exe.index(0, off)
    return exe[off:end]


def extract_tables(exe):
    cards = []
    a = CARDS_ADDR
    while True:
        p0, p1, p2 = r32(exe, a), r32(exe, a + 4), r32(exe, a + 8)
        if (p0, p1, p2) == (0, 0, 0):
            break
        cards.append((rstr(exe, p0), rstr(exe, p1), rstr(exe, p2)))
        a += 12
    scroll = []
    a = SCROLL_ADDR
    while True:
        p0, p1 = r32(exe, a), r32(exe, a + 4)
        if (p0, p1) == (0, 0):
            break
        scroll.append((rstr(exe, p0), rstr(exe, p1)))
        a += 8
    return cards, scroll


def pack_mscr(cards, scroll):
    pool = bytearray()
    offsets = {}

    def intern(b):
        if b is None:
            return 0xFFFFFFFF
        if b not in offsets:
            offsets[b] = len(pool)
            pool.extend(b)
            pool.append(0)
        return offsets[b]

    body = bytearray()
    for f, l, r in cards:
        body.extend(struct.pack("<III", intern(f), intern(l), intern(r)))
    for l, r in scroll:
        body.extend(struct.pack("<II", intern(l), intern(r)))
    body.extend(pool)
    crc = zlib.crc32(body) & 0xFFFFFFFF
    hdr = struct.pack("<4sIIIII", b"MSCR", 1, len(cards), len(scroll), len(pool), crc)
    return hdr + bytes(body)
