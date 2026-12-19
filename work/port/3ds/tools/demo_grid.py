"""Optional AI fields for public DEMOS.INI races (E24 section 2).

The shared car pack supplies a G row per paint and roof. Older and small
packs keep their existing demo fallback. Do not alter frontend.msrfe or
save catalogue identifiers when adding these fields.
"""
from pathlib import Path

import car_paint
import frontend_dump as fd

FILE_NAME = 'demo_grid.txt'
MAX_BYTES = 8192


def _catalog(frontend):
    rows = [s.split('\t') for s in frontend.decode('latin1').split('\n')]
    demos = [r[1:] for r in rows if r[0] == 'D']
    cars = {int(r[1]): r[2] for r in rows if r[0] == 'J'}
    paints = {(r[3], int(r[4])) for r in rows if r[0] == 'G' and len(r) == 7 and r[6] == 'shared'}
    return demos, cars, paints


def _public(demos):
    return [(i, d) for i, d in enumerate(demos) if not d[0].startswith('TESTING')]


def _number(s, low, high):
    n = int(s)
    if str(n) != s or not low <= n <= high:
        raise ValueError(f'demo field outside {low}..{high}')
    return n


def check(data, frontend):
    demos, cars, paints = _catalog(frontend)
    if len(data) > MAX_BYTES or not data.endswith(b'\n') or any(c < 32 and c not in (9, 10) for c in data):
        raise ValueError('invalid demo field text')
    lines = iter(data[:-1].decode('latin1').split('\n'))
    if next(lines, '') != 'MSRDEMO1':
        raise ValueError('invalid demo header')
    n = 0
    for i, demo in _public(demos):
        row = next(lines, '').split('\t')
        if len(row) != 8 or row[:5] != ['D', str(i), *demo]:
            raise ValueError(f'demo {i} differs from frontend')
        count = _number(row[7], 1, 6)
        _number(row[5], -1, count - 1)
        _number(row[6], 0, 1)
        for _ in range(count):
            cell = next(lines, '').split('\t')
            if len(cell) != 5 or cell[0] != 'C' or not 1 <= len(cell[4]) <= 15:
                raise ValueError(f'demo {i} invalid car or plate')
            if (cars.get(_number(cell[1], 0, 63)) != cell[2] or
                    (cell[2], _number(cell[3], 0, 12)) not in paints):
                raise ValueError(f'demo {i} car or paint missing from pack')
        n += 1
    if not n or next(lines, '') != f'END\t{n}' or next(lines, None) is not None:
        raise ValueError('incomplete or trailing demo data')
    return n


def build(disc, frontend):
    """Return the optional file, or None if the pack lacks a required vehicle."""
    demos, cars, paints = _catalog(frontend)
    if not paints or not cars or not _public(demos):
        return None
    def sections(name, kind):
        return [s['kv'] for s in fd.parse_ini(disc.read(name).decode('latin1')) if s['name'] == kind]

    names = [dict(s)['Ident'] for s in sections('CARS.INI', 'CAR')]
    opponents = {r['Name']: r for r in map(dict, sections('OPPONENTS.INI', 'OPPONENT'))}
    definitions = sections('DEMOS.INI', 'DEMO')
    if len(definitions) != len(demos):
        raise ValueError('demo count differs from owner disc')
    colours = {}
    out = ['MSRDEMO1']
    for i, demo in _public(demos):
        pairs = definitions[i]
        spec = dict(pairs)
        if [spec['Name'], spec['Circuit'], spec.get('Timeout', '90')] != demo:
            raise ValueError(f'demo {i} differs from owner disc')
        grid = [opponents[v] for k, v in pairs if k.lower() == 'opponent']
        out.append('\t'.join(['D', str(i), *demo, spec['ViewedCar'], spec['Multiplayer'], str(len(grid))]))
        for opponent in grid:
            ident = opponent['Car']
            index = names.index(ident)
            if ident not in colours:
                colours[ident] = [label.casefold() for label, _ in car_paint.read_colours(disc.read('CARS.INI'), ident)]
            paint = colours[ident].index(opponent['Colour'].casefold())
            if (ident, paint) not in paints:
                return None
            out.append('\t'.join(['C', str(index), ident, str(paint), opponent['Numberplate']]))
    out.append(f'END\t{len(_public(demos))}')
    data = ('\n'.join(out) + '\n').encode('latin1')
    check(data, frontend)
    return data


def install(root, disc):
    """Populate the sidecar in a fresh pack before stamping it."""
    frontend = (Path(root) / 'frontend.msrfe').read_bytes()
    path = Path(root) / FILE_NAME
    data = build(disc, frontend)
    if data is None:
        if path.exists():
            raise ValueError('old demo grid does not belong in this pack')
        return
    path.write_bytes(data)
    print(f'Added {check(data, frontend)} public demo fields to {path}')
