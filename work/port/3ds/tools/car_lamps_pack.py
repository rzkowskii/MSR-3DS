#!/usr/bin/env python3
"""Car lamp positions of every car, the per-car-slot lamp table and the glow texture, from the owner's disc
into <pack root>/effects/.

  car_lamps_pack.py PACKROOT [--files DIR]      DIR is the extracted disc folder

PACKROOT is the pack's top folder. Writes effects/car_lamps.bin and effects/flare.tex (FLARE002).
A car file holds its spec block (u32 size 0x17c, then the block) first;
the lamps are at +0xfc (head), +0x108 (tail), +0x138 (brake), +0x150 (reverse), the lamp flags at +0x174
(the loader ORs in one bit per lamp slot that has a position).

car_lamps.bin: 'LMP1', u32 cars, 6 x (f32 size, f32 aspect, u32 head colour), u8 streak tint[4], then per car
char id[24], f32 lamp[4][3], u32 flags.

Output is game data: keep it outside the repository.
"""
import argparse
import hashlib
import math
import struct
import sys
from pathlib import Path

sys.dont_write_bytecode = True
TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))
sys.path.insert(0, str(TOOLS.parents[2] / 'scripts'))
import area_sky  # noqa: E402
import area_textures  # noqa: E402
import pica_tex  # noqa: E402
from scenery_paths import load  # noqa: E402

EXECUTABLE_SHA = '7780f031bc7124dd68e2b411daf5e6fb636589ab4ea9b36427531d95517d9888'
SLOT_TABLE, SLOTS, BASE = 0x8c114a00, 6, 0x8c010000
LAMPS = (0xfc, 0x108, 0x138, 0x150)
SPEC = 0x17c
# nine lamp slots of the spec from +0xf0, 12 bytes each, and the flag bit the loader gives each
SLOT_BITS = tuple((0xf0 + 12 * i, bit) for i, bit in enumerate(
    (0x80000000, 0x40000000, 0x00800000, 0x20000000, 0x10000000, 0x08000000, 0x04000000, 0x02000000, 0x01000000)))


def car_record(name, data):
    if len(data) < 4 + SPEC or struct.unpack_from('<I', data)[0] != SPEC:
        raise ValueError(name + ': no car spec block')
    spec = data[4:4 + SPEC]
    positions = [v for at in LAMPS for v in struct.unpack_from('<3f', spec, at)]
    if not all(math.isfinite(v) and abs(v) < 20 for v in positions):
        raise ValueError(name + ': lamp positions out of range')
    encoded = name.encode('ascii')
    if len(encoded) >= 24:
        raise ValueError(name + ': id too long')
    # the loader (0x8c0349f0..0x8c034baa) adds a bit per lamp slot whose x + y + z is not zero
    flags, = struct.unpack_from('<I', spec, 0x174)
    for at, bit in SLOT_BITS:
        if sum(struct.unpack_from('<3f', spec, at)) != 0.0:
            flags |= bit
    return struct.pack('<24s12fI', encoded, *positions, flags)


def packet(common, name, side):
    chunk = area_sky.texture_packet(common, name)
    flags, _, _, w, h = struct.unpack_from('<5I', chunk)
    length = 2048 + side * side // 4
    if (flags, w, h) != (0x20000001, side, side) or len(chunk) < 20 + length:
        raise ValueError(name + ': unexpected texture packet')
    return area_textures.decode((w, h, 0, 0, chunk[20:20 + length]))


def export(pack, files):
    files = Path(files)
    executable = (files / 'MSR.BIN').read_bytes()
    if hashlib.sha256(executable).hexdigest() != EXECUTABLE_SHA:
        raise ValueError('not the verified executable')
    common = (files / 'GAME' / 'OTHER' / 'COMMON.GHD').read_bytes()
    cars = [car_record(path.stem, load(path)) for path in sorted((files / 'GAME' / 'CARS').glob('*.HRD'))]
    if not cars:
        raise ValueError('no car files')
    table = executable[SLOT_TABLE - BASE:SLOT_TABLE - BASE + 12 * SLOTS]
    # the streaks sample the middle of the Shadow texture, so only that value is kept
    w, h, rgba = packet(common, 'Shadow', 128)
    middle = [4 * (y * w + x) for y in (h // 2 - 1, h // 2) for x in (w // 2 - 1, w // 2)]
    tint = bytes(sum(rgba[at + c] for at in middle) // 4 for c in range(3)) + b'\xff'
    width, height, glow = packet(common, 'FLARE002', 64)

    effects = Path(pack) / 'effects'
    effects.mkdir(parents=True, exist_ok=True)
    (effects / 'car_lamps.bin').write_bytes(b'LMP1' + struct.pack('<I', len(cars)) + table + tint + b''.join(cars))
    _, _, payload = pica_tex.encode('rgb565', width, height, glow, premul=False)  # added with src ONE
    pica_tex.write_tex(str(effects / 'flare.tex'), 'rgb565', width, height, payload)
    print('car lamps: %d cars -> %s' % (len(cars), effects))
    return len(cars)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('pack', type=Path)
    ap.add_argument('--files', type=Path, required=True)
    args = ap.parse_args()
    export(args.pack, args.files)


if __name__ == '__main__':
    main()
