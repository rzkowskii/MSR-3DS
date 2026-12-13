"""Data-only area texture decoder; reviewed MSR T-file interface facts.

Returns straight RGBA, top row first. No executable or retail bytes are included.
"""
import struct


def pica_format(rgba):
    """Keep source colour precision within the existing two-byte GPU budget."""
    alpha = set(rgba[3::4])
    if alpha == {255}:
        return 'rgb565'
    if alpha <= {0, 255}:
        return 'rgba5551'
    return 'rgba4'


def morton(x, y):
    out = 0
    for bit in range(10):
        out |= ((y >> bit) & 1) << (2 * bit)
        out |= ((x >> bit) & 1) << (2 * bit + 1)
    return out


def entries(data, start=None, entry_count=None):
    if len(data) < 0x58:
        raise ValueError('truncated texture list')
    relative, = struct.unpack_from('<I', data, 0x4c)
    count, = struct.unpack_from('<I', data, 0x54)
    offset = 0x4c + relative if start is None else start
    count = count if entry_count is None else entry_count
    if count > 4096:
        raise ValueError('texture count exceeds budget')
    result = []
    for _ in range(count):
        if offset + 44 > len(data):
            raise ValueError('truncated texture entry')
        size, = struct.unpack_from('<I', data, offset)
        w, h, flags, colour = struct.unpack_from('<4H', data, offset + 36)
        if size < 44 or offset + size > len(data) or w != h or w < 8 or w > 1024 or w & (w-1):
            raise ValueError('invalid texture dimensions or extent')
        result.append((w, h, flags, colour, data[offset+44:offset+size]))
        offset += size
    return result


def vq_level_count(entry):
    """Number of authored VQ levels usable by PICA, including the base."""
    w, h, flags, _, _ = entry
    if (flags & 0x200f) == 0x2000 and w == h and 8 <= w <= 1024 and not (w & (w - 1)):
        return w.bit_length() - 3
    return 1


def decode(entry, level=0):
    w, h, flags, colour, raw = entry
    storage = flags & 15
    if storage not in (0, 3, 4):
        raise ValueError('unsupported texture storage')
    if level and not 0 < level < vq_level_count(entry):
        raise ValueError('unsupported texture mip level')
    w >>= level
    h >>= level
    mip = 0
    if flags & 0x2000:
        mip, n = 1, 2
        while n < w:
            mip += (n//2)**2
            n *= 2
    import tiles
    return w, h, tiles.unpack(raw, w, h, storage, colour, mip)
