#!/usr/bin/env python3
"""Animated scenery of one area, from the owner's disc into <pack root>/effects/ (queue row V6).

  scenery_pack.py AREA PACKROOT [--files DIR]      AREA = SHIBUYA, "STJAMES 27", ... or ALL
                                                   (ALL writes PACKROOT/<AREA>/effects/)

Writes effects/scenery.bin (splines in their on-disc layout, the Train model as a triangle list) and the
textures prop_scenery_draw.c loads. Areas with nothing to show (Asakusa has train splines but no model;
Pacific has nothing) get no files.

Named texture flags word (reader 0x8c0d2b18): bit 31 = plain rows, then bit 30 ARGB4444, bit 29 RGB565,
neither ARGB1555. The upload 0x8c02badc twiddles the rows, so the file order is row by row. Bit 31 clear =
VQ (Shinjuku's red ClockHand, ARGB1555): ordinary twiddled VQ, no codebook swap.

Output is game data: keep it outside the repository.
"""
import argparse
import math
import struct
import sys
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))
sys.path.insert(0, str(TOOLS.parents[2] / 'scripts'))
import area_textures  # noqa: E402
import pica_tex  # noqa: E402
from area_sky import named  # noqa: E402
from area_to_msh import city_nodes, triangles  # noqa: E402
from scenery_paths import load, route_blocks, splines  # noqa: E402

AREAS = ('ASAKUSA', 'FINANCIAL', 'FISHERMANS', 'PACIFIC', 'SHIBUYA', 'SHINJUKU', 'STJAMES', 'TRAFALGAR',
         'WESTMINSTER')
KIND_TRAIN, KIND_PLANE, KIND_BIRDS, KIND_BIG, KIND_SMALL = 1, 2, 3, 4, 5
# flags -> (area_textures storage, its colour code, PICA format)
FORMATS = {0xc0000001: (3, 4, 'rgba4'), 0x80000001: (3, 1, 'rgba5551'), 0xa0000001: (3, 0, 'rgb565'),
           0x00000001: (0, 1, 'rgba5551')}


def scenery_splines(route_file):
    """(kind, raw spline bytes) of the first route block; every route of an area carries the same set."""
    _, _, block = next(iter(route_blocks(load(route_file))))
    found = list(splines(block))

    def raw(s):
        return block[s['block_offset']:s['block_offset'] + 68 + 40 * s['npoints']]

    out = [(KIND_TRAIN if s['type'] == 10 else KIND_PLANE if s['type'] == 12 else KIND_BIRDS, raw(s))
           for s in found if s['type'] in (10, 12, 16)]
    by_name = {s['name'].lower(): s for s in found}
    for suffix in ('', '1', '2', '3', '4'):      # 0x8c040140: both must exist with exactly 2 points
        big, small = by_name.get('clockbig' + suffix), by_name.get('clocksmall' + suffix)
        if big and small and big['npoints'] == 2 and small['npoints'] == 2:
            out += [(KIND_BIG, raw(big)), (KIND_SMALL, raw(small))]
    return out


def named_texture(data, name, output):
    off, end = named(data, 0x13, name)
    packet = data[off + 40:end]
    flags, x, y, w, h = struct.unpack_from('<5I', packet)
    storage, colour, fmt = FORMATS.get(flags, (None, None, None))
    size = w * h * 2 if storage == 3 else 2048 + w * h // 4
    if storage is None or (x, y) != (0, 0) or len(packet) != 20 + size:
        raise ValueError('unsupported texture packet %s flags %#x' % (name, flags))
    w, h, rgba = area_textures.decode((w, h, storage, colour, packet[20:]))
    _, _, payload = pica_tex.encode(fmt, w, h, rgba, premul=False)
    pica_tex.write_tex(str(output), fmt, w, h, payload)


def train_model(p_file):
    """The two material lists as EffectVertex records, in model space (node centre + vertex)."""
    off, end = named(p_file, 0x1f, 'Train')
    nodes = city_nodes(p_file[:end], off + 72)
    lists = [[], []]
    for centre, half, verts, strips in nodes:
        for strip in strips:
            if strip.material > 1:
                raise ValueError('unknown Train material word %#x' % strip.material)
            for tri in triangles([(centre, half, verts, [strip])], math.inf):
                for x, y, z, (u, v, argb, _) in tri:
                    lists[strip.material].append(struct.pack(
                        '<3f2h4B', x, y, z, round(u * 4096), round((1.0 - v) * 4096),
                        (argb >> 16) & 255, (argb >> 8) & 255, argb & 255, 255))
    return lists


def train_textures(t_file, effects, variant):
    off, end = named(t_file, 0x1f, 'Train')
    count, = struct.unpack_from('<I', t_file, off + 48)
    if count != 2:
        raise ValueError('expected 2 Train textures, found %d' % count)
    for i, entry in enumerate(area_textures.entries(t_file[:end], off + 72, count)):
        w, h, rgba = area_textures.decode(entry)
        fmt = area_textures.pica_format(rgba)
        _, _, payload = pica_tex.encode(fmt, w, h, rgba, premul=False)
        pica_tex.write_tex(str(effects / ('scenery_train%d_%s.tex' % (i, variant))), fmt, w, h, payload)


def export(area, pack, files):
    areas = Path(files) / 'GAME' / 'AREAS'
    found = scenery_splines(areas / (area + '.DYR'))
    t_files = {v: load(areas / ('%s.%sT' % (area, e))) for v, e in (('day', 'DY'), ('night', 'NT'))}
    model = [[], []]
    if any(k == KIND_TRAIN for k, _ in found):
        p_file = load(areas / (area + '.DYP'))
        try:
            named(p_file, 0x1f, 'Train')
        except ValueError:
            found = [(k, r) for k, r in found if k != KIND_TRAIN]    # 0x8c0512b2: no model, no trains
        else:
            model = train_model(p_file)
    if not found:
        print('%s: no animated scenery, nothing written' % area)
        return []
    kinds = {k for k, _ in found}
    effects = Path(pack) / 'effects'
    effects.mkdir(parents=True, exist_ok=True)
    blob = b'SCN1' + struct.pack('<3I', len(found), len(model[0]), len(model[1]))
    blob += b''.join(struct.pack('<2I', k, len(r)) + r for k, r in found)
    blob += b''.join(model[0]) + b''.join(model[1])
    (effects / 'scenery.bin').write_bytes(blob)
    for variant, data in t_files.items():
        if KIND_TRAIN in kinds:
            train_textures(data, effects, variant)
        if KIND_BIG in kinds:
            named_texture(data, 'ClockHand', effects / ('scenery_clockhand_%s.tex' % variant))
    if KIND_PLANE in kinds:
        named_texture(t_files['day'], 'Plane', effects / 'scenery_plane_day.tex')
        named_texture(t_files['night'], 'Plane0', effects / 'scenery_plane_night.tex')
        named_texture(t_files['day'], 'PlaneTrail', effects / 'scenery_planetrail.tex')
    if KIND_BIRDS in kinds:
        named_texture(t_files['day'], 'Bird', effects / 'scenery_bird.tex')
    counts = [sum(k == x for k, _ in found) for x in (KIND_TRAIN, KIND_PLANE, KIND_BIRDS, KIND_BIG)]
    print('%s: %d trains, %d planes, %d bird paths, %d clocks, train corners %d+%d' %
          (area, *counts, len(model[0]), len(model[1])))
    return found


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('area')
    ap.add_argument('pack', type=Path)
    ap.add_argument('--files', type=Path, required=True)
    a = ap.parse_args()
    area = a.area.split()[0].upper()
    if area == 'ALL':
        for name in AREAS:
            export(name, a.pack / name, a.files)
    elif area in AREAS:
        export(area, a.pack, a.files)
    else:
        raise SystemExit('unknown area ' + a.area)


if __name__ == '__main__':
    main()
