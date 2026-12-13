#!/usr/bin/env python3
"""Bind owner score inputs to the selected event and rendered car mesh."""
import argparse
import json
import math
import os
from pathlib import Path
import re
import struct
import sys
from tempfile import TemporaryDirectory
sys.path.insert(0,str(Path(__file__).resolve().parent))
from prepare_race_event import fnv
from race_event import sections


def owner_parameters(cars, manifest, identity):
    groups=sections(cars)
    general=[fields for kind,fields in groups if kind=='GENERAL CAR']
    selected=[fields for kind,fields in groups if kind=='CAR' and ('Ident',identity) in fields]
    if len(general)!=1 or len(selected)!=1:
        raise ValueError('expected one GENERAL CAR and selected car')
    def unique(fields,key):
        values=[value for name,value in fields if name==key]
        if len(values)!=1:raise ValueError('missing or duplicate '+key)
        value=float(values[0])
        if not math.isfinite(value):raise ValueError('nonfinite '+key)
        return value
    base=unique(general[0],'BaseTime');fast=unique(general[0],'FastestTime')
    scale=unique(selected[0],'Scale')
    chapters=[]
    for file in manifest['files']:
        match=re.fullmatch(r'FRONTEND/CHAPTER(\d+)\.INI',file['name'].split(';')[0].lstrip('/').upper())
        if match:chapters.append(int(match[1]))
    if sorted(chapters)!=list(range(1,len(chapters)+1)) or not 1<=len(chapters)<=127:
        raise ValueError('chapter manifest must be unique and contiguous')
    if not .1<=scale<=16 or not 0<fast<=base<=36000:
        raise ValueError('score input outside runtime bounds')
    return len(chapters), scale, base, fast


def score_context(parameters, event, vehicle_hash, chapter):
    chapters, scale, base, fast = parameters
    target = struct.unpack_from('<I', event, 12)[0]
    if not 1 <= chapter <= chapters or not 0 < target < 36000000:
        raise ValueError('score chapter or target outside runtime bounds')
    return struct.pack('<4s6I3fI', b'MSRK', 1, fnv(event), vehicle_hash, target,
                       chapter, chapters, scale, base, fast, 0)


def opponent_cars(disc, model):
    """Race index -> CARS.INI row of each Opponent= in order, for the STREET RACE / ONE ON ONE handicap
    0x8c05b6ec. Opponent name -> OPPONENTS.INI Car= -> CARS.INI row by Ident, else Style, else row 0
    (0x8c013d70)."""
    cars = [dict(fields) for kind, fields in sections(disc.read('CARS.INI')) if kind == 'CAR']
    entries = {fields['Name']: fields['Car'] for fields in
               (dict(f) for kind, f in sections(disc.read('OPPONENTS.INI')) if kind == 'OPPONENT')}

    def car(name):
        wanted = entries.get(name)
        if wanted is None:
            return None
        for key in ('Ident', 'Style'):
            for index, row in enumerate(cars):
                if row.get(key) == wanted:
                    return index
        return 0

    result = {}
    for race in model['races']:
        field = [car(value) for key, value in race['kv'] if key.lower() == 'opponent']
        if 1 <= len(field) <= 5 and None not in field:
            result[race['index']] = field
    return result


def opponent_scales(files_root):
    """opponent_cars as car Scales."""
    import frontend_dump
    disc = frontend_dump.Disc(str(files_root))
    scales = [float(dict(fields)['Scale']) for kind, fields in sections(disc.read('CARS.INI')) if kind == 'CAR']
    return {race: [scales[i] for i in field]
            for race, field in opponent_cars(disc, frontend_dump.build_model(disc)).items()}


def opponent_context(parameters, event, vehicle_hash, chapter, scales):
    """MSRK v2 (56 bytes): score inputs of a STREET RACE or ONE ON ONE."""
    chapters, scale, _, _ = parameters
    if not 1 <= chapter <= chapters or not 1 <= len(scales) <= 5 or not all(.1 <= v <= 16 for v in scales):
        raise ValueError('score chapter or opponent car outside runtime bounds')
    return struct.pack('<4s6If5fI', b'MSRK', 2, fnv(event), vehicle_hash, len(scales), chapter, chapters,
                       scale, *(list(scales) + [0.0] * (5 - len(scales))), 0)


def packet(cars,manifest,event,vehicle,identity,chapter):
    if len(event)!=128 or event[:8]!=struct.pack('<4sI',b'MSRE',1):
        raise ValueError('expected selected event v1')
    return score_context(owner_parameters(cars, manifest, identity), event, fnv(vehicle), chapter)


def bind_named_packet(context, standalone, named, vehicle, route, race_index):
    """Preserve the selected score context when binding its named Chapter packet."""
    if len(context) != 44 or context[:8] != b'MSRK\x01\0\0\0' or context[40:] != b'\0' * 4:
        raise ValueError('expected a supported, complete MSRK score context')
    if len(standalone) != 128 or standalone[:8] != b'MSRE\x01\0\0\0':
        raise ValueError('expected the original standalone v1 event packet')
    if len(named) != 192 or named[:8] != b'MSRE\x02\0\0\0':
        raise ValueError('expected a complete named v2 event packet')

    original_hash, car_hash, target, chapter = struct.unpack_from('<4I', context, 8)
    if original_hash != fnv(standalone) or car_hash != fnv(vehicle):
        raise ValueError('score context does not bind the supplied original event and vehicle')
    if not 1 <= chapter <= 25 or not 0 <= race_index <= 584:
        raise ValueError('score context chapter or named event index is outside the supported range')
    if named[128:132] != bytes((0, 0, 0, 1)) or struct.unpack_from('<2i', named, 136) != (chapter - 1, race_index):
        raise ValueError('expected the selected single-circuit FASTEST HOTLAP chapter and race')
    flags = struct.unpack_from('<I', named, 164)[0]
    if named[132:134] != b'\0\0' or named[135] or flags not in (0, 1):
        raise ValueError('named event must use dry, clear conditions and the default HOTLAP spawn')

    laps, original_target = struct.unpack_from('<2I', standalone, 8)
    if not 1 <= laps <= 32 or not 0 < target < 36000000 or original_target != target:
        raise ValueError('standalone lap count or score target is invalid')
    if not 1 <= len(route) <= 65536 or struct.unpack_from('<I', standalone, 28)[0] != fnv(route):
        raise ValueError('standalone event does not bind the selected route')
    # Countdown and the start height are wired independently in the two packets.
    countdown = struct.unpack_from('<I', named, 16)[0]
    start_height = struct.unpack_from('<f', named, 36)[0]
    if countdown > 10000 or not abs(start_height) < 8192:
        raise ValueError('named event countdown or start height is out of range')
    if (standalone[8:16], standalone[20:36], standalone[40:128]) != (named[8:16], named[20:36], named[40:128]):
        raise ValueError('named event differs in laps, target, cadence, route, or crossing geometry')

    return context[:8] + struct.pack('<I', fnv(named)) + context[12:]


def build_named_contexts(cars, manifest, event_dir, vehicle, route, identity, opponents=None):
    """Score files for every Chapter race the port can start and score: HOTLAP (all Types share
    the rule 0x8c05bacc), TIMED RUN, speed, OVERTAKE and LAP CHALLENGE (0x8c05bbec, 0x8c05bd34,
    0x8c05bacc) and, with `opponents`, STREET RACE
    and ONE ON ONE. The scorer reads no weather."""
    parameters = owner_parameters(cars, manifest, identity)
    if not 1 <= len(route) <= 65536:
        raise ValueError('selected route size is outside runtime bounds')
    route_hash = fnv(route)
    vehicle_hash = fnv(vehicle)
    pending = []
    for path in sorted(event_dir.glob('R[0-9][0-9][0-9]_C[0-9]*.bin')):
        if not re.fullmatch(r'R\d{3}_C\d+\.bin', path.name):   # a roster's R..._opp*_carparams.bin
            continue
        with path.open('rb') as source:
            event = source.read(193)
        if len(event) != 192 or event[:8] != struct.pack('<4sI', b'MSRE', 2):
            raise ValueError(f'{path.name}: expected a complete v2 event packet')
        mode, subtype = event[128:130]
        slot, circuit_count = event[130:132]
        solo_hotlap = mode == 0 and subtype <= 5 and circuit_count == 1
        timed_run = mode == 1 and subtype == 0     # its opponents are traffic: the scorer ignores them
        versus = mode in (3, 5) and subtype == 0 and opponents is not None
        speed = mode == 6 and 5 <= subtype <= 7 and circuit_count == 1
        field = mode == 6 and subtype in (9, 10) and circuit_count == 1   # the scorer reads no opponent car
        if not (solo_hotlap or timed_run or versus or speed or field):
            continue
        opponent_count, flags = struct.unpack_from('<2I', event, 160)
        if ((solo_hotlap or speed) and opponent_count) or event[134] or flags not in (0, 1):
            continue  # Only rules with the reviewed spawn forms.
        chapter, race = struct.unpack_from('<2i', event, 136)
        laps, _, countdown, refresh, blanks, route_id = struct.unpack_from('<3If2I', event, 8)
        no_lap_limit = ((speed and subtype == 5) or field) and laps == 0   # these end on the clock
        if chapter == -1:
            continue
        if (event[135] or not 0 <= race <= 584 or not 0 <= slot < circuit_count <= 16 or path.name != f'R{race:03d}_C{slot}.bin' or
            not (1 <= laps <= 32 or no_lap_limit) or countdown > 10000 or not 20 <= refresh <= 120 or
            not 1 <= blanks <= 4 or route_id != route_hash):
            raise ValueError(f'{path.name}: event metadata disagrees with its route or catalog slot')
        if versus:
            scales = opponents.get(race)
            if scales is None or len(scales) != opponent_count:
                continue
            context = opponent_context(parameters, event, vehicle_hash, chapter + 1, scales)
        else:
            context = score_context(parameters, event, vehicle_hash, chapter + 1)
        companion = path.with_suffix('.kudos')
        if companion.exists():
            with companion.open('rb') as source:
                if source.read(len(context) + 1) != context:
                    raise ValueError(f'{companion.name}: a different scoring context already exists')
        else:
            pending.append((companion, context))
    if pending:
        with TemporaryDirectory(prefix='.kudos-', dir=event_dir) as staged:
            for companion, context in pending:
                (Path(staged) / companion.name).write_bytes(context)
            for companion, _ in pending:
                (Path(staged) / companion.name).replace(companion)
    return len(pending)


def main_named(argv):
    ap = argparse.ArgumentParser(description='Build score inputs for the scored named Chapter events')
    for name in ('cars', 'manifest', 'event_dir', 'vehicle', 'route'):
        ap.add_argument(name, type=Path)
    ap.add_argument('--car-id', default='ASTRA_SPORT')
    ap.add_argument('--files', type=Path, help='decoded disc root: also write STREET RACE / ONE ON ONE inputs')
    args = ap.parse_args(argv)
    if not args.event_dir.is_dir():
        ap.error('event_dir must be an existing directory')
    count = build_named_contexts(args.cars.read_bytes(), json.loads(args.manifest.read_text()),
                                 args.event_dir, args.vehicle.read_bytes(), args.route.read_bytes(),
                                 args.car_id, opponent_scales(args.files) if args.files else None)
    print(f'Named Chapter scoring: {count} new companions')


def disc_manifest(files_root):
    """The chapter list owner_parameters needs, read from the decoded disc (FRONTEND/CHAPTER<n>.INI)."""
    names = sorted(n for n in os.listdir(Path(files_root) / 'FRONTEND') if re.fullmatch(r'CHAPTER\d+\.INI', n.upper()))
    return {'files': [{'name': 'FRONTEND/' + n} for n in names]}


def scene_roots(pack):
    """Every folder of a pack that holds race packets: the pack root and circuits/<name>."""
    pack = Path(pack)
    roots = [pack] if (pack / 'events').is_dir() else []
    roots += sorted(p.parent for p in pack.glob('circuits/*/events') if p.is_dir())
    return roots


def build_pack_contexts(pack, files_root, car_id='ASTRA_SPORT'):
    """Write the .kudos companions of every race packet of a built pack (the retrofit of
    build_romfs.sh step "named"): one pass over the pack root and circuits/*. Each scene root binds
    its own selected_route.txt and models/vehicle_source.msh (the number plate differs by region).
    Returns (roots done, new files, roots skipped for lack of route or car mesh)."""
    import frontend_dump
    disc = frontend_dump.Disc(str(files_root))
    cars = disc.read('CARS.INI')
    manifest = disc_manifest(files_root)
    opponents = opponent_cars(disc, frontend_dump.build_model(disc))
    scales = [float(dict(f)['Scale']) for k, f in sections(cars) if k == 'CAR']
    opponents = {race: [scales[i] for i in field] for race, field in opponents.items()}
    done = new = 0
    skipped = []
    for root in scene_roots(pack):
        route, vehicle = root / 'selected_route.txt', root / 'models' / 'vehicle_source.msh'
        if not route.is_file() or not vehicle.is_file():
            skipped.append(str(root.relative_to(pack)) or '.')
            continue
        new += build_named_contexts(cars, manifest, root / 'events', vehicle.read_bytes(), route.read_bytes(),
                                    car_id, opponents)
        done += 1
    return done, new, skipped


def missing_companions(pack):
    """Chapter race packets of a pack (chapter >= 0) that still have no .kudos file."""
    missing = []
    for root in scene_roots(pack):
        for path in sorted((root / 'events').glob('R[0-9][0-9][0-9]_C[0-9]*.bin')):
            if not re.fullmatch(r'R\d{3}_C\d+\.bin', path.name) or path.with_suffix('.kudos').exists():
                continue
            event = path.read_bytes()[:193]
            if len(event) == 192 and struct.unpack_from('<i', event, 136)[0] >= 0:
                missing.append(str(path.relative_to(pack)))
    return missing


def main_pack(argv):
    ap = argparse.ArgumentParser(description='Write the .kudos companions for every circuit of a built pack')
    ap.add_argument('pack', type=Path)
    ap.add_argument('--files', type=Path, required=True, help='decoded disc root (work/files)')
    ap.add_argument('--car-id', default='ASTRA_SPORT')
    ap.add_argument('--check', action='store_true', help='exit 1 if a Chapter race packet has no .kudos afterwards')
    args = ap.parse_args(argv)
    done, new, skipped = build_pack_contexts(args.pack, args.files, args.car_id)
    print(f'Pack Chapter scoring: {done} scene roots, {new} new companions, {len(skipped)} skipped {skipped}')
    missing = missing_companions(args.pack)
    print('Without .kudos (Chapter races): %d %s' % (len(missing), missing[:5]))
    if args.check:
        print('KUDOS-PACK-RESULT: ' + ('PASS' if not missing and not skipped else 'FAIL'))
        return 0 if not missing and not skipped else 1


def main():
    if sys.argv[1:2] == ['named']:
        return main_named(sys.argv[2:])
    if sys.argv[1:2] == ['pack']:
        return main_pack(sys.argv[2:])
    ap=argparse.ArgumentParser(description=__doc__)
    for name in ('cars','manifest','event','vehicle','output'):ap.add_argument(name,type=Path)
    ap.add_argument('--car-id',default='ASTRA_SPORT');ap.add_argument('--chapter',type=int,default=1)
    ap.add_argument('--named-event',type=Path,help='bind the same context to this existing v2 event sibling')
    ap.add_argument('--route',type=Path,help='selected route required when binding a named event')
    ap.add_argument('--race-index',type=int,help='expected Chapter catalog index of the named event')
    args=ap.parse_args()
    binding = (args.named_event, args.route, args.race_index)
    if any(item is not None for item in binding) and any(item is None for item in binding):
        ap.error('--named-event, --route and --race-index must be supplied together')
    event = args.event.read_bytes()
    vehicle = args.vehicle.read_bytes()
    context = packet(args.cars.read_bytes(),json.loads(args.manifest.read_text()),
                     event,vehicle,args.car_id,args.chapter)
    if args.named_event is not None:
        if args.named_event.name != f'R{args.race_index:03d}_C0.bin':
            ap.error('named event filename disagrees with --race-index')
        companion = args.named_event.with_suffix('.kudos')
        if companion.resolve() == args.output.resolve():
            ap.error('standalone output and named companion must be separate files')
        with args.named_event.open('rb') as source:
            named = source.read(193)
        with args.route.open('rb') as source:
            route = source.read(65537)
        named_context = bind_named_packet(context, event, named, vehicle, route, args.race_index)
        with TemporaryDirectory(prefix='.kudos-', dir=companion.parent) as staged:
            path = Path(staged) / companion.name
            path.write_bytes(named_context)
            args.output.write_bytes(context)
            path.replace(companion)
        print('Named HOTLAP scoring: context bound to',companion.name)
    else:
        args.output.write_bytes(context)
    print('HOTLAP scoring: owner car/general references and chapter count; bound to event and vehicle')


if __name__=='__main__':main()
