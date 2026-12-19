#!/usr/bin/env python3
"""Decode owner-supplied ROUTES definitions and point records.

Coordinates are retained verbatim and converted to X/Z at 0.5 units per integer,
as the retained MSR reader does. The eight auxiliary pairs remain uninterpreted.
"""
import argparse
import json
import math
import struct
from pathlib import Path


def definitions(data):
    routes = []
    current = None
    for line in data.decode('latin1').splitlines():
        line = line.strip()
        if not line or line.startswith(';'):
            continue
        if line == '[ROUTE]':
            current = {}
            routes.append(current)
        elif '=' in line and current is not None:
            key, value = (s.strip() for s in line.split('=', 1))
            if key in current:
                raise ValueError('duplicate route field')
            current[key] = value
        else:
            raise ValueError('unexpected route definition syntax')
    seen = set()
    for route in routes:
        if not all(k in route for k in ('Ident', 'Name', 'Area', 'Length', 'Time')):
            raise ValueError('incomplete route definition')
        if route['Ident'] in seen:
            raise ValueError('duplicate route identity')
        seen.add(route['Ident'])
        for key in ('Length', 'Time'):
            route[key] = float(route[key])
            if not math.isfinite(route[key]) or route[key] < 0:
                raise ValueError('invalid route numeric field')
    if not routes or len(routes) > 4096:
        raise ValueError('invalid route count')
    return routes


def point_records(data, count):
    offset, records = 0, []
    for _ in range(count):
        if offset + 4 > len(data):
            raise ValueError('truncated route point header')
        n, = struct.unpack_from('<I', data, offset)
        if n > 4096 or offset + 4 + 4*(n+8) > len(data):
            raise ValueError('invalid route point extent')
        offset += 4
        pairs = [struct.unpack_from('<hh', data, offset+i*4) for i in range(n+8)]
        offset += 4*(n+8)
        records.append({'points': pairs[:n], 'auxiliary_pairs': pairs[n:]})
    if offset != len(data):
        raise ValueError('unconsumed route point bytes')
    return records


def load_routes(ini, pts):
    routes = definitions(ini)
    for route, record in zip(routes, point_records(pts, len(routes))):
        route.update(record)
        route['world_points'] = [(x * 0.5, 0.0, z * 0.5) for x, z in record['points']]
    return routes


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('definitions', type=Path)
    ap.add_argument('points', type=Path)
    ap.add_argument('output', type=Path)
    ap.add_argument('--selected-route', default='STJAMES 01')
    ap.add_argument('--runtime-output', type=Path)
    args = ap.parse_args()
    routes = load_routes(args.definitions.read_bytes(), args.points.read_bytes())
    if args.runtime_output:
        selected = next((r for r in routes if r['Ident'] == args.selected_route), None)
        if not selected or len(selected['world_points']) < 2:
            raise ValueError('selected route has no usable point loop')
        args.runtime_output.write_text('MSRRT1\n%d\n' % len(selected['world_points']) +
            ''.join('%.1f %.1f\n' % (x, z) for x, _, z in selected['world_points']), encoding='utf-8', newline='\n')
    args.output.write_text(json.dumps({'schema': 'msr3ds.route-research/1',
        'coordinate_scope': 'X/Z signed pairs scaled by 0.5, zero Y; static reader evidence FUN_8c0199a6',
        'routes': routes}, indent=2) + '\n')
    print('%d route definitions and point records decoded' % len(routes))


if __name__ == '__main__':
    main()
