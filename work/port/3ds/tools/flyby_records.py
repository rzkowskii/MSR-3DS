#!/usr/bin/env python3
"""Read the flyby camera splines (Cam<n>S / Cam<n>E) from the route files of a disc (queue E6).

File: GAME/AREAS/<AREA>.DYR (day) or .NTR (night), 'Pak' packed. Unpacked: a u32 offset table (its first entry
is also its byte length); at
each offset a u32 size followed by that many bytes of chunk tree (root type 0x22); the splines
are the type 0x26 leaves under type 0x23. Node data starts 8 bytes into a leaf.

Usage: flyby_records.py DISC_FILES_DIR [--areas STJAMES,SHIBUYA] [--json SUMMARY] [--dump PRIVATE.json]
The summary holds counts and digests only. --dump writes coordinates: keep it out of the repo.
"""
import struct
from pathlib import Path

from pak_unpack import unpak  # noqa: E402
from area_sky import chunks


def routes(path):
    """Yield (route_index, tree_bytes) for every non-empty slot of a route file."""
    data = unpak(Path(path).read_bytes())
    count = struct.unpack_from('<I', data, 0)[0] // 4   # first offset = end of the table
    table = struct.unpack_from('<%dI' % count, data, 0)
    for index, off in enumerate(table):
        if not off or off + 4 > len(data):
            continue
        size = struct.unpack_from('<I', data, off)[0]
        yield index, off, data[off + 4:off + 4 + size]


def splines(tree):
    """{name: (tree offset of node data, record bytes)} for the type 0x26 leaves."""
    padded = tree + bytes(16)          # the root's sibling word points just past the copy
    out = {}
    for off, kind, end in chunks(padded, root=0):
        if kind != 0x26:
            continue
        rec = padded[off + 8:end]
        name = rec[:32].split(b'\0')[0].decode('ascii', 'replace')
        out.setdefault(name, (off + 8, rec))   # the game takes the first match
    return out


def camera_pairs(tree):
    s = splines(tree)
    pairs = {}
    for n in range(10):
        a, b = s.get('Cam%dS' % n), s.get('Cam%dE' % n)
        if a and b:
            pairs[n] = (a, b)
    return pairs


def info(rec):
    dur = struct.unpack_from('<I', rec, 0x20)[0]
    flags = struct.unpack_from('<I', rec, 0x38)[0]
    count = struct.unpack_from('<I', rec, 0x40)[0]
    pts = [struct.unpack_from('<9f', rec, 0x44 + 40 * i) for i in range(count)]
    return dur, flags, count, pts
