#!/usr/bin/env python3
"""Export the original MSR frontend backgrounds (disc ASYNC/PIC_*.IMG) as 3DS-native textures.

Retail art: output stays local and untracked (never commit, never publish).

  frontend_bg_pack.py OUT_DIR [--disc DIR] [--only NAME[,NAME]]

Per PIC_X.IMG writes OUT_DIR/PIC_X.b.msbg (bottom, 320x240) and PIC_X.t.msbg (top, 400x240).
Install on the SD card under sdmc:/3ds/msr3ds/bg/.

.msbg: "MSBG", u16 w, u16 h (visible size), u16 texW, u16 texH (512x256), then texW*texH RGB565 LE
texels, image in the last h stored rows (top row first), 8x8 tiles in row-major order with Morton order inside a tile
(x bit i -> bit 2i, y bit i -> bit 2i+1): the C3D_Tex GPU_RGB565 layout, so the loader just copies.

IMG layout (CHECKED against captures, recon 5 Dec 2026): u32 npages(5); per page u8 index, u8 fmt
(0=RGB565), u32 w, u32 h (256), PVR-twiddled u16 pixels. 640x480 composition: row0 p0@0 p1@256 p2 left
128 cols@512; row1 p3@0 p4@256 p2 right 128 cols (rows 0-223)@512.
"""
import os
from pathlib import Path
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "scripts"))
import tiles


def pages(path):
    raw = Path(path).read_bytes()
    stride = 10 + 256 * 256 * 2
    if len(raw) != 4 + 5 * stride or struct.unpack_from("<I", raw)[0] != 5:
        raise ValueError(f"Expected five image pages in {path}")
    chunks = []
    for start in range(4, len(raw), stride):
        idx, fmt, w, h = struct.unpack_from("<BBII", raw, start)
        if fmt != 0 or w != 256 or h != 256:
            raise ValueError(f"Unexpected background page {idx} in {path}")
        chunks.append(raw[start + 10:start + stride])
    return b"".join(chunks)


def pack(data, width):
    return struct.pack("<4sHHHH", b"MSBG", width, 240, 512, 256) + tiles.backdrop(data, width)


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    out, disc, only = Path(argv[1]), None, None
    if "--disc" in argv:
        disc = argv[argv.index("--disc") + 1]
    if "--only" in argv:
        only = set(argv[argv.index("--only") + 1].split(","))
    if not disc:
        raise ValueError("Specify --disc followed by the extracted files directory")
    out.mkdir(parents=True, exist_ok=True)
    src = os.path.join(disc, "ASYNC")
    for name in sorted(os.listdir(src)):
        if not (name.startswith("PIC_") and name.endswith(".IMG")):
            continue
        stem = name[:-4]
        if only and stem not in only:
            continue
        data = pages(os.path.join(src, name))
        (out / (stem + ".b.msbg")).write_bytes(pack(data, 320))
        (out / (stem + ".t.msbg")).write_bytes(pack(data, 400))
        print(stem)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
