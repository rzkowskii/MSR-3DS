#!/usr/bin/env python3
"""Write a small clean-room low-poly vehicle fallback in MSHM format.

The retail ASYNC stream's vertex/index grammar is still an open reverse-
engineering item.  The fallback keeps the loader/playtest usable while the
owner pack can still carry the source-derived model for later replacement.
"""
import argparse
import struct
from pathlib import Path


def emit(out, a, b, c, colour):
    out.append((a, b, c, colour))


def quad(out, a, b, c, d, colour):
    emit(out, a, b, c, colour)
    emit(out, a, c, d, colour)


def cap(out, ring, colour, reverse=False):
    for i in range(1, len(ring) - 1):
        tri = (ring[0], ring[i + 1], ring[i]) if reverse else (ring[0], ring[i], ring[i + 1])
        emit(out, *tri, colour)


def prism(out, z0, z1, w0, w1, y0, y1, colour):
    # Six-sided chamfered cross-section, swept along the car's Z axis.
    def ring(z, w, lo, hi):
        return [(-w, lo, z), (w, lo, z), (w * 1.08, lo + (hi - lo) * .28, z),
                (w * .72, hi, z), (-w * .72, hi, z), (-w * 1.08, lo + (hi - lo) * .28, z)]
    a, b = ring(z0, w0, y0, y1), ring(z1, w1, y0, y1)
    for i in range(6):
        quad(out, a[i], a[(i + 1) % 6], b[(i + 1) % 6], b[i], colour)
    cap(out, a, colour, reverse=True)
    cap(out, b, colour)


def wheel(out, x, z, colour):
    # Eight-sided wheel, axis along X; two rings make both sidewalls and tread.
    n = 8
    inner, outer = [], []
    for i in range(n):
        ang = 2.0 * 3.141592653589793 * i / n
        y, zz = 0.33 + .34 * __import__('math').cos(ang), z + .34 * __import__('math').sin(ang)
        inner.append((x - .11, y, zz)); outer.append((x + .11, y, zz))
    for i in range(n):
        quad(out, inner[i], inner[(i + 1) % n], outer[(i + 1) % n], outer[i], colour)
    cap(out, inner, colour, reverse=True)
    cap(out, outer, colour)


def write(path):
    tris = []
    body = (218, 66, 35, 255)
    highlight = (245, 104, 42, 255)
    glass = (58, 91, 112, 255)
    tyre = (24, 27, 30, 255)
    prism(tris, -2.0, -1.25, .78, .92, .12, .78, body)
    prism(tris, -1.25, .75, .92, .92, .12, .82, highlight)
    prism(tris, .75, 1.65, .92, .66, .12, .64, body)
    # Cabin and windscreen silhouette.
    prism(tris, -.62, .72, .68, .65, .72, 1.40, glass)
    prism(tris, .72, 1.18, .65, .45, .72, 1.32, glass)
    for x in (-.91, .91):
        for z in (-1.26, 1.20):
            wheel(tris, x, z, tyre)
    verts = []
    for a, b, c, colour in tris:
        verts.extend((a + colour, b + colour, c + colour))
    header = struct.pack("<4sHHIIII4sI", b"MSHM", 1, 0b110,
                         len(verts), len(verts), 16, 0, b"MSH1", 0)
    with Path(path).open("wb") as f:
        f.write(header)
        for x, y, z, r, g, b, a in verts:
            f.write(struct.pack("<3i4B", round(x * 262144), round(y * 262144),
                                round(z * 262144), r, g, b, a))
        f.write(struct.pack("<%dH" % len(verts), *range(len(verts))))
    print("wrote %s: %d triangles / %d corners" % (path, len(tris), len(verts)))


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("output")
    args = ap.parse_args()
    write(args.output)
