#!/usr/bin/env python3
"""Scenery light sprites of one area, from the owner's disc into <pack root>/effects/ (queue row V2).

  lights_pack.py AREA PACKROOT [--files DIR]      AREA = SHIBUYA, "STJAMES 27", ... or ALL
                                                  (ALL writes PACKROOT/<AREA>/effects/)

PACKROOT is a circuit pack folder (for a day+night pack: its top folder, not night/). Writes
  effects/lights_day.bin    lights_night.bin   the four lists of the area P file, records as on disc
  effects/light_day.tex     LightSpriteDay, only where the area has it (else no day files: the original draws
                            nothing by day there)
  effects/light_night.tex   LightSpriteGlow
  effects/light_night_bar.tex  LightGlow2, where present (the bar glows of list B)

Loader 0x8c0761a2. The textures are ordinary twiddled VQ
or plain rows with no codebook swap (the retail video memory holds Fisherman's
Wharf's LightSpriteGlow byte for byte as on disc).

lights_<variant>.bin: 'LGT1', u32 count[4] (A, B, C, D), then the records: 24 bytes, list C 48.

Output is game data: keep it outside the repository.
"""
import argparse
import math
import struct
import sys
from pathlib import Path

sys.dont_write_bytecode = True
TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))
sys.path.insert(0, str(TOOLS.parents[2] / 'scripts'))
import area_textures  # noqa: E402
import pica_tex  # noqa: E402
from area_sky import chunks, named  # noqa: E402
from scenery_paths import load  # noqa: E402

AREAS = ('ASAKUSA', 'FINANCIAL', 'FISHERMANS', 'PACIFIC', 'SHIBUYA', 'SHINJUKU', 'STJAMES', 'TRAFALGAR',
         'WESTMINSTER')
LISTS = (('A', 0x04, 24), ('B', 0x08, 24), ('C', 0x0c, 48), ('D', 0x14, 24))
MAXIMUM = 4096
# named texture flags -> (area_textures storage, its colour code)
FORMATS = {0x00000001: (0, 1), 0x20000001: (0, 0), 0xa0000001: (3, 0)}


def light_lists(p_file):
    """The raw records of lists A to D from the area's one type-0x20 chunk."""
    found = [(off, end) for off, kind, end in chunks(p_file) if kind == 0x20]
    if len(found) != 1:
        raise ValueError('expected exactly one landscape chunk')
    off, end = found[0]
    data = off + 8
    out = []
    for name, field, size in LISTS:
        if data + field + 4 > end:
            raise ValueError('truncated landscape header')
        relative, = struct.unpack_from('<I', p_file, data + field)
        if not relative:
            out.append(b'')
            continue
        at = data + field + relative
        if at + 4 > end:
            raise ValueError('light list %s outside its chunk' % name)
        count, = struct.unpack_from('<I', p_file, at)
        records = p_file[at + 4:at + 4 + count * size]
        if count > MAXIMUM or at + 4 + count * size > end:
            raise ValueError('light list %s: bad count %d' % (name, count))
        points = 4 if name == 'C' else 2 if name == 'B' else 1
        for i in range(count):
            xyz = struct.unpack_from('<%df' % (3 * points), records, i * size)
            if not all(math.isfinite(v) and abs(v) < 1e5 for v in xyz):
                raise ValueError('light list %s: record %d is not a position' % (name, i))
        out.append(bytes(records))
    return out


def image(lists):
    return b'LGT1' + struct.pack('<4I', *(len(r) // size for r, (_, _, size) in zip(lists, LISTS))) + b''.join(lists)


def texture(t_file, name):
    """(width, height, rgba) of a named texture, or None when the area does not have it."""
    try:
        off, end = named(t_file, 0x13, name)
    except ValueError:
        return None
    packet = t_file[off + 40:end]
    flags, x, y, w, h = struct.unpack_from('<5I', packet)
    storage, colour = FORMATS.get(flags, (None, None))
    if storage is None or (x, y) != (0, 0) or w != h or len(packet) != 20 + (w * h * 2 if storage == 3 else
                                                                            2048 + w * h // 4):
        raise ValueError('unsupported texture packet %s flags %#x' % (name, flags))
    return area_textures.decode((w, h, storage, colour, packet[20:]))


def write_texture(decoded, fmt, path):
    w, h, rgba = decoded
    _, _, payload = pica_tex.encode(fmt, w, h, rgba, premul=False)
    pica_tex.write_tex(str(path), fmt, w, h, payload)


def export(area, pack, files):
    areas = Path(files) / 'GAME' / 'AREAS'
    out = {}  # file name -> bytes or (format, decoded texture); everything is read before anything is written
    for variant, ext in (('day', 'DY'), ('night', 'NT')):
        lists = light_lists(load(areas / ('%s.%sP' % (area, ext))))
        t_file = load(areas / ('%s.%sT' % (area, ext)))
        if variant == 'day':
            sprite = texture(t_file, 'LightSpriteDay')
            if sprite and lists[0]:
                out['lights_day.bin'] = image(lists)
                out['light_day.tex'] = ('rgba5551', sprite)  # cut-out: one bit of alpha
        elif any(lists):
            sprite = texture(t_file, 'LightSpriteGlow')
            if not sprite and (lists[0] or lists[3]):
                raise ValueError(area + ': night lights without a LightSpriteGlow texture')
            out['lights_night.bin'] = image(lists)
            if sprite:
                out['light_night.tex'] = ('rgb565', sprite)  # added with src ONE: alpha plays no part
            bar = texture(t_file, 'LightGlow2')
            if bar:
                out['light_night_bar.tex'] = ('rgb565', bar)
    effects = Path(pack) / 'effects'
    if out:
        effects.mkdir(parents=True, exist_ok=True)
    for name, value in out.items():
        if isinstance(value, bytes):
            (effects / name).write_bytes(value)
        else:
            write_texture(value[1], value[0], effects / name)
    counts = {name: struct.unpack_from('<4I', value, 4) for name, value in out.items() if isinstance(value, bytes)}
    print('%s: %s' % (area, ', '.join('%s A/B/C/D %d/%d/%d/%d' % (k, *v) for k, v in counts.items()) or
                      'no lights, nothing written'))
    return sorted(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('area')
    ap.add_argument('pack', type=Path)
    ap.add_argument('--files', type=Path, required=True)
    args = ap.parse_args()
    if args.area == 'ALL':
        for area in AREAS:
            export(area, args.pack / area, args.files)
        return
    area = args.area.split(' ', 1)[0]
    if area not in AREAS:
        ap.error('unknown area %r' % args.area)
    export(area, args.pack, args.files)


if __name__ == '__main__':
    main()
