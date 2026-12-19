"""Resolve circuit slots, markers, crossings and barriers."""
import ctypes as C
import hashlib
import math
import struct
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parents[2] / 'scripts'))
import msr_native
from area_routes import load_routes  # noqa: E402
from area_sky import chunks  # noqa: E402
import area_barriers  # noqa: E402
import route_markers  # noqa: E402

MARKERS = ('StartPos', 'SplitPos1', 'SplitPos2', 'SplitPos3', 'RaceStartPos')
AREAS = ('PACIFIC', 'STJAMES', 'FINANCIAL', 'WESTMINSTER', 'TRAFALGAR',
         'ASAKUSA', 'SHINJUKU', 'SHIBUYA', 'FISHERMANS')
MIN_GATE_LENGTH = 0.01  # event.c rejects gates shorter than 0.01 units (squared)


# ---------------------------------------------------------------- area slots
def slot_offsets(data):
    if len(data) < 4:
        raise ValueError('truncated area route table')
    first = struct.unpack_from('<I', data)[0]
    if first < 4 or first % 4 or first > len(data) or first // 4 > 4096:
        raise ValueError('invalid area route table size')
    offsets = struct.unpack_from('<%dI' % (first // 4), data)
    if offsets[0] != first or any(a >= b for a, b in zip(offsets, offsets[1:])):
        raise ValueError('invalid area route offsets')
    return offsets


def slot_markers(data, offsets, i):
    """All named marker occurrences of one slot, in file order.

    Same walk as race_course.slots (first type-0x23 section only) but
    tolerant: duplicates and non-finite values are reported, not raised.
    Returns {'markers': {name: [occurrence...]}, 'extra_splits': n}.
    """
    offset = offsets[i]
    limit = offsets[i + 1] if i + 1 < len(offsets) else len(data)
    if offset + 16 > limit:
        raise ValueError('truncated route container')
    size, flags = struct.unpack_from('<II', data, offset)
    if size < 12 or offset + 4 + size > limit or (flags >> 8) & 65535 != 0x22:
        raise ValueError('invalid route container extent or kind')
    wrapped = bytearray(struct.pack('<5I', 0x10001, 0, 0, 0, 0) + data[offset + 4:offset + size])
    struct.pack_into('<I', wrapped, 24, 0)
    records = list(chunks(wrapped))
    sections = [(at, end) for at, kind, end in records if kind == 0x23]
    if not sections:
        raise ValueError('missing route marker section')
    s0, s1 = sections[0]
    found, extra = {}, []
    for at, kind, end in records:
        if not s0 < at < s1 or kind != 0x26:
            continue
        if at + 40 > end:
            raise ValueError('truncated named route marker')
        name = bytes(wrapped[at + 8:at + 40]).split(b'\0')[0].decode('ascii', 'replace')
        if name.startswith('SplitPos') and name not in MARKERS:
            extra.append(name)
        if name not in MARKERS:
            continue
        payload = at + 8
        occ = {'bytes': end - payload}
        if end - payload >= 0x84:
            a = struct.unpack_from('<3f', wrapped, payload + 0x50)
            b = struct.unpack_from('<3f', wrapped, payload + 0x78)
            occ['a'], occ['b'] = a, b
        found.setdefault(name, []).append(occ)
    return {'markers': found, 'extra_splits': extra}


def finite_xz(p):
    return math.isfinite(p[0]) and math.isfinite(p[2]) and abs(p[0]) < 8192 and abs(p[2]) < 8192


# ------------------------------------------------------------- gate predicate
class Point(C.Structure):
    _fields_ = [('x', C.c_float), ('y', C.c_float), ('z', C.c_float)]


def load_gate(workdir):
    source = HERE.parent / 'proto' / 'source' / 'gate.c'
    lib = msr_native.library()
    if lib is None:
        lib = Path(workdir) / 'gate.so'
        subprocess.run(['cc', '-Wall', '-Wextra', '-Werror', '-ffp-contract=off', '-shared', '-fPIC',
                        str(source), '-o', str(lib)], check=True, timeout=120)
    fn = C.CDLL(str(lib)).gateIntersect
    fn.argtypes = [C.POINTER(Point)] * 5
    fn.restype = C.c_int

    def hit(a, b, p, q):
        out = Point(1234, 5678, 9012)
        return fn(*(C.byref(Point(*v)) for v in (a, b, p, q)), C.byref(out))
    return hit, hashlib.sha256(source.read_bytes()).hexdigest()


def gate_geometry(hit, a, b):
    """Perpendicular crossing in both directions must hit; far miss must not."""
    a, b = (a[0], 0.0, a[2]), (b[0], 0.0, b[2])
    dx, dz = b[0] - a[0], b[2] - a[2]
    length = math.hypot(dx, dz)
    if length * length < MIN_GATE_LENGTH:
        return 'gate shorter than runtime minimum (%.4f)' % length
    x, z = (a[0] + b[0]) / 2, (a[2] + b[2]) / 2
    p, q = (x - dz, 0, z + dx), (x + dz, 0, z - dx)
    if hit(a, b, p, q) != 2 or hit(a, b, q, p) != 2:
        return 'perpendicular crossing not admitted by gate.c'
    far = (x - dz + 4 * dx, 0, z + dx + 4 * dz), (x + dz + 4 * dx, 0, z - dx + 4 * dz)
    if hit(a, b, *far) != 0:
        return 'distant crossing wrongly admitted by gate.c'
    return None


def route_crossings(hit, points, a, b):
    a, b = (a[0], 0.0, a[2]), (b[0], 0.0, b[2])
    n = 0
    for p, q in zip(points, points[1:] + points[:1]):
        if hit(a, b, (p[0], 0, p[2]), (q[0], 0, q[2])) == 2:
            n += 1
    return n


# ------------------------------------------------------------------- barriers
def barrier_ids(tdata):
    """Barrier model identities in the area (same walk as area_barriers.models)."""
    relative, = struct.unpack_from('<I', tdata, 0x28)
    if not relative:
        return []
    root, ids, seen = 0x24 + relative + 36, [], set()
    while root:
        if root in seen:
            raise ValueError('cyclic barrier sibling list')
        seen.add(root)
        nodes = area_barriers.city_nodes(tdata, root, root_only=True)
        pad = tdata[root + 37]
        nv, = struct.unpack_from('<H', tdata, root + 38)
        at = root + 48 + pad + nv * 16 + sum(8 + len(s) * 16 for s in nodes[0][3])
        label = tdata[at:at + 16].split(b'\0')[0].decode('ascii')
        if not label.startswith('Barrier') or not label[7:].isdigit():
            raise ValueError('invalid barrier model label')
        ids.append(int(label[7:]))
        sibling, = struct.unpack_from('<i', tdata, root)
        root = root + sibling if sibling else 0
    return ids


# --------------------------------------------------------------- the resolver
def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def polyline_length(points):
    return sum(math.hypot(q[0] - p[0], q[2] - p[2]) for p, q in zip(points, points[1:] + points[:1]))


def resolve_area(routes, area, rdata, ddata, hit):
    """Return {circuit: entry} for every route of one area."""
    entries = [(i, r) for i, r in enumerate(routes) if r['Area'] == area]
    results = {}
    area_error = None
    try:
        offsets = slot_offsets(rdata)
        if len(offsets) != len(entries):
            raise ValueError('route-list (%d) and area-slot (%d) counts differ' % (len(entries), len(offsets)))
    except ValueError as e:
        area_error = str(e)
    try:
        ids = barrier_ids(ddata)
    except (ValueError, struct.error) as e:
        ids = None
        barrier_error = str(e)
    for local, (gi, route) in enumerate(entries):
        e = {'circuit': route['Ident'], 'name': route['Name'], 'area': area, 'global_index': gi,
             'area_slot': local, 'ini_length': route['Length'], 'points': len(route['points']),
             'reasons': [], 'caveats': []}
        results[route['Ident']] = e
        pts = route['world_points']
        if pts:
            e['polyline_length'] = round(polyline_length(pts), 3)
        if area_error:
            e['reasons'].append(area_error)
            continue
        if not pts:
            e['reasons'].append('zero-point route (unused/editor record)')
            continue
        # direction/variant: ROUTES.INI has no such field; point order is the direction.
        e['direction'] = 'point order'
        rev = [x['Ident'] for x in routes if x['Area'] == area and x['Ident'] != route['Ident']
               and x['points'] and x['points'] == route['points'][::-1]]
        if rev:
            e['reverse_of'] = rev
        # Original registration 0x8c0746e0 and selection 0x8c0c85f8/8746/87f8
        # (route_markers.py): last StartPos/RaceStartPos,
        # first three Split-prefixed records by position.
        rm = route_markers.route_all_entry(rdata, offsets, local, route)
        e['reasons'] += rm['reasons']
        e['caveats'] += rm['caveats']
        e['marker_notes'] = rm['marker_notes']
        e['active_split_names'] = rm.get('active_split_names', [])
        e['split_count'] = rm.get('split_count', 0)
        e['aux_pairs_compared'] = 8 if 'aux_exact' in rm else 0
        e['aux_exact'] = rm.get('aux_exact', False)
        if not rm['reasons']:
            e['gates'] = {n: {'a': [g['a'][0], 0.0, g['a'][2]], 'b': [g['b'][0], 0.0, g['b'][2]]}
                          for n, g in rm['gates'].items()}
            crossings = {}
            for n in MARKERS:
                g = e['gates'][n]
                err = gate_geometry(hit, g['a'], g['b'])
                if err:
                    e['reasons'].append('%s: %s' % (n, err))
                if n.startswith('Split'):
                    crossings[n] = route_crossings(hit, pts, g['a'], g['b'])
            e['route_gate_crossings'] = crossings
            if any(v == 0 for v in crossings.values()):
                e['caveats'].append('route polyline does not cross ' + ', '.join(
                    n for n, v in crossings.items() if v == 0))
        # barrier set
        try:
            if ids is None:
                raise ValueError('barrier models: ' + barrier_error)
            flips, removed, mats = area_barriers.selection(rdata, local)
            present = set(ids)
            e['barrier'] = {'models': len(ids), 'flips': len(flips), 'removed': len(removed),
                            'kept': len(present - removed), 'materials': list(mats),
                            'removed_absent': len(removed - present),
                            'flips_absent': len(flips - present)}
        except (ValueError, struct.error) as ex:
            e['reasons'].append('barrier reader: %s' % ex)
    return results


def finish_status(e):
    if e['reasons']:
        e['status'] = 'unverified'
    elif e['caveats']:
        e['status'] = 'verified-caveat'
    else:
        e['status'] = 'verified'
    return e['status']
