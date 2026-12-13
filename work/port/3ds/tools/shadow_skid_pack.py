#!/usr/bin/env python3
"""Export the owner's Shadow and Tread textures from GAME/OTHER/COMMON.GHD to <pack>/effects/.

  python3 shadow_skid_pack.py INPUT_ROOT/work/files/GAME/OTHER/COMMON.GHD PACK_ROOT

Game data: never put the output in the worktree.
Shadow is ordinary twiddled PowerVR VQ with no codebook swap (the loader's swap and the upload's swap
cancel); Tread is 32x32 linear rows. Both RGB565, row 0 first (the draw code uses v = 1 - source v)."""
import argparse
import hashlib
import struct
import sys
from pathlib import Path
sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
import area_sky
import area_textures
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'scripts'))
import pica_tex

# name -> (file, chunk flags, side, area_textures storage code, pixel bytes, sha256)
TEXTURES = {
    'Shadow': ('shadow.tex', 0x20000001, 128, 0, 6144,
               'e411edaeb840b11d4d47b8f8b57e849de609d41d9685cac56ec78d8d68224059'),
    'Tread': ('tread.tex', 0xa0000001, 32, 3, 2048,
              '7a7cb11386396812873677b6501e6ae5f23a6ac57171f7adac22d60a1065aaf2'),
    'BeamTest': ('beam.tex', 0x20000001, 128, 0, 6144,
                 'e59262e667240f4f8272063fe89a810f2984a8f85d12765b17798416a4f47bd6'),
}


def decode(common, name):
    _, flags, side, storage, length, digest = TEXTURES[name]
    packet = area_sky.texture_packet(common, name)
    if len(packet) < 20 + length:
        raise ValueError(name + ': truncated texture chunk')
    got, _, _, w, h = struct.unpack_from('<5I', packet)
    pixels = packet[20:20 + length]
    if (got, w, h) != (flags, side, side) or hashlib.sha256(pixels).hexdigest() != digest:
        raise ValueError(name + ': not the texture of the verified disc')
    return area_textures.decode((w, h, storage, 0, pixels))


def export(common, pack):
    out = pack / 'effects'
    decoded = {name: decode(common, name) for name in TEXTURES}  # all checked before anything is written
    out.mkdir(parents=True, exist_ok=True)
    for name, (w, h, rgba) in decoded.items():
        _, _, payload = pica_tex.encode('rgb565', w, h, rgba, premul=False)
        pica_tex.write_tex(out / TEXTURES[name][0], 'rgb565', w, h, payload)
        print('%s %dx%d -> %s' % (name, w, h, out / TEXTURES[name][0]))


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('common', type=Path)
    ap.add_argument('pack', type=Path)
    args = ap.parse_args()
    export(args.common.read_bytes(), args.pack)
