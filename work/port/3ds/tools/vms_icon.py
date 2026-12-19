"""Build the single-player VMS palette + bitmap locally. See qa/evidence/VMU-single-player.md."""
import hashlib
import struct
from pathlib import Path

import frontend_dump

FILE_NAME = "vms_icon.bin"
ART_BYTES = 32 + 512
ART_SHA256 = "b04c9d05c87f248a9db0a74feffb09d9f38015c600406ec905840daca313b0d6"
TGA_BYTES = 18 + 32 * 32 * 3
MAX_BYTES = TGA_BYTES + 26


def check(data):
    if len(data) != ART_BYTES or hashlib.sha256(data).hexdigest() != ART_SHA256:
        raise ValueError("single-player VMS palette or bitmap differs from the reference")


def read(path):
    with path.open("rb") as f:
        data = f.read(ART_BYTES + 1)
    check(data)
    return data


def convert(data):
    """SINGL.TGA is a bottom-up, uncompressed BGR image inside a Pak stream."""
    if len(data) > MAX_BYTES:
        raise ValueError("oversized SINGL.TGA")
    if data[:4] == b"Pak\x1b":
        if len(data) < 8 or int.from_bytes(data[4:7], "little") not in (TGA_BYTES, MAX_BYTES):
            raise ValueError("wrong SINGL.TGA expansion size")
        try:
            image, used = frontend_dump.unpak(data)
        except IndexError as error:
            raise ValueError("truncated SINGL.TGA") from error
        if used != len(data):
            raise ValueError("trailing bytes after SINGL.TGA stream")
        data = image
    if (len(data) not in (TGA_BYTES, MAX_BYTES)
            or struct.unpack_from("<3B2HB4H2B", data) != (0, 0, 2, 0, 0, 0, 0, 0, 32, 32, 24, 0)):
        raise ValueError("expected 32x32 bottom-up BGR24 SINGL.TGA")
    if len(data) == MAX_BYTES and not data.endswith(b"TRUEVISION-XFILE.\0"):
        raise ValueError("invalid TGA footer")

    # 0x8c01b054 visits pixels top to bottom, assigning indices on first use.
    palette = {}
    bitmap = bytearray(512)
    for y in range(32):
        for x in range(32):
            pos = 18 + 3 * ((31 - y) * 32 + x)
            b, g, r = data[pos:pos + 3]
            colour = 0xf000 | ((r >> 4) << 8) | ((g >> 4) << 4) | (b >> 4)
            index = palette.setdefault(colour, len(palette))
            if index >= 16:
                raise ValueError("SINGL.TGA has more than 16 colours")
            bitmap[16 * y + x // 2] |= index << (0 if x & 1 else 4)
    if len(palette) != 16:
        raise ValueError("SINGL.TGA palette incomplete")
    art = struct.pack("<16H", *palette) + bitmap
    check(art)
    return art


def install(root, disc_root):
    """A missing image in a partial extraction leaves the old blank-icon fallback."""
    src = Path(disc_root) / "IMAGES" / "SINGL.TGA"
    dst = Path(root) / FILE_NAME
    if not src.exists():
        if dst.exists():
            read(dst)
        return
    with src.open("rb") as f:
        art = convert(f.read(MAX_BYTES + 1))
    if dst.exists():
        read(dst)
        return
    with dst.open("xb") as f:
        f.write(art)
    print(f"Added single-player VMU icon to {dst}")
