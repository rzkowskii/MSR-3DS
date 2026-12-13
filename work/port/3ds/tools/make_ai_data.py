"""Pack driving parameters and chapter scales."""
import struct
BASE = 0x8c010000
SHA = '7780f031bc7124dd68e2b411daf5e6fb'
# must lie inside aiBrainRanges (source/ai_brain.c)
RANGES = [(0x8c0f7340, 0x360), (0x8c10747c, 0x104), (0x8c1076bc, 0x18), (0x8c112134, 0x158),
          (0x8c114680, 0x4a0)]

def pack(data, chapter_scales=()):
    words = [(0x8c1a1f78 + 20 * i + 16, struct.pack('<f', s)) for i, s in enumerate(chapter_scales[:25]) if s > 0]
    out = bytearray(b'MSRAIDT1' + struct.pack('<I', len(RANGES) + len(words)))
    for a, n in RANGES:
        d = data[a - BASE:a - BASE + n]
        assert len(d) == n
        out += struct.pack('<II', a, n) + d
    for a, d in words:
        out += struct.pack('<II', a, len(d)) + d
    return bytes(out)
