"""Build the sound emitter layouts from the input image using bounded in-memory calls."""
import struct
from itertools import product
from sh4_mini import Cpu
from city_emitter_pack import AREAS, build_city_emitters

ROW_SIZE = 92

def resolve_key(index, key, area_index):
    slot = key >> 24
    variants, boot, rows, aliases = struct.unpack_from("<4I", index, 12 + 16 * slot)
    variant = (2, 1, 3)[area_index // 3] if slot == 4 else boot
    _, count, table = struct.unpack_from("<3I", index, rows + 12 * variant)
    alias = struct.unpack_from("<b", index, aliases + variants * (key & 255) + variant)[0]
    assert 0 <= alias < count, (hex(key), variant, alias, count)
    _, _, bank, program = struct.unpack_from("<4B", index, table + 8 * alias)
    return {"slot": bank, "variant": variant, "program": program}


def decode_row(data, offset, hsi, area_index):
    key, x, y, z, radius = struct.unpack_from("<I4f", data, offset)
    mode, gain = data[offset+36:offset+38]
    record = {"index": offset // ROW_SIZE, "key": f"{key:08x}",
              "position": [x, y, z], "radius": radius, "mode": mode, "gain": gain,
              "timing_words": list(struct.unpack_from("<7H", data, offset + 20)),
              "sample": resolve_key(hsi, key, area_index)}
    if mode in (4, 5):
        record["sequence_rows"] = [
            list(data[start:start+8]) for start in range(offset + 40, offset + 90, 10)
        ]
    return record




def emitters(image, area, audio_dir, hsi):
    index = AREAS.index(area)
    variants, selections = [], {}
    for mode, rain, override in product(range(2), range(3), range(2)):
        cpu = Cpu(image)
        for addr, value in ((0x8c10a314, 0x8c1acb14), (0x8c1860fc, 1),
                            (0x8c1a3f30, mode), (0x8c1a3f34, rain), (0x8c1a3f40, override)):
            cpu.write(addr, value, 4)
        cpu.write(0x8c1ad502, index, 1)
        cpu.hooks[0x8c086d26] = lambda c: None
        cpu.hooks[0x8c02fc08] = lambda c: c.r.__setitem__(0, 0)
        cpu.call(0x8c01e07e, args=(1,), budget=400000)
        data = cpu.bytes_at(0x8c1ad52c, ROW_SIZE * 32)
        rows = [decode_row(data, off, hsi, index) for off in range(0, len(data), ROW_SIZE)
                if any(data[off:off + 4])]
        if rows not in variants:
            variants.append(rows)
        selections[f"{mode}{rain}{override}"] = variants.index(rows)
    pitches = [list(struct.unpack_from("<60h", image, 0xfa342 + i * 120)) for i in range(9)]
    export = {"pitch_patterns": pitches, "areas": {area: {"variants": variants,
                                                         "selections": selections}}}
    return build_city_emitters(export, area, audio_dir, hsi)
