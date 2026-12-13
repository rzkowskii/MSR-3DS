#!/usr/bin/env python3
"""Research decoder for permanent-area collision grid records.

Retains unknown triangle/edge fields. Does not infer physical response or
surface categories from the visual mesh.
"""
import argparse
import json
import math
import struct
from pathlib import Path


def apply_barrier_removals(grid, area, removed):
    model_header = (0x24 + 0x43) & ~7
    relative, = struct.unpack_from('<I', area, model_header+24)
    start = model_header+relative
    if start+8 > len(area):
        raise ValueError('missing barrier edge map')
    span, count = struct.unpack_from('<II', area, start)
    end, cursor = start+span, start+8
    if end > len(area) or count > 4096 or any(i >= count for i in removed):
        raise ValueError('invalid barrier edge map')
    cells = {tuple(c['key']): c for c in grid['cells']}
    changed = set()
    for identity in range(count):
        if cursor+4 > end:
            raise ValueError('truncated barrier edge references')
        n, = struct.unpack_from('<I', area, cursor); cursor += 4
        if n > (end-cursor)//8:
            raise ValueError('barrier edge references outside map')
        for _ in range(n):
            x, z, index = struct.unpack_from('<hhI', area, cursor); cursor += 8
            if identity not in removed:
                continue
            cell = cells.get((x,z))
            if cell is None:
                continue  # Original lookup skips cells absent from the grid.
            edges = cell['edges'] if index < len(cell['edges']) else cell['extra_edges']
            local = index if edges is cell['edges'] else index-len(cell['edges'])
            if local >= len(edges):
                raise ValueError('barrier edge index outside cell')
            _, _, a, b = edges[local]
            sentinel = len(grid['vertices'])-1
            edges[local] = (sentinel,sentinel,a,b)
            changed.add((x,z,index))
    if cursor != end:
        raise ValueError('unconsumed barrier map bytes')
    return len(changed)


def vertical_hits(grid, x, z):
    # Collision vertices and hash keys are local to the header's X/Z origin.
    x -= grid['origin_and_scale'][0]
    z -= grid['origin_and_scale'][1]
    key = (math.floor(x/16), math.floor(z/16))
    result = []
    for cell in grid['cells']:
        if tuple(cell['key']) != key:
            continue
        for ia,ib,ic,flags in cell['triangles']:
            a,b,c = [grid['vertices'][i & 0x7fff] for i in (ia,ib,ic)]
            den = (b[2]-c[2])*(a[0]-c[0])+(c[0]-b[0])*(a[2]-c[2])
            if abs(den) < 1e-8:
                continue
            u = ((b[2]-c[2])*(x-c[0])+(c[0]-b[0])*(z-c[2]))/den
            v = ((c[2]-a[2])*(x-c[0])+(a[0]-c[0])*(z-c[2]))/den
            if min(u,v,1-u-v) >= -1e-5:
                result.append(u*a[1]+v*b[1]+(1-u-v)*c[1])
    return sorted(result)


def write_grid(path, grid):
    with Path(path).open('wb') as f:
        f.write(struct.pack('<4sIII4f', b'MSCG', 1, len(grid['vertices']), len(grid['cells']),
                            *grid['origin_and_scale']))
        for p in grid['vertices']:
            f.write(struct.pack('<3f', *p))
        for cell in grid['cells']:
            edges = cell['edges']+cell['extra_edges']
            f.write(struct.pack('<hhII', *cell['key'], len(cell['triangles']), len(edges)))
            for record in cell['triangles']+edges:
                f.write(struct.pack('<4H', *record))


def fnv32(data):
    value = 2166136261
    for byte in data:
        value = ((value ^ byte) * 16777619) & 0xffffffff
    return value


def colour_packet(grid):
    """The optional sidecar of write_grid (proto/source/vehicle_groundcolour.h), or None."""
    colours = grid.get('colours')
    if not colours:
        return None
    vertices = b''.join(struct.pack('<3f', *p) for p in grid['vertices'])
    return struct.pack('<4s5I', b'MSGC', 1, len(grid['vertices']), len(colours)//4,
                       fnv32(vertices), fnv32(colours)) + colours


def decode(data):
    if len(data) < 0x28:
        raise ValueError('truncated permanent area')
    relative, = struct.unpack_from('<I', data, 0x24)
    base = 0x24 + relative
    if not relative or base + 0x41c > len(data):
        raise ValueError('invalid collision grid offset')
    span, nv, unknown = struct.unpack_from('<3I', data, base)
    end = base + span
    if span < 0x41c or end > len(data) or nv > (span-0x41c)//12:
        raise ValueError('invalid collision grid span')
    vertices = [struct.unpack_from('<3f', data, base+0x41c+12*i) for i in range(nv)]
    if not all(math.isfinite(c) for p in vertices for c in p):
        raise ValueError('invalid collision vertex')
    cells, seen = [], set()
    for bucket in range(256):
        relative, = struct.unpack_from('<I', data, base+28+bucket*4)
        offset = base+relative if relative else 0
        while offset:
            if offset in seen or offset < base+0x41c+nv*12 or offset+24 > end:
                raise ValueError('invalid or cyclic collision cell')
            seen.add(offset)
            nxt, key, nt, ne, nx, reserved = struct.unpack_from('<6I', data, offset)
            if nt+ne+nx > (end-offset-24)//8:
                raise ValueError('collision cell records outside grid')
            x, z = struct.unpack('<hh', struct.pack('<I', key))
            if (x & 15) + (z & 15)*16 != bucket:
                raise ValueError('collision hash bucket mismatch')
            records = [struct.unpack_from('<4H', data, offset+24+8*i) for i in range(nt+ne+nx)]
            for a,b,c,flags in records[:nt]:
                if max(a & 0x7fff,b & 0x7fff,c & 0x7fff) >= nv:
                    raise ValueError('collision triangle index outside vertex table')
            for a,b,_,_ in records[nt:]:
                if max(a,b) >= nv:
                    raise ValueError('collision edge index outside vertex table')
            cells.append({'key': (x,z), 'triangles': records[:nt],
                          'edges': records[nt:nt+ne], 'extra_edges': records[nt+ne:],
                          'reserved': reserved})
            offset = offset+nxt if nxt else 0
    # Colour table (4 bytes per triangle vertex) fills the space between the vertices and the first
    # cell node. Its length comes from that layout: it can exceed the highest triangle index by one.
    start = base+0x41c+nv*12
    first = min(seen) if seen else start
    needed = max((i & 0x7fff for c in cells for t in c['triangles'] for i in t[:3]), default=-1)+1
    count = (first-start)//4
    colours = (data[start:first] if (first-start) % 4 == 0 and needed and needed <= count <= nv
               else None)
    return {'vertices': vertices, 'cells': cells, 'header_unknown': unknown, 'colours': colours,
            'origin_and_scale': struct.unpack_from('<4f', data, base+12)}


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('area', type=Path)
    ap.add_argument('--route-data', type=Path)
    ap.add_argument('--route-index', type=int, default=0)
    ap.add_argument('--output', type=Path)
    ap.add_argument('--colour-output', type=Path,
                    help='ground colour sidecar; default selected_ground_colour.bin beside an '
                         '--output named selected_collision.bin')
    args = ap.parse_args()
    grid = decode(args.area.read_bytes())
    changed = 0
    if args.route_data:
        import sys
        sys.path.insert(0, str(Path(__file__).resolve().parent))
        from area_barriers import selection
        _, removed, _ = selection(args.route_data.read_bytes(), args.route_index)
        changed = apply_barrier_removals(grid, args.area.read_bytes(), removed)
    if args.output:
        write_grid(args.output, grid)
    colour_path = args.colour_output
    if colour_path is None and args.output and args.output.name == 'selected_collision.bin':
        colour_path = args.output.with_name('selected_ground_colour.bin')
    packet = colour_packet(grid) if colour_path else None
    if packet is not None:
        colour_path.write_bytes(packet)
    elif args.colour_output:
        raise ValueError('area grid has no ground colour table')
    print(json.dumps({'vertices': len(grid['vertices']), 'cells': len(grid['cells']),
        'triangle_references': sum(len(c['triangles']) for c in grid['cells']),
        'edge_references': sum(len(c['edges'])+len(c['extra_edges']) for c in grid['cells']),
        'origin_and_scale': grid['origin_and_scale'], 'header_unknown': grid['header_unknown'],
        'disabled_edges': changed}))


if __name__ == '__main__': main()
