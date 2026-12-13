"""Encode pixels as tiled PICA200 textures."""
import os
import struct
import zlib

FORMATS = {
    "rgba8": (0, 4, "rgba"),
    "rgba4": (2, 2, "rgba4"),
    "rgb565": (3, 2, "rgb565"),
    "rgba5551": (4, 2, "rgba5551"),
}


def mort(x, y):
    v = 0
    for b in range(4):          # only 3 bits of each are ever set inside an 8x8 tile
        v |= ((x >> b) & 1) << (2 * b)
        v |= ((y >> b) & 1) << (2 * b + 1)
    return v


def tile_index(x, y, w):
    return (((y >> 3) * (w >> 3)) + (x >> 3)) * 64 + mort(x & 7, y & 7)


def encode(fmt, w, h, rgba, premul=True):
    import tiles
    picafmt, bpp, _ = FORMATS[fmt]
    return picafmt, bpp, tiles.pack(rgba, w, h, picafmt, premul)


def write_tex(path, fmt, w, h, payload):
    picafmt, bpp, _ = FORMATS[fmt]
    crc = zlib.crc32(payload) & 0xFFFFFFFF
    hdr = b"TEXF" + struct.pack("<HHHHHHII", 1, picafmt, w, h, bpp, 1, len(payload), crc)
    assert len(hdr) == 24
    os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
    with open(path, "wb") as f:
        f.write(hdr + payload)
    return len(hdr) + len(payload)


def read_tex(path):
    d = open(path, "rb").read()
    magic = d[:4]
    if magic != b"TEXF":
        raise ValueError("%s: magic %r" % (path, magic))
    ver, picafmt, w, h, bpp, tiling, size, crc = struct.unpack_from("<HHHHHHII", d, 4)
    body = d[24:]
    if len(body) != size:
        raise ValueError("%s: payload %d != header %d" % (path, len(body), size))
    if zlib.crc32(body) & 0xFFFFFFFF != crc:
        raise ValueError("%s: crc mismatch" % path)
    return dict(ver=ver, picafmt=picafmt, w=w, h=h, bpp=bpp, tiling=tiling, payload=body)


def decode_tex(fmt, w, h, payload):
    """Inverse of encode(): payload -> RGBA8 (used by the validator)."""
    rgba = bytearray(w * h * 4)
    for y in range(h):
        for x in range(w):
            o = tile_index(x, y, w)
            j = (y * w + x) * 4
            if fmt == "rgba8":
                a, b, g, r = payload[o * 4:o * 4 + 4]
                rgba[j:j + 4] = bytes((r, g, b, a))
            else:
                v, = struct.unpack_from("<H", payload, o * 2)
                if fmt == "rgb565":
                    r, g, b = ((v >> 11) & 31) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31
                    a = 255
                elif fmt == "rgba5551":
                    b6, g6, r6 = (v >> 1) & 31, (v >> 6) & 31, (v >> 11) & 31
                    r, g, b = r6 * 255 // 31, g6 * 255 // 31, b6 * 255 // 31
                    a = 255 if v & 1 else 0
                else:
                    a, b6, g6, r6 = (v & 15), (v >> 4) & 15, (v >> 8) & 15, (v >> 12) & 15
                    r, g, b, a = [c * 255 // 15 for c in (r6, g6, b6, a)]
                rgba[j:j + 4] = bytes((r, g, b, a))
    return rgba
