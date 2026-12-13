#!/usr/bin/env python3
"""Convert a user-supplied decoded MSR area P file to a bounded MSHM scene.

The area decoder is deliberately small and data-only: it follows the verified
type-0x20 city-node grammar, keeps triangle-strip winding and per-corner ARGB
colour/UV data, and emits a spatial window suitable for the 3DS bring-up.
Retail files stay outside the repository; this tool only consumes a path the
owner provides at conversion time.
"""
import argparse
import math
import struct
from pathlib import Path

class Strip(list):
    """Entries plus the original material word, including render flags."""
    def __init__(self, material):
        super().__init__()
        self.material = material

def city_nodes(data, root=0x80, root_only=False, info=None):
    """Nodes in the file's pre-order. info, if given, receives one (offset, depth, flag byte) per node."""
    out = []
    seen = set()

    def visit(offset, depth=0):
        while offset:
            if depth > 128 or offset in seen:
                raise ValueError("cyclic or excessively deep city tree")
            seen.add(offset)
            if offset < 0 or offset + 48 > len(data):
                raise ValueError("node header outside file at %#x" % offset)
            nxt, child = struct.unpack_from("<iI", data, offset)
            centre = struct.unpack_from("<3f", data, offset + 8)
            half = struct.unpack_from("<3f", data, offset + 24)
            if not all(math.isfinite(x) for x in (*centre, *half)) or any(x < 0 for x in half):
                raise ValueError("invalid city bounds")
            flags, pad = data[offset + 36], data[offset + 37]
            nv, ns = struct.unpack_from("<HH", data, offset + 38)
            vbase = offset + 48 + pad
            if vbase + 16 * nv > len(data):
                raise ValueError("vertices outside file at %#x" % offset)
            verts = [struct.unpack_from("<4f", data, vbase + 16 * i) for i in range(nv)]
            strips = []
            cursor = vbase + 16 * nv
            if flags & 0x40:
                raise ValueError("pointer-form city node at %#x is not supported" % offset)
            for _ in range(ns):
                if cursor + 8 > len(data):
                    raise ValueError("strip header outside file at %#x" % cursor)
                count, material = struct.unpack_from("<II", data, cursor)
                cursor += 8
                if count > (len(data) - cursor) // 16:
                    raise ValueError("strip entries outside file")
                entries = Strip(material)
                for _ in range(count):
                    u, v, colour, index = struct.unpack_from("<ffII", data, cursor)
                    cursor += 16
                    if index >= nv:
                        raise ValueError("strip index %d >= %d" % (index, nv))
                    entries.append((u, v, colour, index))
                strips.append(entries)
            out.append((centre, half, verts, strips))
            if info is not None:
                info.append((offset, depth, flags))
            if child:
                visit(offset + child, depth + 1)
            if root_only and depth == 0:
                break
            offset = offset + nxt if nxt else 0

    visit(root)
    return out


def in_window(centre, half, radius):
    cx, _, cz = centre
    hx, _, hz = half
    return not (cx + hx < -radius or cx - hx > radius or cz + hz < -radius or cz - hz > radius)


def triangles(nodes, radius):
    for centre, half, verts, strips in nodes:
        if not in_window(centre, half, radius):
            continue
        cx, cy, cz = centre
        for entries in strips:
            for j in range(2, len(entries)):
                a, b, c = j - 2, j - 1, j
                if j & 1:
                    a, b = b, a
                ea, eb, ec = entries[a], entries[b], entries[c]
                if len({ea[3], eb[3], ec[3]}) < 3:
                    continue
                yield (cx + verts[ea[3]][0], cy + verts[ea[3]][1], cz + verts[ea[3]][2], ea), \
                      (cx + verts[eb[3]][0], cy + verts[eb[3]][1], cz + verts[eb[3]][2], eb), \
                      (cx + verts[ec[3]][0], cy + verts[ec[3]][1], cz + verts[ec[3]][2], ec)


def write_msh(path, tris, diagnostic_lighting=True, unindexed=False):
    # One unique corner per triangle preserves independent UV/colour values and
    # keeps the runtime loader simple.  Three corners also means indices are
    # sequential and cannot cross a chunk boundary.
    tris = list(tris)
    if not tris:
        raise ValueError("selected area window contains no triangles")
    max_tri = 65535 // 3
    if len(tris) > max_tri and not unindexed:
        raise ValueError("selected window exceeds the 16-bit mesh limit; reduce radius")
    verts = []
    for tri in tris:
        # Original diagnostic lighting, independent of retail material data.
        # Two-sided illumination keeps the strip orientation visible without
        # hiding geometry while the material renderer is being brought up.
        p, q, s = [corner[:3] for corner in tri]
        ax, ay, az = [q[i] - p[i] for i in range(3)]
        bx, by, bz = [s[i] - p[i] for i in range(3)]
        nx, ny, nz = ay*bz-az*by, az*bx-ax*bz, ax*by-ay*bx
        length = math.sqrt(nx*nx + ny*ny + nz*nz)
        light = 0.55 + 0.45 * abs((nx*0.3 + ny*0.8 + nz*0.52) / length) if length else 1.0
        for x, y, z, entry in tri:
            u, v, colour, _ = entry
            # MSR stores ARGB; MSHM stores RGBA bytes.
            a = (colour >> 24) & 255
            r = (colour >> 16) & 255
            g = (colour >> 8) & 255
            b = colour & 255
            if diagnostic_lighting:
                r, g, b = (round(c * light) for c in (r, g, b))
            # Some non-St-James areas store non-finite UVs; those previously
            # aborted the conversion. Finite UVs are unchanged.
            if not (math.isfinite(u) and math.isfinite(v)):
                u, v = (u if math.isfinite(u) else 0.0), (v if math.isfinite(v) else 0.0)
            verts.append((x, y, z, r, g, b, a, u, 1.0 - v))
    if len(verts) > 600000:
        raise ValueError('mesh exceeds runtime corner budget')
    header = struct.pack("<4sHHIIII4sI", b"MSHM", 2 if unindexed else 1, 0b111,
                         len(verts), 0 if unindexed else len(verts), 20, 0, b"MSH1", 0)
    with Path(path).open("wb") as f:
        f.write(header)
        for x, y, z, r, g, b, a, u, v in verts:
            f.write(struct.pack("<3i4B2h", round(x * 262144), round(y * 262144),
                                round(z * 262144), r, g, b, a,
                                round(u * 64), round(v * 64)))
        if not unindexed:
            f.write(struct.pack("<%dH" % len(verts), *range(len(verts))))
    return len(tris), len(verts)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("area", type=Path, help="decoded user-owned *.DYP file")
    ap.add_argument("output", type=Path)
    ap.add_argument("--radius", type=float, default=200.0,
                    help="world-space X/Z window around the origin")
    args = ap.parse_args()
    data = args.area.read_bytes()
    tris, verts = write_msh(args.output, triangles(city_nodes(data), args.radius))
    print("wrote %s: %d triangles / %d corners (radius %.1f)" %
          (args.output, tris, verts, args.radius))


if __name__ == "__main__":
    main()
