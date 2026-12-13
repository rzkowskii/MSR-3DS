"""Extract the owner's localised menu text (Latin-1 and Shift-JIS) for msr_text.h."""
import hashlib
import os
import struct

BASE = 0x8C010000
EXE_SHA256 = "7780f031bc7124dd68e2b411daf5e6fb636589ab4ea9b36427531d95517d9888"
SLOT = {None: 0, 2: 1, 3: 2, 4: 3, 6: 4, 0: 5}      # pair id -> pack column (None: first string)
IDS = (0, 2, 3, 4, 5, 6)
ABSENT = 0xFFFFFFFF
# 164 records in five languages, 8 with an American spelling only, 1 Japanese only.
SHAPES = {(2, 3, 4, 6, 0): 164, (6,): 8, (0,): 1}


def records(exe):
    """{address: [(None, english), (id, text), ...]} for every {english, (id, text).., -1} record."""
    n = len(exe)

    def word(o):
        return struct.unpack_from("<I", exe, o)[0]

    def pointer(p):
        return BASE <= p < BASE + n

    def pairs(o):
        if o < 0 or not pointer(word(o)):
            return None
        out, k = [], o + 4
        while k + 4 <= n:
            i = word(k)
            if i == ABSENT:
                return out if out and len({a for a, _ in out}) == len(out) else None
            if i not in IDS or k + 8 > n or not pointer(word(k + 4)):
                return None
            out.append((i, word(k + 4)))
            k += 8
        return None

    def text(p):
        return exe[p - BASE:exe.index(b"\0", p - BASE)]

    found = {o: r for o in range(0, n - 12, 4) if (r := pairs(o)) is not None}
    # a record's own tail has the same shape: keep only the ones that are not tails
    return {BASE + o: [(None, text(word(o)))] + [(i, text(p)) for i, p in r]
            for o, r in found.items() if o - 8 not in found}


def load(files):
    with open(os.path.join(files, "MSR.BIN"), "rb") as f:
        exe = f.read()
    if hashlib.sha256(exe).hexdigest() != EXE_SHA256:
        raise SystemExit("LANG-PACK-RESULT: FAIL unexpected MSR.BIN (addresses are for the USA Rev A executable)")
    return exe


def blob(recs):
    strings, seen, rows = bytearray(), {}, bytearray()
    for addr in sorted(recs):
        off = [ABSENT] * 6
        for i, text in recs[addr]:
            if i not in SLOT:
                raise SystemExit("LANG-PACK-RESULT: FAIL record %08x has an Italian entry" % addr)
            if text not in seen:
                seen[text] = len(strings)
                strings += text + b"\0"
            off[SLOT[i]] = seen[text]
        rows += struct.pack("<7I", addr, *off)
    return b"MSRTEXT1" + struct.pack("<II", len(recs), len(strings)) + bytes(rows) + bytes(strings)
