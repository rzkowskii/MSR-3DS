"""Small top-screen outlines derived from the exact installed driving routes.

One optional read at boot. Entries follow the K order with the circuit ID,
a little-endian lap length in metres and up to 64 pairs of unit-square
coordinates. The first pair is the first vertex in selected_route.txt.
"""
import math
import re
import struct
from pathlib import Path

FILE_NAME = "circuit_maps.bin"
MAGIC = b"MSRMAP1\n"
LIMIT = 64


def _distance(point, start, end):
    dx, dy = end[0] - start[0], end[1] - start[1]
    x, y = point[0] - start[0], point[1] - start[1]
    length = dx * dx + dy * dy
    t = min(1.0, max(0.0, (x * dx + y * dy) / length)) if length else 0.0
    return (x - t * dx) ** 2 + (y - t * dy) ** 2


def _outline(points):
    # Same axes as dashMapProject. Fit without stretching narrow courses.
    xs, zs = zip(*points)
    mx, mz = (min(xs) + max(xs)) / 2, (min(zs) + max(zs)) / 2
    scale = 255 / max(max(xs) - min(xs), max(zs) - min(zs))
    def coord(v):
        return min(255, max(0, round(127.5 - v * scale)))
    xy = [(coord(x - mx), coord(z - mz)) for x, z in points]
    xy.append(xy[0])
    # Refine the least accurate straight first, keeping corners and crossings.
    def segment(i, j):
        error, k = max(((_distance(xy[k], xy[i], xy[j]), k) for k in range(i + 1, j)), default=(0, i))
        return error, k, i, j
    spans = [segment(0, len(points))]
    while len(spans) < LIMIT:
        worst = max(spans)
        error, k, i, j = worst
        if error <= 1.5 ** 2:
            break
        spans.remove(worst)
        spans.extend((segment(i, k), segment(k, j)))
    return [xy[i] for i in sorted(s[2] for s in spans)]


def encode_route(text):
    fields = text.split()
    if len(fields) < 2 or fields[0] != "MSRRT1" or not 2 <= int(fields[1]) <= 4096 or len(fields) != 2 + 2 * int(fields[1]):
        raise ValueError("invalid route framing")
    coords = list(map(float, fields[2:]))
    if any(not math.isfinite(v) or abs(v) > 1e6 for v in coords):
        raise ValueError("invalid course coordinates")
    points = list(zip(coords[::2], coords[1::2]))
    metres = round(sum(math.dist(points[i - 1], p) for i, p in enumerate(points)))
    if not 1 <= metres <= 65535:
        raise ValueError("invalid course length")
    xy = _outline(points)
    return struct.pack("<HB", metres, len(xy)) + bytes(v for pair in xy for v in pair)


def build(frontend, read):
    rows = [line.split("\t") for line in frontend.decode("latin1").split("\n") if line.startswith("K\t")]
    if not 1 <= len(rows) <= 270:
        raise ValueError("circuit maps require a circuit catalog")
    data = bytearray(MAGIC)
    for row in rows:
        if len(row) < 6 or not re.fullmatch(r"[A-Z]{1,12} [0-9]{2}", row[1]):
            raise ValueError("bad circuit in map catalog")
        name = row[1]
        if row[5] != "circuits/" + name.replace(" ", "_") + "/":
            raise ValueError(f"unexpected map path for {name}")
        data.extend(name.encode("ascii") + b"\0")
        directory = "" if int(row[4]) & 4 else row[5]  # MENUS_PACK_ROOT
        data.extend(encode_route(read(directory + "selected_route.txt")))
    return bytes(data)


def install(root):
    """For a complete, loose pack before stamping. Preserve the save catalog."""
    root = Path(root)
    data = build((root / "frontend.msrfe").read_bytes(), lambda name: (root / name).read_text(encoding="ascii"))
    (root / FILE_NAME).write_bytes(data)
    print(f"Added {FILE_NAME} ({len(data)} bytes)")
