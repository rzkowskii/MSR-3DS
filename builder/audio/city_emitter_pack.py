"""Turn a local city-emitter oracle export into one circuit's binary table."""
import math
import struct

AREAS = ("FISHERMANS", "FINANCIAL", "PACIFIC", "STJAMES", "TRAFALGAR",
         "WESTMINSTER", "ASAKUSA", "SHIBUYA", "SHINJUKU")
CITY_BANKS = ("COMMONBANK", "LONDON", "SANFRANCISCO", "TOKYO")
SELECTORS = tuple(f"{night}{rain}{override}"
                  for night in range(2) for rain in range(3) for override in range(2))
HEADER = struct.Struct("<4sBBBB")
RECORD = struct.Struct("<IBBBB4f7H40B")
PROGRAM_SIZE = 32
BANK_HEADER_SIZE = 64


def bounded(value, high):
    if type(value) is not int or not 0 <= value <= high:
        raise ValueError(f"integer outside 0..{high}")
    return value


def bank_programs(path):
    data = path.read_bytes()
    if len(data) < BANK_HEADER_SIZE or data[:6] != b"MSRS\x01\x00":
        raise ValueError(f"invalid MSRS bank {path.name}")
    count, offset, size = struct.unpack_from("<HII", data, 6)
    if BANK_HEADER_SIZE + count * PROGRAM_SIZE > offset or offset + size != len(data):
        raise ValueError(f"invalid MSRS table bounds {path.name}")
    return {struct.unpack_from("<H", data, BANK_HEADER_SIZE + i * PROGRAM_SIZE)[0]
            for i in range(count)}


def voice_lifetime(hsi, key, variant, program):
    slot = key >> 24
    variants, _, rows, aliases = struct.unpack_from("<4I", hsi, 12 + 16 * slot)
    if variant >= variants:
        raise ValueError("invalid HSI bank variant")
    _, count, table = struct.unpack_from("<3I", hsi, rows + 12 * variant)
    alias = struct.unpack_from("<b", hsi, aliases + variants * (key & 255) + variant)[0]
    if not 0 <= alias < count:
        raise ValueError("unmapped city cue key")
    flags, _, bank, mapped, ticks = struct.unpack_from("<4BI", hsi, table + 8 * alias)
    if bank != slot or mapped != program or flags & 8 or not 2 <= ticks <= 65535:
        raise ValueError("missing city one-shot voice lifetime")
    return ticks


def build_city_emitters(export, area, audio_dir, hsi):
    area_index = AREAS.index(area)
    city_variant = (2, 1, 3)[area_index // 3]
    selection = export["areas"][area]
    layouts = selection["variants"]
    pitches = export["pitch_patterns"]
    if not 1 <= len(layouts) <= 12 or len(pitches) != 9 or any(len(row) != 60 for row in pitches):
        raise ValueError("invalid city emitter layout or pitch table dimensions")
    if set(selection["selections"]) != set(SELECTORS):
        raise ValueError("invalid city emitter selectors")
    data = bytearray(HEADER.pack(b"MSAE", 2, area_index, city_variant, len(layouts)))
    data.extend(bytes(bounded(selection["selections"][key], len(layouts) - 1) for key in SELECTORS))
    for row in pitches:
        data.extend(struct.pack("<60H", *(bounded(pitch, 512) for pitch in row)))

    programs = {i: bank_programs(audio_dir / "sfx" / f"{CITY_BANKS[i]}.mss") for i in (0, city_variant)}
    for layout in layouts:
        data.append(bounded(len(layout), 32))
        previous = -1
        for entry in layout:
            index = bounded(entry["index"], 31)
            if index <= previous:
                raise ValueError("unordered or duplicate city emitter slot")
            previous = index
            key = bounded(int(entry["key"], 16), 0xffffffff)
            mode, gain = bounded(entry["mode"], 5), bounded(entry["gain"], 255)
            x, y, z = entry["position"]
            radius = entry["radius"]
            if not all(math.isfinite(v) for v in (x, y, z, radius)) or radius <= 0:
                raise ValueError("invalid city emitter position or radius")
            sample = entry["sample"]
            bank, program = sample["variant"], bounded(sample["program"], 255)
            if (bank not in programs or sample["slot"] != (4 if bank else 1) or
                    key >> 24 != sample["slot"] or program not in programs[bank]):
                raise ValueError(f"unavailable city emitter sample for key {key:08x}")
            words = entry["timing_words"]
            sequences = entry.get("sequence_rows", [[0] * 8 for _ in range(5)])
            if len(words) != 7 or len(sequences) != 5 or any(len(row) != 8 for row in sequences):
                raise ValueError("invalid city emitter timing data")
            mode_data = bytearray(bounded(byte, 255) for row in sequences for byte in row)
            if mode in (3, 4):
                struct.pack_into("<H", mode_data, 0 if mode == 3 else 38,
                                 voice_lifetime(hsi, key, bank, program))
            if mode == 5:
                words = [voice_lifetime(hsi, key, bank, program), *words[1:]]
            data.extend(RECORD.pack(key, index, (bank << 4) | mode, program, gain, x, y, z, radius,
                                    *(bounded(word, 65535) for word in words), *mode_data))
    return bytes(data)
