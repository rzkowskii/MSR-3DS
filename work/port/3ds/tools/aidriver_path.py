#!/usr/bin/env python3
"""Extract one route's AI race line ("AI spline") from an owner area route file.

Disc source: GAME/AREAS/<AREA>.DYR (day) or .NTR (night), Pak-compressed. After unpacking, a table
of u32 offsets gives one slot per route; slot k holds [u32 size][kind-0x22 container chunk]. The
retail loader 0x8c0a6544 (handle 0x8c53b4e4 = the container) walks it: kind-0x24 chunk, kind-0x25
items; item payload = item+8: s16 +4 branch group, s16 +6 branch index (0 = main line),
u32 +8 count, then count 68-byte segments (see proto/source/aidriver_path.h).

St James race "STJAMES 27" is slot 18: 115 main segments + 1 branch of 25.

Outputs (owner-local; retail data, never publish):
  --container OUT   the raw container chunk bytes (what the game loads; the 3DS port can run
                    aiPathLoadContainer on it at race start)
  --json OUT        a readable summary of the raw main-line and branch records
"""
import argparse, json, struct, sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parents[2] / 'scripts'))


def area_slots(data):
    first = struct.unpack_from('<I', data)[0]
    if first < 4 or first % 4 or first > len(data):
        raise ValueError('invalid area route table')
    offs = struct.unpack_from('<%dI' % (first // 4), data)
    if offs[0] != first or any(a >= b for a, b in zip(offs, offs[1:])):
        raise ValueError('invalid area route offsets')
    return offs


def container(data, slot):
    offs = area_slots(data)
    if not 0 <= slot < len(offs):
        raise ValueError('slot out of range (%d slots)' % len(offs))
    o = offs[slot]
    limit = offs[slot + 1] if slot + 1 < len(offs) else len(data)
    size = struct.unpack_from('<I', data, o)[0]
    if o + 4 + size > limit or size < 12:
        raise ValueError('bad container extent')
    c = data[o + 4:o + 4 + size]
    if (struct.unpack_from('<I', c)[0] >> 8) & 0xffff != 0x22:
        raise ValueError('slot is not a kind-0x22 route container')
    return c


def walk(c, p, depth=0):
    """Depth-first chunk walk with the same rules as 0x8c0735e8."""
    while True:
        if depth > 64 or p + 8 > len(c):
            raise ValueError('bad chunk link')
        f, nx = struct.unpack_from('<II', c, p)
        yield p, (f >> 8) & 0xffff
        if f & 0x80000000:
            ch = p + 12 + struct.unpack_from('<I', c, p + 8)[0] if f & 0x40000000 else p + 8
            yield from walk(c, ch, depth + 1)
        if not nx:
            return
        p += nx


def items(c):
    out = []
    for p, k in walk(c, 8 if not struct.unpack_from('<I', c)[0] & 0x40000000 else 12 + struct.unpack_from('<I', c, 8)[0]):
        if k != 0x25:
            continue
        pl = p + 8
        group, index = struct.unpack_from('<hh', c, pl + 4)
        n = struct.unpack_from('<I', c, pl + 8)[0]
        if pl + 12 + 68 * n > len(c):
            raise ValueError('segment array overruns the container')
        out.append({'item_offset': p, 'segments_offset': pl + 12, 'group': group, 'index': index, 'count': n})
    return out


def records(c, it):
    rows = []
    for i in range(it['count']):
        b = it['segments_offset'] + 68 * i
        x, y, z, d, f10, f14, f18, h = struct.unpack_from('<8f', c, b)
        rows.append({'x': x, 'y': y, 'z': z, 'f0c': d, 'f10': f10, 'f14': f14, 'f18': f18,
                     'words20_2b': c[b + 0x1c:b + 0x2c].hex(), 'lane_words': list(struct.unpack_from('<6i', c, b + 0x2c))})
    return rows


def load_area(path):
    raw = Path(path).read_bytes()
    if raw[:4] == b'Pak\x1b':
        import pak_unpack
        raw = pak_unpack.unpak(raw)
    return raw


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('area_route_file', type=Path, help='owner GAME/AREAS/STJAMES.DYR (Pak or unpacked)')
    ap.add_argument('--slot', type=int, default=18)
    ap.add_argument('--container', type=Path)
    ap.add_argument('--json', type=Path)
    a = ap.parse_args()
    c = container(load_area(a.area_route_file), a.slot)
    its = items(c)
    if not any(i['index'] == 0 for i in its):
        raise SystemExit('No AI Spline found (no main-line item)')
    if a.container:
        a.container.write_bytes(c)
    summary = {'slot': a.slot, 'container_bytes': len(c), 'items': its}
    if a.json:
        summary['main'] = records(c, next(i for i in its if i['index'] == 0))
        summary['branches'] = [dict(i, rows=records(c, i)) for i in its if i['index'] != 0]
        a.json.write_text(json.dumps(summary, indent=1) + '\n')
    print(json.dumps({'slot': a.slot, 'container_bytes': len(c),
                      'items': [(i['group'], i['index'], i['count']) for i in its]}))


if __name__ == '__main__':
    main()
