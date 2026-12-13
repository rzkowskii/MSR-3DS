"""Read the reverb splines in an area file."""
import struct
from pathlib import Path
from pak_unpack import unpak
def chunks(d, off, limit, out):
    while off + 8 <= limit:
        w0, nxt = struct.unpack_from('<2I', d, off)
        parent, ext = w0 >> 31, (w0 >> 30) & 1
        data = off + (12 if parent and ext else 8)
        out.append(((w0 >> 8) & 0xFFFF, data))
        if parent:
            child = off + (struct.unpack_from('<I', d, off + 8)[0] + 0xC if ext else 8)
            chunks(d, child, off + nxt if nxt else limit, out)
        if not nxt:
            break
        off += nxt
    return out


def load(path):
    raw = Path(path).read_bytes()
    return unpak(raw) if raw[:4] == b'Pak\x1b' else raw


def route_blocks(d):
    n = struct.unpack_from('<I', d, 0)[0] // 4
    for i, o in enumerate(struct.unpack_from('<%dI' % n, d, 0)):
        if o and o + 4 <= len(d):
            size = struct.unpack_from('<I', d, o)[0]
            yield i, o + 4, d[o + 4:o + 4 + size]
