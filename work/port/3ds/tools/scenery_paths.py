#!/usr/bin/env python3
"""Parse MSR route (.DYR/.NTR) files: the per-route named splines that drive animated scenery.

Layout and name rules from MSR.BIN 0x8c076960 (route block), 0x8c0746e0 (spline list) and
0x8c07572e/0x8c0757c8 (evaluation).

  file   u32 offset[N]            N = offset[0] // 4, one block per route index [0x8c1a3f2c]
  block  u32 size, size bytes     a chunk tree: 0x22 root > 0x23 group > 0x26 splines
  spline +0  char name[32]
         +32 f32 (Reverb entries use +32..+39 differently)
         +36 f32 p0  +40 f32 p1  +44 f32 p2     per-task parameters
         +56 u32 flags (1 reverse, 4 closed)   +60 f32 length   +64 u32 npoints
         +68 point[npoints], 40 bytes: in[3], pos[3], out[3], f32 u (0..1 at this point)

"""
import argparse, hashlib, json, os, struct, sys
from pathlib import Path

from pak_unpack import unpak  # noqa: E402

# (name, compare length or None for exact), list type written by 0x8c0746e0 (case-insensitive)
RULES = [('Train', 5, 10), ('f18', None, 11), ('BOEING', None, 12), ('PLANE', None, 12),
         ('CHOPPER', None, 13), ('TRAFFIC', None, 14), ('BOAT', None, 15), ('BIRDPATH', None, 16),
         ('Cones', None, 17), ('Slalom', None, 18), ('Weave', None, 19),
         ('StartPos', 8, 1), ('SplitPos', 8, 1)]


def spline_type(name):
    low = name.lower()
    for key, n, kind in RULES:
        if (low[:n] == key.lower()[:n]) if n else (low == key.lower()):
            return kind
    return 0


def chunks(d, off, limit, out):
    while off + 8 <= limit:
        w0, nxt = struct.unpack_from('<2I', d, off)
        parent, ext = w0 >> 31, (w0 >> 30) & 1
        data = off + (12 if parent and ext else 8)
        out.append(((w0 >> 8) & 0xFFFF, data))
        if parent:
            child = off + (struct.unpack_from('<I', d, off + 8)[0] + 0xC if ext else 8)
            chunks(d, child, off + nxt if nxt else limit, out)
        if not nxt:
            break
        off += nxt
    return out


def load(path):
    raw = Path(path).read_bytes()
    return unpak(raw) if raw[:4] == b'Pak\x1b' else raw


def route_blocks(d):
    n = struct.unpack_from('<I', d, 0)[0] // 4
    for i, o in enumerate(struct.unpack_from('<%dI' % n, d, 0)):
        if o and o + 4 <= len(d):
            size = struct.unpack_from('<I', d, o)[0]
            yield i, o + 4, d[o + 4:o + 4 + size]


def splines(block):
    for t, data in chunks(block, 0, len(block), []):
        if t != 0x26:
            continue
        name = block[data:data + 32].split(b'\0')[0].decode('latin1')
        if name.lower().startswith('reverb'):
            continue
        p0, p1, p2 = struct.unpack_from('<3f', block, data + 36)
        flags, length, n = struct.unpack_from('<IfI', block, data + 56)
        points = []
        for k in range(n):
            v = struct.unpack_from('<10f', block, data + 68 + 40 * k)
            points.append({'in': v[0:3], 'pos': v[3:6], 'out': v[6:9], 'u': v[9]})
        yield {'name': name, 'type': spline_type(name), 'block_offset': data, 'params': [p0, p1, p2],
               'flags': flags, 'length': length, 'npoints': n, 'points': points}


ASSETS = ['train', 'boat', 'chopper', 'traffic0', 'traffic1', 'plane', 'plane0', 'plane1', 'planetrail',
          'bird', 'clockhand', 'seagull']


def asset_report(areas):
    """Which area files name each scenery model (0x1f chunk) or texture (0x13 chunk), and how many
    splines of each scenery type all route files hold."""
    from chunktree import walk
    found = {n: [] for n in ASSETS}
    files = sorted(areas.glob('*.??[PT]')) + [areas.parent / 'OTHER' / 'COMMON.GHD']
    for f in files:
        d = load(f)
        names = {d[off + 8:off + 40].split(b'\0')[0].decode('latin1').lower()
                 for off, _, t, *_ in walk(d) if t in (0x13, 0x1f)}
        for n in ASSETS:
            if n in names:
                found[n].append(f.name)
    totals = {}
    for f in sorted(areas.glob('*.??R')):
        for _, _, block in route_blocks(load(f)):
            for s in splines(block):
                key = 'seagull' if s['name'].lower().startswith('seagull') else s['type']
                if key == 'seagull' or key >= 10:
                    totals[key] = totals.get(key, 0) + 1
    return {'schema': 'msr3ds.v6.scenery-assets/1', 'spline_type_totals_all_route_files': totals,
            'files_naming_each_asset': found}
