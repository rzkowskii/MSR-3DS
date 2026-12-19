#!/usr/bin/env python3
"""Per-circuit course and event inputs for ``prepare_user_assets.py --circuit``.

Uses the validation in ``route_all.py``; a circuit must be ``verified`` (or
``verified-caveat`` with ``--accept-caveats``) to produce anything.

  route_pack.py area  NAME
  route_pack.py course NAME --ini I --pts P --dyr R --dyt T --out course.json
  route_pack.py event NAME --course course.json --route selected_route.txt
                           --chapters DIR --out selected_event.bin

``course.json`` has the shape ``race_course.py`` writes, so ``check_gate.py``
and the event packer accept it.  Output is owner-derived: keep it local.
"""
import argparse
import json
import math
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import route_all  # noqa: E402
from area_routes import load_routes  # noqa: E402
from prepare_race_event import fnv  # noqa: E402
from race_event import select_hotlap  # noqa: E402


def area_of(circuit):
    area = circuit.rsplit(' ', 1)[0]
    if area not in route_all.AREAS:
        raise ValueError('unknown circuit area: %s' % circuit)
    return area


def resolve(circuit, ini, pts, dyr, dyt):
    area = area_of(circuit)
    routes = load_routes(Path(ini).read_bytes(), Path(pts).read_bytes())
    with tempfile.TemporaryDirectory(prefix='msr-route-pack-') as work:
        hit, _ = route_all.load_gate(work)
        results = route_all.resolve_area(routes, area, Path(dyr).read_bytes(), Path(dyt).read_bytes(), hit)
    if circuit not in results:
        raise ValueError('%s is not in ROUTES.INI' % circuit)
    e = results[circuit]
    route_all.finish_status(e)
    return e, routes[e['global_index']]


def course(circuit, ini, pts, dyr, dyt, accept_caveats):
    e, route = resolve(circuit, ini, pts, dyr, dyt)
    if e['status'] == 'unverified':
        raise ValueError('%s is unverified: %s' % (circuit, '; '.join(e['reasons'])))
    if e['status'] == 'verified-caveat' and not accept_caveats:
        raise ValueError('%s has caveats (%s); pass --accept-caveats to build it anyway'
                         % (circuit, '; '.join(e['caveats'])))
    markers = {n: {'a': e['gates'][n]['a'], 'b': e['gates'][n]['b']} for n in route_all.MARKERS}
    return {'schema': 'msr3ds.race-course-research/2',
            'selected': {'global_index': e['global_index'], 'area_slot': e['area_slot'],
                         'route': {k: route[k] for k in ('Ident', 'Name', 'Area', 'Length', 'Time',
                                                         'points', 'auxiliary_pairs', 'world_points')},
                         'markers': markers},
            'status': e['status'], 'caveats': e['caveats'], 'barrier': e.get('barrier'),
            'limits': 'Association and marker extraction only; does not verify lap order/validity, '
                      'spawn heading/offsets, countdown or Kudos'}


def find_event(chapters, circuit):
    """First chapter with a unique dry FASTEST HOTLAP on this circuit."""
    for path in sorted(Path(chapters).glob('CHAPTER*.INI.unpak')):
        try:
            return path.name, select_hotlap(path.read_bytes(), circuit)
        except (ValueError, KeyError):
            continue
    return None, None


def ground_heights(collision_path, markers, ceiling=None):
    """Sample each marker at its own X/Z, using native start order by default."""
    import ctypes as C

    class Grid(C.Structure):
        _fields_ = [('vertexCount', C.c_uint32), ('cellCount', C.c_uint32), ('originX', C.c_float),
                    ('originZ', C.c_float), ('cellSize', C.c_float), ('vertices', C.c_void_p), ('cells', C.c_void_p)]
    source = HERE.parent / 'proto' / 'source' / 'collision.c'
    with tempfile.TemporaryDirectory(prefix='msr-ground-') as work:
        lib = route_all.msr_native.library()
        if lib is None:
            lib = Path(work) / 'collision.so'
            subprocess.run(['cc', '-shared', '-fPIC', '-O2', '-ffp-contract=off', '-I', str(source.parent),
                            str(source), str(source.with_name('vehicle_groundprobe.c')), '-lm', '-o', str(lib)], check=True, timeout=120)
        dll = C.CDLL(str(lib))
        dll.collisionLoad.argtypes = [C.POINTER(Grid), C.c_char_p]
        dll.collisionLoad.restype = C.c_bool
        dll.collisionHeight.argtypes = [C.POINTER(Grid), C.c_float, C.c_float, C.c_float, C.POINTER(C.c_float)]
        dll.collisionHeight.restype = C.c_bool
        dll.vehicleGroundStartHeight.argtypes = [C.POINTER(Grid), C.c_float, C.c_float, C.POINTER(C.c_float)]
        dll.vehicleGroundStartHeight.restype = C.c_bool
        dll.collisionFree.argtypes = [C.POINTER(Grid)]
        dll.collisionFree.restype = None
        grid = Grid()
        if not dll.collisionLoad(C.byref(grid), str(collision_path).encode()):
            raise ValueError('collision grid did not load')
        heights = {}
        try:
            for name, (x, _, z) in markers.items():
                out = C.c_float()
                if ceiling is None:
                    hit = dll.vehicleGroundStartHeight(C.byref(grid), x, z, C.byref(out))
                else:
                    hit = dll.collisionHeight(C.byref(grid), x, z, ceiling, C.byref(out))
                if not hit:
                    raise ValueError('no collision surface under %s (%.1f, %.1f)' % (name, x, z))
                heights[name] = out.value
        finally:
            dll.collisionFree(C.byref(grid))
    return heights


def ground_height(collision_path, x, z, ceiling=1.0e4):
    return ground_heights(collision_path, {'StartPos': (x, 0.0, z)}, ceiling)['StartPos']


def spawn_heights(collision_path, markers):
    origins = {name: markers[name]['a'] for name in ('StartPos', 'RaceStartPos') if name in markers}
    heights = ground_heights(collision_path, origins)
    return heights['StartPos'], heights.get('RaceStartPos')


def checked_course_markers(circuit, course_json, route):
    selected = course_json['selected']
    if selected['route']['Ident'] != circuit:
        raise ValueError('course/event circuit mismatch')
    if route != runtime_route(selected['route']['world_points']):
        raise ValueError('runtime route differs from selected owner course')
    return selected['markers']


# D+0x2c = 4.0 s for every race kind (0x8c01c0b4, 0x8c01b74c).
COUNTDOWN_MS = 4000


def packet(course_json, event, route, spawn_y=0.0):
    m = checked_course_markers(event['circuit'], course_json, route)
    points = [list(m['StartPos'][k]) for k in ('a', 'b')]
    points[0][1] = spawn_y
    points.extend(m[n][k] for n in ('SplitPos1', 'SplitPos2', 'SplitPos3') for k in ('a', 'b'))
    # Same settings as prepare_race_event.py: refresh 30.0 / 1 blank = the 30 Hz race tick
    # and the 4.0 s start of every race kind (COUNTDOWN_MS).
    return struct.pack('<4sIIIIfII24f', b'MSRE', 1, event['laps'], event['target_ms'], COUNTDOWN_MS,
                       30.0, 1, fnv(route), *(v for p in points for v in p))


HOTLAP_TYPES = ('FASTEST', 'AVERAGE', 'TOP2', 'TOP3', 'TOP5', 'CHALLENGE')       # parser 0x8c017f4x
CHALLENGE_TYPES = ('NONE', 'CONE', 'DISTANCE', 'STOPZONE', 'STOPZONE_CONES', 'TOPSPEED',
                   'TOPSPLITSPEED', 'AVERAGESPLITSPEED', 'MINSPEED', 'OVERTAKE', 'LAP')  # table 0x8c0151f2
MODES = {'HOTLAP': 0, 'TIMED RUN': 1, 'TIMEATTACK': 2, 'ONE ON ONE': 3, 'HEAD TO HEAD': 4,
         'STREET RACE': 5, 'CHALLENGE': 6, 'CHAMPIONSHIP': 7, 'CAR CHALLENGE': 8}   # table 0x8c109e48


def race_record(section, kv):
    """Static race record fields from one INI section.

    Circuit= opens a 0x14-byte circuit record; Laps/Rain/Fog that follow
    belong to it (parser 0x8c016bac, +0x24 array)."""
    from race_event import time_ms_scan as time_ms   # sscanf semantics: 4:00, 5:00, 1.OO load as the original reads them
    rec = {'mode': MODES[section], 'subtype': 0, 'circuits': [], 'opponents': 0, 'time_ms': 0,
           'param': 0.0, 'max_overtake': 0, 'requested': 0, 'fail_damage': 0}
    for k, v in kv:
        kl = k.lower()
        if kl == 'circuit':
            rec['circuits'].append({'circuit': v, 'laps': 0, 'rain': 0, 'fog': 0})
        elif kl in ('laps', 'rain', 'fog') and rec['circuits']:
            rec['circuits'][-1][kl] = int(v)
        elif kl == 'type':
            table = HOTLAP_TYPES if section == 'HOTLAP' else CHALLENGE_TYPES
            if v not in table:
                raise ValueError('illegal Type %s in %s' % (v, section))
            rec['subtype'] = table.index(v)
        elif kl == 'time':
            rec['time_ms'] = time_ms(v)
        elif kl == 'opponent':
            rec['opponents'] += 1
        elif kl in ('speed', 'distance', 'overtake'):
            rec['param'] = float(v)
        elif kl == 'maxovertake':
            rec['max_overtake'] = int(v)
        elif kl == 'points':
            rec['requested'] = int(v)
        elif kl == 'faildamage':
            rec['fail_damage'] = int(v)
    if not rec['circuits'] or len(rec['circuits']) > 16:
        raise ValueError('%s: circuit count %d' % (section, len(rec['circuits'])))
    return rec


def packet_v2(markers, route, rec, circuit_index, race_index=-1, chapter=-1, spawn_y=0.0,
              countdown_ms=COUNTDOWN_MS, refresh=30.0, blanks=1, *, race_spawn_y=None):
    """MSRE v2 (192 bytes): v1 head (StartPos a/b, SplitPos1..3) + race record + RaceStartPos.

    ``markers`` maps StartPos/SplitPos1..3/RaceStartPos to {'a','b'} (route_markers.gates).
    blanks stays the provisional bring-up value; refresh 30.0
    is the retail race tick, as prepare_race_event.py."""
    c = rec['circuits'][circuit_index]
    start = [list(markers['StartPos'][k]) for k in ('a', 'b')]
    start[0][1] = spawn_y
    splits = [list(markers[n][k]) for n in ('SplitPos1', 'SplitPos2', 'SplitPos3') for k in ('a', 'b')]
    for p in splits:
        if not math.isfinite(p[1]):
            p[1] = 0.0   # split Y is never read except active split 0
    race = markers.get('RaceStartPos')
    flags = 1 if race else 0
    race_pts = [list(race[k]) for k in ('a', 'b')] if race else [[0.0] * 3, [0.0] * 3]
    if race and race_spawn_y is not None:
        race_pts[0][1] = race_spawn_y
    head = struct.pack('<4sIIIIfII', b'MSRE', 2, c['laps'], rec['time_ms'], countdown_ms, refresh, blanks, fnv(route))
    head += struct.pack('<24f', *(v for p in start + splits for v in p))
    ext = struct.pack('<8BiiifiiII6f', rec['mode'], rec['subtype'], circuit_index, len(rec['circuits']),
                      c['rain'], c['fog'], rec['fail_damage'], 0, chapter, race_index, rec['time_ms'],
                      rec['param'], rec['max_overtake'], rec['requested'], rec['opponents'], flags,
                      *(v for p in race_pts for v in p))
    data = head + ext
    assert len(data) == 192
    return data


def runtime_route(world_points):
    return ('MSRRT1\n%d\n' % len(world_points) +
            ''.join('%.1f %.1f\n' % (p[0], p[2]) for p in world_points)).encode()


def write_events(circuit, course_json, route, files_root, out_dir, spawn_y=0.0, *, race_spawn_y=None):
    """Every static race (executable load order, frontend_dump.build_model) that
    uses ``circuit``: one MSRE v2 packet per (race, circuit slot) named
    R<race>_C<slot>.bin. Returns (written, skipped)."""
    markers = checked_course_markers(circuit, course_json, route)
    import frontend_dump
    model = frontend_dump.build_model(frontend_dump.Disc(str(files_root)))
    out_dir.mkdir(parents=True, exist_ok=True)
    written, skipped = [], []
    for r in model['races']:
        if circuit not in r['circuits']:
            continue
        try:
            rec = race_record(r['section'], r['kv'])
        except (ValueError, KeyError) as ex:
            skipped.append('R%03d: %s' % (r['index'], ex))
            continue
        for i, c in enumerate(rec['circuits']):
            if c['circuit'] != circuit:
                continue
            # No Laps key: the circuit record starts zeroed (0x8c017cb0..cbc) and race init copies it to
            # G+0x1df30; the lap-crossing code ignores the limit when it is 0 (0x8c07e428: tst r5,r5), so
            # 0 means "no lap limit" (CAR CHALLENGE, timed CHALLENGE). Only a limitless event with no Time
            # at all has no way to end.
            if c['laps'] == 0 and not rec['time_ms']:
                skipped.append('R%03d_C%d: no Laps key and no Time (no way to end the race)' % (r['index'], i))
                continue
            name = 'R%03d_C%d.bin' % (r['index'], i)
            (out_dir / name).write_bytes(packet_v2(markers, route, rec, i, r['index'], r['chapter'],
                                                  spawn_y, race_spawn_y=race_spawn_y))
            written.append(name)
    return written, skipped


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest='cmd', required=True)
    a = sub.add_parser('area');a.add_argument('circuit')
    c = sub.add_parser('course');c.add_argument('circuit')
    for k in ('ini', 'pts', 'dyr', 'dyt', 'out'):
        c.add_argument('--' + k, type=Path, required=True)
    c.add_argument('--accept-caveats', action='store_true')
    e = sub.add_parser('event');e.add_argument('circuit')
    e.add_argument('--course', type=Path, required=True);e.add_argument('--route', type=Path, required=True)
    e.add_argument('--collision', type=Path, help='selected_collision.bin; sets the spawn Y to the terrain height')
    e.add_argument('--chapters', type=Path, required=True);e.add_argument('--out', type=Path, required=True)
    v = sub.add_parser('events');v.add_argument('circuit')
    v.add_argument('--course', type=Path, required=True);v.add_argument('--route', type=Path, required=True)
    v.add_argument('--collision', type=Path, help='selected_collision.bin; samples terrain at each spawn marker')
    v.add_argument('--files', type=Path, required=True, help='decoded disc root holding FRONTEND/ and MSR.BIN')
    v.add_argument('--out-dir', type=Path, required=True)
    args = ap.parse_args()
    try:
        if args.cmd == 'area':
            print(area_of(args.circuit))
        elif args.cmd == 'course':
            result = course(args.circuit, args.ini, args.pts, args.dyr, args.dyt, args.accept_caveats)
            args.out.write_text(json.dumps(result, indent=2) + '\n')
            print('%s -> area slot %d (%s%s)' % (args.circuit, result['selected']['area_slot'], result['status'],
                  '; ' + '; '.join(result['caveats']) if result['caveats'] else ''))
        elif args.cmd == 'events':
            course_json = json.loads(args.course.read_text())
            route = args.route.read_bytes()
            markers = checked_course_markers(args.circuit, course_json, route)
            spawn_y, race_spawn_y = 0.0, None
            if args.collision:
                spawn_y, race_spawn_y = spawn_heights(args.collision, markers)
            written, skipped = write_events(args.circuit, course_json, route, args.files, args.out_dir,
                                            spawn_y, race_spawn_y=race_spawn_y)
            trial = race_record('TIMEATTACK', [('Circuit', args.circuit), ('Laps', '3')])
            (args.out_dir / 'time_attack.bin').write_bytes(
                packet_v2(markers, route, trial, 0, spawn_y=spawn_y, race_spawn_y=race_spawn_y))
            print('%s: %d event packets%s' % (args.circuit, len(written),
                  ('; skipped ' + '; '.join(skipped)) if skipped else ''))
        else:
            chapter, event = find_event(args.chapters, args.circuit)
            args.out.unlink(missing_ok=True)
            if event is None:
                print('%s: no dry FASTEST HOTLAP event; no event packet written' % args.circuit)
                return 0
            course_json = json.loads(args.course.read_text())
            spawn_y = 0.0
            if args.collision:
                a = course_json['selected']['markers']['StartPos']['a']
                spawn_y = ground_heights(args.collision, {'StartPos': a})['StartPos']
            args.out.write_bytes(packet(course_json, event, args.route.read_bytes(), spawn_y))
            print('%s: event from %s, %d laps, target %d ms' % (args.circuit, chapter, event['laps'], event['target_ms']))
    except ValueError as ex:
        print('FAIL: %s' % ex, file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
