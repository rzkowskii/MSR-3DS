#!/usr/bin/env python3
"""Write flyby.bin (pre-race flyby cameras) and tvcams.bin (trackside cameras) of every circuit from the owner's
disc files.

Usage: prepare_flyby_pack.py DISC_FILES PACK_ROOT      (writes PACK_ROOT/flyby.bin and PACK_ROOT/tvcams.bin)

Source: the type 0x26 splines Cam<n>S (eye) and Cam<n>E
(look-at), n 0..9, of each route slot of GAME/AREAS/<AREA>.DYR. The night files (.NTR) hold the same
records. A route's slot is its place among its area's routes in ROUTES.INI (tools/route_all.py).
Both files are game data: private, never commit or publish them.

tvcams.bin holds each slot's first type 0x28 node as it is (the game's loader 0x8c07f3a0 takes the first):
"MTVC", u32 version 1, u32 circuits, u32 slots; per circuit char id[16], u32 slot; per slot u32 offset,
u32 length; then the node data.

flyby.bin layout, little endian: "MFLY", u32 version 2, u32 circuits, u32 slots; per circuit char id[16],
u32 slot, f32 PresentationDrawDistance, s32 cityGmt, char city[24], char area[32]; per slot u32 mask
(bit n = pair n present), 20 records of 148 bytes in the order Cam0S, Cam0E, .. Cam9E (zero where absent).
"""
import struct
import sys
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))
import area_routes  # noqa: E402
import dump_light_fog  # noqa: E402
import flyby_records  # noqa: E402
from area_sky import chunks

REC = 148


def tv_node(tree):
    """The slot's TV camera data: its first type 0x28 node, cut after the last record."""
    padded = tree + bytes(16)
    for off, kind, end in chunks(padded, root=0):
        if kind != 0x28:
            continue
        node = padded[off + 8:end]
        at = 4
        for _ in range(struct.unpack_from('<I', node, 0)[0]):
            kind_word, quads = struct.unpack_from('<I', node, at + 0x14)[0], struct.unpack_from('<I', node, at + 0x30)[0]
            if kind_word & 0xf > 2:
                raise ValueError('TV camera type %d: the game ports 0, 1 and 2' % kind_word)
            at += 0x34 + 32 * quads
        return bytes(node[:at])
    return struct.pack('<I', 0)


def location_names(raw):
    """Parse [CITY] and [AREA] Name/City/GMT strings from LOCATIONS.INI (unpacked)."""
    cities, areas, sec, cur = {}, {}, None, {}
    for line in dump_light_fog.unpak(raw).decode('latin-1').splitlines():
        s = line.strip()
        if not s or s.startswith(';'):
            continue
        if s.startswith('['):
            if sec == 'CITY' and 'Ident' in cur:
                cities[cur['Ident']] = (cur.get('Name', ''), int(cur.get('GMT', '0')))
            elif sec == 'AREA' and 'Ident' in cur:
                areas[cur['Ident']] = (cur.get('Name', ''), cur.get('City', ''))
            sec, cur = s.strip('[]'), {}
        elif '=' in s:
            k, v = s.split('=', 1)
            cur[k.strip()] = v.strip().strip('"')
    if sec == 'CITY' and 'Ident' in cur:
        cities[cur['Ident']] = (cur.get('Name', ''), int(cur.get('GMT', '0')))
    elif sec == 'AREA' and 'Ident' in cur:
        areas[cur['Ident']] = (cur.get('Name', ''), cur.get('City', ''))
    return cities, areas


def build(files):
    files = Path(files)
    areas_dir = files / 'GAME' / 'AREAS'
    routes = area_routes.definitions(dump_light_fog.unpak((areas_dir / 'ROUTES.INI').read_bytes()))
    loc_raw = (files / 'FRONTEND' / 'LOCATIONS.INI').read_bytes()
    _cities, areas = dump_light_fog.locations(loc_raw)
    city_names, area_names = location_names(loc_raw)
    presentation = {a['ident']: a['presentation_draw_distance'] for a in areas}
    circuits, slots, nodes, tv_circuits = [], [], [], []
    for area in sorted(presentation):
        area_disp, city_id = area_names.get(area, ('', ''))
        city_disp, city_gmt = city_names.get(city_id, ('', 0))
        city_b = city_disp.encode('latin-1')[:23]
        area_b = area_disp.encode('latin-1')[:31]
        trees = {index: tree for index, _off, tree in flyby_records.routes(areas_dir / (area + '.DYR'))}
        base = len(slots)
        for index in range(max(trees) + 1):
            mask, body = 0, bytearray(20 * REC)
            for n, pair in flyby_records.camera_pairs(trees.get(index, b'')).items() if index in trees else ():
                for side, (_at, rec) in enumerate(pair):
                    if len(rec) != REC or struct.unpack_from('<I', rec, 0x40)[0] != 2:
                        raise ValueError('%s slot %d Cam%d: not a two point record' % (area, index, n))
                    body[(2 * n + side) * REC:(2 * n + side + 1) * REC] = rec
                mask |= 1 << n
            slots.append(struct.pack('<I', mask) + bytes(body))
            nodes.append(tv_node(trees[index]) if index in trees else struct.pack('<I', 0))
        local = 0
        for route in routes:
            if route['Area'] != area:
                continue
            name = route['Ident'].encode('ascii')
            if len(name) > 15:
                raise ValueError('circuit id too long')
            if local in trees:
                circuits.append(struct.pack('<16sIfi24s32s', name, base + local, presentation[area],
                                            city_gmt, city_b, area_b))
                tv_circuits.append(struct.pack('<16sI', name, base + local))
            local += 1
    head = struct.pack('<4sIII', b'MFLY', 2, len(circuits), len(slots))
    tv_head = struct.pack('<4sIII', b'MTVC', 1, len(tv_circuits), len(nodes)) + b''.join(tv_circuits)
    offset, table = len(tv_head) + 8 * len(nodes), []
    for node in nodes:
        table.append(struct.pack('<II', offset, len(node)))
        offset += len(node)
    tv = tv_head + b''.join(table) + b''.join(nodes)
    return head + b''.join(circuits) + b''.join(slots), tv, len(circuits), len(slots)


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    data, tv, circuits, slots = build(sys.argv[1])
    (Path(sys.argv[2]) / 'flyby.bin').write_bytes(data)
    (Path(sys.argv[2]) / 'tvcams.bin').write_bytes(tv)
    print('flyby.bin: %d circuits, %d route slots, %d bytes; tvcams.bin: %d bytes' % (circuits, slots, len(data), len(tv)))


if __name__ == '__main__':
    main()
