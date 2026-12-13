"""Selected barrier model facts from the retained R/T readers.

Rendering selection only. Does not implement the original collision routines.
"""
import struct
from area_to_msh import city_nodes


def selection(data, index):
    if len(data) < 4:
        raise ValueError('truncated route offset table')
    first, = struct.unpack_from('<I', data)
    if first % 4 or first < 4 or first > len(data) or not 0 <= index < first//4:
        raise ValueError('invalid route index or offset table')
    offset, = struct.unpack_from('<I', data, index*4)
    if offset + 36 > len(data):
        raise ValueError('truncated selected route')
    size, flags = struct.unpack_from('<II', data, offset)
    end = offset + 4 + size
    if end > len(data) or (flags >> 8) & 65535 != 0x22 or flags & 0xc0000000 != 0xc0000000:
        raise ValueError('invalid selected route chunk')
    # 0x8c0736de returns flag-address + 12 for a child+data node.
    # The leading size word precedes the flag-address: payload is +16,
    # not +12 (the latter is the child link). 0x8c075b06 skips the payload's
    # first word, then reads the two materials and the flip list count.
    _, mat_a, mat_b, flip_count = struct.unpack_from('<Iiii', data, offset+16)
    cursor = offset + 32
    flip_count = max(0, flip_count)
    if flip_count > (end-cursor)//4:
        raise ValueError('invalid barrier flip list')
    flips = struct.unpack_from('<%dI' % flip_count, data, cursor)
    cursor += 4*flip_count
    if cursor+4 > end:
        raise ValueError('missing barrier removal list')
    count, = struct.unpack_from('<I', data, cursor)
    cursor += 4
    if count > (end-cursor)//4:
        raise ValueError('invalid barrier removal list')
    removed = struct.unpack_from('<%dI' % count, data, cursor)
    return set(flips), set(removed), (mat_a, mat_b)


def models(tdata, rdata, index, info=None):
    flips, removed, flip_materials = selection(rdata, index)
    relative, = struct.unpack_from('<I', tdata, 0x28)
    if not relative:
        return []
    root = 0x24 + relative + 36
    out, seen = [], set()
    while root:
        if root in seen:
            raise ValueError('cyclic barrier sibling list')
        seen.add(root)
        local = []
        nodes = city_nodes(tdata, root, root_only=True, info=local)
        pad = tdata[root+37]
        nv, = struct.unpack_from('<H', tdata, root+38)
        label_at = root+48+pad+nv*16+sum(8+len(s)*16 for s in nodes[0][3])
        label = tdata[label_at:label_at+16].split(b'\0')[0].decode('ascii')
        if not label.startswith('Barrier') or not label[7:].isdigit():
            raise ValueError('invalid barrier model label')
        identity = int(label[7:])
        if identity not in removed:
            if identity in flips:
                for _, _, _, strips in nodes:
                    for strip in strips:
                        if strip.material in flip_materials:
                            strip[:] = [(-u, v, color, vi) for u, v, color, vi in strip]
            out.extend(nodes)
            if info is not None:
                info.extend(local)
        sibling, = struct.unpack_from('<i', tdata, root)
        root = root+sibling if sibling else 0
    return out
