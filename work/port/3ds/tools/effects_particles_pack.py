#!/usr/bin/env python3
"""Export the owner's Smoke, Smoke2, Smoke3 and RainDrop textures from GAME/OTHER/COMMON.GHD to <pack>/effects/.

  python3 effects_particles_pack.py INPUT_ROOT/work/files/GAME/OTHER/COMMON.GHD PACK_ROOT

Game data: never put the output in the worktree. The smoke textures are mip-mapped PowerVR VQ RGB565
(0x30000001, KM_TEXTURE_VQ_MM), exported as TEXF v2 with all authored levels through 8x8 (64->32->16->8);
RainDrop is 16x16 ARGB1555 stored as linear rows and twiddled at upload (0x80000001, non-mipmapped TEXF v1).
All four are drawn additively, where the PowerVR ignores texture alpha, so they are packed as RGB565."""
import argparse
import hashlib
import struct
import sys
import zlib
from pathlib import Path
sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
import area_sky
import area_textures
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'scripts'))
import pica_tex

TEXF_HEADER = struct.Struct('<4s6H2I')

# name -> (file, chunk flags, side, area_textures (flags, colour), pixel bytes, sha256)
TEXTURES = {
    'Smoke': ('smoke.tex', 0x30000001, 64, (0x2000, 0), 3416,
              'f64871e28ed85b160005a45ff62d112a1c934eff04afc605544af5d352a75ace'),
    'Smoke2': ('smoke2.tex', 0x30000001, 64, (0x2000, 0), 3416,
               'a018fda42e462d7f7c1560fe6d2802df827664ae5791ef3daaae8c34b531bfbe'),
    'Smoke3': ('smoke3.tex', 0x30000001, 64, (0x2000, 0), 3416,
               '7814e3c793f266ec8d7047b7486ad2d8b57a7d3de19a1175297f91c4549f114d'),
    'RainDrop': ('raindrop.tex', 0x80000001, 16, (3, 1), 512,
                 '2674d372ac37ff821a01b325ffeb296787bb70c53a83dc0f1cb999099de34a66'),
}


def decode_levels(common, name):
    """Return [(w, h, rgba), ...] for all authored mip levels through 8x8 (V14)."""
    _, flags, side, (storage, colour), length, digest = TEXTURES[name]
    packet = area_sky.texture_packet(common, name)
    if len(packet) < 20 + length:
        raise ValueError(name + ': truncated texture chunk')
    got, _, _, w, h = struct.unpack_from('<5I', packet)
    pixels = packet[20:20 + length]
    if (got, w, h) != (flags, side, side) or hashlib.sha256(pixels).hexdigest() != digest:
        raise ValueError(name + ': not the texture of the verified disc')
    entry = (w, h, storage, colour, pixels)
    n_levels = area_textures.vq_level_count(entry) if storage == 0x2000 else 1
    return [area_textures.decode(entry, level) for level in range(n_levels)]


def decode(common, name):
    return decode_levels(common, name)[0]


def write_mip_tex(path, fmt, levels):
    w, h = levels[0][0], levels[0][1]
    picafmt, bpp, base = pica_tex.encode(fmt, w, h, levels[0][2], premul=False)
    if len(levels) == 1:
        pica_tex.write_tex(path, fmt, w, h, base)
        return
    chain = [base] + [pica_tex.encode(fmt, lw, lh, lrgba, premul=False)[2] for lw, lh, lrgba in levels[1:]]
    payload = b''.join(chain)
    Path(path).write_bytes(
        TEXF_HEADER.pack(b'TEXF', 2, picafmt, w, h, bpp, 1, len(payload), zlib.crc32(payload) & 0xFFFFFFFF) + payload)


def export(common, pack):
    out = pack / 'effects'
    decoded = {name: decode_levels(common, name) for name in TEXTURES}  # all checked before anything is written
    out.mkdir(parents=True, exist_ok=True)
    for name, levels in decoded.items():
        w, h, _ = levels[0]
        write_mip_tex(out / TEXTURES[name][0], 'rgb565', levels)
        print('%s %dx%d (levels=%d) -> %s' % (name, w, h, len(levels), out / TEXTURES[name][0]))


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('common', type=Path)
    ap.add_argument('pack', type=Path)
    args = ap.parse_args()
    export(args.common.read_bytes(), args.pack)
