#!/usr/bin/env python3
"""Build selected_carparams.bin: the owner car data the per-car setup (proto/source/vehicle_setup.c) needs.

Reads the owner's FRONTEND/CARS.INI (raw 'Pak' stream or already decoded) and the car's race data. Two sources:

  --game-cars GAME/CARS/<MODEL>.<HRD|SFT|NRM>   (D33, the faithful one; every pack build uses it)
      The physics block is the container's own 0x178-byte prefix and the hull / front wheel / rear wheel half extents
      are bounded from the level-1 race model (level 2 when level 1 is absent), as the original does at race init
      (0x8c034984 loads the levels, 0x8c033d38 detaches the parts named in table 0x8c0f1c38 and bounds what is left):
      float32 arithmetic in the original's order, the part centre added in float32.  E61/E63: bit-exact against the
      original (SH-4 oracle) for all 78 retail (model, roof) files.
  <physics> [--model ASYNC/<MODEL>.HRD_*]       (legacy: ASYNC block, extents inferred in double from one ASYNC model)

Nothing is distributed: the packet is built locally from the owner's disc.

The INI -> definition conversion mirrors the original loader 0x8c016bac (key table, value types and the three
conversions PeakTorque * PerformanceScale, GearRatio * DriveRatio with the reverse/neutral slot rule, 11 curve knots);
tools/check_vehicle_setup.py runs the original loader on every key and compares these bytes.

Packet: 'MSRC', u32 version 1, then 0x100 B definition image (offsets as in the original CAR definition struct, string
pointers zero), 0x178 B physics block, 4 words spec +0x30..+0x3c (not available from owner data here: zero), three float
triples (body hull, front wheel, rear wheel half extents), u32 flags (bit0: the extents are inferred from the model).
"""
import argparse
import ctypes
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'scripts'))
from race_event import sections

DEF_BYTES = 0x1bc
IMAGE_BYTES = 0x100
BLOCK_BYTES = 0x178
PACKET_BYTES = 8 + IMAGE_BYTES + BLOCK_BYTES + 16 + 36 + 4

# Key table of the CAR section loader 0x8c016bac: (value type, byte offset in the definition struct).
# Types: 0/1 = byte via "%d", 2 = int32 via "%d", 5 = float via "%f", 4 = string, 7 = colour (neither stored in the image).
CAR_KEYS = {
    'Scale': (5, 0x20), 'Drive': (2, 0x24), 'Hard': (0, 0x29), 'Soft': (0, 0x2a), 'Topless': (0, 0x28), 'TopGear': (2, 0x2c),
    'ClutchSlip': (2, 0x30), 'MaxRevs': (5, 0x38), 'RedLine': (5, 0x3c), 'PeakTorque': (5, 0x34), 'DriveRatio': (5, 0x40),
    'AirResistance': (5, 0x90), 'HandbrakeMin': (5, 0x94), 'HandbrakeMax': (5, 0x98), 'FrontBrake': (5, 0x9c),
    'RearBrake': (5, 0xa0), 'FrontGrip': (5, 0xa4), 'RearGrip': (5, 0xa8), 'Turn': (5, 0xac), 'Weight': (5, 0xb0),
    'SoundPitch': (1, 0xfe), 'Turbo': (0, 0xfc), 'LHD': (0, 0xc4), 'RHD': (0, 0xc5),
    'BrakeForceScale': (5, 0xc8), 'AbsBrakeForceScale': (5, 0xcc), 'HandbrakeForceScale': (5, 0xd0),
    'WheelspinFactor': (5, 0xd8), 'WheelspinExtraForce': (5, 0xdc), 'HandbrakeGripLoss': (5, 0xd4),
    'HandbrakeFrontBalance': (5, 0xe0), 'WheelspinGripLoss': (5, 0xe4), 'AccelGripLoss': (5, 0xe8), 'AIBrakeForce': (5, 0xec),
    'FrontLatForce': (5, 0xbc), 'RearLatForce': (5, 0xc0), 'SteerRate': (5, 0xb8), 'SteerLimit': (5, 0xb4),
    'RearGripLoss': (5, 0xf0), 'Damping': (5, 0xf4), 'SpringRate': (5, 0xf8),
}
GEAR_BASE = 0x44      # GearRatio slots (8 floats), the first entry is the reverse ratio
CURVE_BASE = 0x64     # Curve knots (11 floats)
DRIVE_RATIO = 0x40
PEAK_TORQUE = 0x34

_libc = ctypes.CDLL("ucrtbase.dll" if sys.platform == "win32" else None)
_libc.strtof.restype = ctypes.c_float
_libc.strtof.argtypes = [ctypes.c_char_p, ctypes.c_void_p]


def f32(text):
    return _libc.strtof(text.encode(), None)


def fbits(value):
    return struct.unpack('<I', struct.pack('<f', value))[0]


def fmul(a, b):
    return struct.unpack('<f', struct.pack('<f', a * b))[0]


def ini_int(text):
    # sscanf("%d"): optional sign, digits; wraps to the C type.
    import re
    m = re.match(r'\s*([+-]?\d+)', text)
    return int(m[1]) if m else 0


def performance_scale(general):
    values = [v for k, v in general if k == 'PerformanceScale']
    return f32(values[-1]) if values else 0.0


def apply_key(d, state, key, value, scale):
    """One CAR key as the loader 0x8c0168cc case handles it. state = [gear slot counter 0x8c185794, curve counter 0x8c185790]."""
    if key == 'GearRatio':
        ratio = f32(value)
        drive = struct.unpack_from('<f', d, DRIVE_RATIO)[0]
        struct.pack_into('<f', d, GEAR_BASE + 4 * state[0], fmul(ratio, fmul(drive, 1.0)))
        state[0] = 2 if state[0] == 0 else state[0] + 1
    elif key == 'Curve':
        if state[1] >= 11:
            raise ValueError('too many torque curve entries')
        struct.pack_into('<f', d, CURVE_BASE + 4 * state[1], f32(value))
        state[1] += 1
    elif key in CAR_KEYS:
        kind, off = CAR_KEYS[key]
        if kind == 5:
            v = f32(value)
            if key == 'PeakTorque':
                v = fmul(v, scale)
            struct.pack_into('<f', d, off, v)
        elif kind == 2:
            struct.pack_into('<i', d, off, ((ini_int(value) + 2**31) % 2**32) - 2**31)
        else:
            d[off] = ini_int(value) & 0xff


def ini_to_def(general, car):
    """Replay the CAR section loader over the key list; returns the 0x1bc byte definition struct."""
    d = bytearray(DEF_BYTES)
    scale = performance_scale(general)
    state = [0, 0]
    for key, value in car:
        apply_key(d, state, key, value, scale)
    if state[0] > 8:
        raise ValueError('too many gear ratios')
    return bytes(d)


from functools import lru_cache


@lru_cache(maxsize=2)
def load_cars(path):
    data = Path(path).read_bytes()
    if data[:4] == b'Pak\x1b':
        from pak_unpack import unpak
        data = unpak(data)
    return data


def car_sections(cars, car_id):
    groups = sections(cars)
    general = [f for k, f in groups if k == 'GENERAL CAR']
    chosen = [f for k, f in groups if k == 'CAR' and ('Ident', car_id) in f]
    if len(general) != 1 or len(chosen) != 1:
        raise ValueError('expected one GENERAL CAR and one CAR %s' % car_id)
    return general[0], chosen[0]


def check_async_model(car, car_id, path, suffixes):
    models = [value for key, value in car if key == 'Model']
    if len(models) != 1 or not models[0]:
        raise ValueError(f'expected one Model for {car_id}')
    model, separator, suffix = path.name.rpartition('.')
    if not separator or model.upper() != models[0].upper() or suffix.upper() not in suffixes:
        raise ValueError(f'{car_id} requires {models[0]} with one of {", ".join(suffixes)}, got {path.name}')


def physics_block(data):
    if len(data) < 4 + BLOCK_BYTES or struct.unpack_from('<I', data)[0] != 4 + BLOCK_BYTES:
        raise ValueError('physics block: unexpected size word')
    return data[4:4 + BLOCK_BYTES]


def part_half_extents(model, name):
    parts = model['parts']
    part = parts[0] if name is None else next(p for p in parts if p['name'] == name)
    pts = [tuple(v[i] + part['centre'][i] for i in range(3)) for b in part['batches'] for v in b['vertices']]
    if not pts:
        raise ValueError('model part without vertices')
    low = [min(p[i] for p in pts) for i in range(3)]
    high = [max(p[i] for p in pts) for i in range(3)]
    mid = [(a + b) * .5 for a, b in zip(low, high)]
    return [h - m for h, m in zip(high, mid)]


def rnd32(value):
    """Round a double to float32 (exact for the single + - * the original's FPU does on float32 operands)."""
    return struct.unpack('<f', struct.pack('<f', value))[0]


# Part names 0x8c033d38 detaches from the hull chain, in its call order (table 0x8c0f1c38..0x8c0f1ca8, 4-byte names; read
# from MSR.BIN 7780f031...).  8c08e854 removes the FIRST part of the chain with that name; a flag-0x40 node is a placeholder.
DETACH_NAMES = ('HLM', 'RLM', 'FFL', 'BLM', 'RVL', 'ILL', 'ILR', 'STW', 'ENV', 'WSM', 'WS2', 'HLC', 'LST', 'RST', 'PUH',
                'DFL', 'DFR', 'DBL', 'DBR', 'BFL', 'BFR', 'BBL', 'BBR', 'WFL', 'WFR', 'WBL', 'WBR', 'NPM', 'N2M')
PART_HIDDEN = 0x40


def part_bounds32(part):
    """(low, high) of one part: centre -/+ half extent, the half extent of the vertices with the centre added, all float32."""
    centre = [rnd32(c) for c in part['centre']]
    pts = [[rnd32(v[i] + centre[i]) for i in range(3)] for b in part['batches'] for v in b['vertices']]
    if not pts:
        raise ValueError('model part without vertices')
    low = [min(p[i] for p in pts) for i in range(3)]
    high = [max(p[i] for p in pts) for i in range(3)]
    mid = [rnd32(rnd32(low[i] + high[i]) * 0.5) for i in range(3)]
    half = [rnd32(high[i] - mid[i]) for i in range(3)]
    return [rnd32(centre[i] - half[i]) for i in range(3)], [rnd32(centre[i] + half[i]) for i in range(3)]


def chain_bounds32(parts):
    """Bounds, centre and half extents of the union of a part chain (0x8c08fa54 then the *0.5 of 0x8c033d38); hidden parts are skipped."""
    low, high = [1e6] * 3, [-1e6] * 3
    for part in parts:
        if part['flags'] & PART_HIDDEN:
            continue
        lo, hi = part_bounds32(part)
        low = [min(a, b) for a, b in zip(low, lo)]
        high = [max(a, b) for a, b in zip(high, hi)]
    mid = [rnd32(rnd32(low[i] + high[i]) * 0.5) for i in range(3)]
    return low, high, mid, [rnd32(high[i] - mid[i]) for i in range(3)]


def chain_half_extents32(parts):
    return chain_bounds32(parts)[3]


def hull_chain(parts):
    """The chain left after the original detaches DETACH_NAMES (first match each; a match at the head cuts the chain to it)."""
    chain = list(parts)
    for name in DETACH_NAMES:
        for i, part in enumerate(chain):
            if not part['flags'] & PART_HIDDEN and part['name'] == name:
                chain = chain[:1] if i == 0 else chain[:i] + chain[i + 1:]
                break
    return chain


def extents32(model):
    """(hull, front wheel WFL, rear wheel WBL) half extents of a decoded model as the original derives them (bit-exact)."""
    named = {}
    for part in model['parts']:
        named.setdefault(part['name'], part)
    for name in ('WFL', 'WBL'):
        if name not in named:
            raise ValueError('race model has no %s part' % name)
    return (chain_half_extents32(hull_chain(model['parts'])), chain_half_extents32([named['WFL']]),
            chain_half_extents32([named['WBL']]))


def game_cars_level(data):
    """(physics block 0x178 bytes, level model in the single-model layout) of a decoded GAME/CARS container: level 1, else 2."""
    from car_model import race_model_level
    if data[:4] == b'Pak\x1b':
        from pak_unpack import unpak
        data = unpak(data)
    header, = struct.unpack_from('<I', data)
    if header != 4 + BLOCK_BYTES:
        raise ValueError('GAME/CARS container: unexpected parameter prefix size')
    flags, = struct.unpack_from('<I', data, header)
    level = next((n for n in (1, 2) if flags & (1 << n)), None)
    if level is None:
        raise ValueError('GAME/CARS container has neither level 1 nor level 2')
    if flags & 1:
        raise ValueError('GAME/CARS container has level 0 (the original would use it first; no retail file does)')
    return physics_block(data[:header]), race_model_level(data, level)


ROOF_FIELDS = (('Hard', 'HRD'), ('Soft', 'SFT'), ('Topless', 'NRM'))


def game_cars_file(cars, car_id, roof=None):
    """GAME/CARS file name '<Model>.<HRD|SFT|NRM>' of a car; roof (HRD/SFT/NRM) None = the first declared of Hard, Soft, Topless."""
    _, car = car_sections(cars, car_id)
    fields = dict(car)
    for field, suffix in ROOF_FIELDS:
        if roof == suffix or (roof is None and int(fields.get(field, 0))):
            return '%s.%s' % (fields['Model'], suffix)
    raise ValueError('%s declares no %s roof file' % (car_id, roof or 'default'))


def packet_from_game_cars(cars, game_cars, car_id='ASTRA_SPORT'):
    """The packet from a GAME/CARS/<MODEL>.<roof> file (raw Pak or decoded): definition image from CARS.INI, physics block
    and float32 extents from the container's race level."""
    from car_model import decode
    block, level_model = game_cars_level(game_cars)
    general, car = car_sections(cars, car_id)
    image = ini_to_def(general, car)[:IMAGE_BYTES]
    hull, front, rear = extents32(decode(level_model))
    out = b'MSRC' + struct.pack('<I', 1) + image + block + bytes(16)
    out += struct.pack('<9f', *hull, *front, *rear) + struct.pack('<I', 1)
    if len(out) != PACKET_BYTES:
        raise AssertionError('packet size')
    return out


def packet(cars, block_file, model_file=None, car_id='ASTRA_SPORT'):
    general, car = car_sections(cars, car_id)
    image = ini_to_def(general, car)[:IMAGE_BYTES]
    block = physics_block(block_file)
    hull = front = rear = (0.0, 0.0, 0.0)
    flags = 0
    if model_file is not None:
        from car_model import decode
        model = decode(model_file)
        hull = part_half_extents(model, None)
        front = part_half_extents(model, 'WFL')
        rear = part_half_extents(model, 'WBL')
        flags = 1
    out = b'MSRC' + struct.pack('<I', 1) + image + block + bytes(16)
    out += struct.pack('<9f', *hull, *front, *rear) + struct.pack('<I', flags)
    if len(out) != PACKET_BYTES:
        raise AssertionError('packet size')
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('cars', type=Path, help='owner FRONTEND/CARS.INI (raw Pak or decoded)')
    ap.add_argument('rest', nargs='+', type=Path,
                    help='with --game-cars: output; legacy: ASYNC/<MODEL>.NRM_* physics block (388 bytes), then output')
    ap.add_argument('--game-cars', type=Path, help='owner GAME/CARS/<MODEL>.<HRD|SFT|NRM>: physics block and extents (D33)')
    ap.add_argument('--model', type=Path, help='legacy: owner ASYNC/<MODEL>.HRD_* for the half extents (inferred, double)')
    ap.add_argument('--car-id', default='ASTRA_SPORT')
    ap.add_argument('--check-source-model', action='store_true',
                    help='require retail filenames matching the selected car model')
    args = ap.parse_args()
    cars = load_cars(args.cars)
    if args.game_cars:
        if len(args.rest) != 1 or args.model:
            ap.error('--game-cars takes the output only (no physics block file, no --model)')
        output = args.rest[0]
        if args.check_source_model:
            _, car = car_sections(cars, args.car_id)
            check_async_model(car, args.car_id, args.game_cars, ('HRD', 'SFT', 'NRM'))
        out = packet_from_game_cars(cars, args.game_cars.read_bytes(), args.car_id)
        note = 'GAME/CARS physics block, original-derived extents'
    else:
        if len(args.rest) != 2:
            ap.error('legacy mode needs: cars physics output')
        physics, output = args.rest
        if args.check_source_model:
            _, car = car_sections(cars, args.car_id)
            check_async_model(car, args.car_id, physics, ('NRM_CTH', 'NRM_FEC'))
            if args.model:
                check_async_model(car, args.car_id, args.model,
                                  ('HRD_CTH', 'HRD_FEC', 'SFT_CTH', 'SFT_FEC', 'NRM_CTH', 'NRM_FEC'))
        out = packet(cars, physics.read_bytes(), args.model.read_bytes() if args.model else None, args.car_id)
        note = 'ASYNC physics block%s' % (', inferred extents' if args.model else '')
    output.write_bytes(out)
    print('car parameters: %s, %d bytes (definition, %s)' % (args.car_id, len(out), note))


if __name__ == '__main__':
    main()
