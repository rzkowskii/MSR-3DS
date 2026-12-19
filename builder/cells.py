"""Build city visibility and texture priorities for each newly converted scene.

Run this step on the builder's scratch pack, before writing the pack inventories.
The optional night scene has its own visibility data and a checksum in the day
manifest. The game uses the same city mesh with each node's triangle ranges.
"""
import argparse
import array
import ctypes
import functools
import math
import multiprocessing
import os
import struct
import subprocess
import sys
import tempfile
import zlib
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent / 'work/scripts'))
import msr_native
from catalogue import routes
import area_collision
import world_materials
from area_to_msh import write_msh
from pak_unpack import unpak
from prepare_race_event import fnv
from prepare_user_assets import TEXF_HEADER, city_material_paths

CELLS_HEADER = struct.Struct('<4s2H7I')
CELL_NODE = struct.Struct('<6fI2H2BH')
CELL_RANGE = struct.Struct('<I2H')
PVS_HEADER = struct.Struct('<4s2I')
MESH_BYTES, CORNER_BYTES = 32, 20
RANK_UNSEEN = 255                     # ranks 0..254 are the textures that won a pixel
SIGN_KLASS, DRESSING_KLASS, ROUTE_KLASS = 2, 0, 0   # barrier top node, barrier child mesh, route mesh
RADIUS = 2000.0                       # same radius as world_materials.py
# VRAM ranking camera; lens = CAM_RACE_TAN_X / Y of proto/source/camera_race.h.
STEP_M, BACK_M, UP_M, YAWS = 12.0, 4.7, 1.8, (0.0, 30.0, -30.0)
TAN_X, TAN_Y, FAR_Z = 400.0 / 480.0, 240.0 / (480.0 * 0.9), 2500.0


class CellsError(ValueError):
    pass


def require(ok, message):
    if not ok:
        raise CellsError(message)


# ---------------------------------------------------------------- disc data

def read_pak(path):
    data = path.read_bytes()
    return unpak(data) if data[:4] == b'Pak\x1b' else data


@functools.lru_cache(maxsize=4)
def area_files(files, area, variant):
    """Decoded P, T and R files of one area."""
    prefix = {'day': 'DY', 'night': 'NT'}[variant]
    base = Path(files) / 'GAME' / 'AREAS'
    return tuple(read_pak(base / f'{area}.{prefix}{kind}') for kind in 'PTR')


def pvs_block(p):
    """The visibility block of a decoded P file."""
    require(len(p) >= 0x80, 'P file is truncated')
    start = 0x60 + struct.unpack_from('<I', p, 0x70)[0]
    end = 0x60 + struct.unpack_from('<I', p, 0x78)[0]
    require(0x80 < start and start + 4 <= end <= len(p), 'visibility block outside the P file')
    block = p[start:end]
    unit, = struct.unpack_from('<I', block)
    require(unit in (8, 12, 16, 20) and (len(block) - 4) % unit == 0, f'unexpected visibility unit {unit}')
    return block


def check_streams(block, subtree, ids):
    """Every stream must use exactly the units up to the next id (the last one up to the end of the block)."""
    unit, = struct.unpack_from('<I', block)
    units = (len(block) - 4) // unit
    ordered = sorted(ids)
    require(ordered, 'the road grid names no visibility stream')
    require(ordered[-1] < units, f'visibility id {ordered[-1]} outside the block of {units} units')
    count = len(subtree)
    for number, vid in enumerate(ordered):
        base, node, bit = 4 + vid * unit, 0, 0
        while node < count:
            at = base + (bit >> 3)
            require(at < len(block), f'visibility stream {vid} runs past the block')
            node += 1 + subtree[node] if block[at] >> (bit & 7) & 1 else 1
            bit += 1
        used = (bit + unit * 8 - 1) // (unit * 8)
        gap = (ordered[number + 1] if number + 1 < len(ordered) else units) - vid
        require(used == gap, f'visibility stream {vid} uses {used} units but the next starts {gap} later')
    return len(ordered)


@functools.lru_cache(maxsize=4)
def road_grid(files, area, variant):
    return area_collision.decode(area_files(files, area, variant)[0])


def check_collision(path, grid):
    """selected_collision.bin (MSCG) must hold the P file's road triangles, visibility ids included."""
    data = path.read_bytes()
    require(len(data) >= 32 and data[:4] == b'MSCG', f'{path.name} is not a collision grid')
    _, version, vertices, cells = struct.unpack_from('<4sIII', data)
    require(version == 1 and vertices == len(grid['vertices']) and cells == len(grid['cells']),
            f'{path.name} differs from the P file in size')
    require(data[32:32 + 12 * vertices] == b''.join(struct.pack('<3f', *p) for p in grid['vertices']),
            f'{path.name} vertices differ from the P file')
    at = 32 + 12 * vertices
    for cell in grid['cells']:
        x, z, triangles, edges = struct.unpack_from('<hhII', data, at)
        at += 12
        require((x, z) == cell['key'] and triangles == len(cell['triangles']),
                f'{path.name} cell {cell["key"]} differs from the P file')
        for k, record in enumerate(cell['triangles']):
            require(struct.unpack_from('<4H', data, at + 8 * k) == record,
                    f'{path.name} road triangle {k} of cell {cell["key"]} differs from the P file')
        at += 8 * (triangles + edges)
    require(at == len(data), f'{path.name} has trailing data')


# ---------------------------------------------------------------- cells

def build_cells(p, t, r, route_index, radius=RADIUS):
    """Group the area as world_materials does and turn the bookkeeping into nodes and ranges."""
    entries = world_materials.area_textures.entries(t)
    tree, runs = [], []
    groups = world_materials.world_groups(p, t, entries, r, route_index, radius, nodes=tree, runs=runs)
    materials = sorted(groups)
    batch_of = {material: batch for batch, material in enumerate(materials)}
    first, batches = 0, []
    for material in materials:
        count = 3 * len(groups[material])
        batches.append((first, count, 'textures/city_%03d.tex' % (material & 0x0fffffff)))
        first += count

    by_node = [dict() for _ in tree]
    for node, material, start, triangles in runs:
        batch = batch_of[material]
        corner = batches[batch][0] + 3 * start
        if batch in by_node[node]:
            have = by_node[node][batch]
            require(have[0] + 3 * have[1] == corner, f'node {node} batch {batch} is not one run of corners')
            have[1] += triangles
        else:
            by_node[node][batch] = [corner, triangles]

    subtree = [0] * len(tree)
    open_nodes = []                                     # (number, depth, kind)
    for number, (kind, _, (_, depth, _)) in enumerate(tree):
        while open_nodes and (open_nodes[-1][1] >= depth or open_nodes[-1][2] != kind):
            done = open_nodes.pop()[0]
            subtree[done] = number - done - 1
        open_nodes.append((number, depth, kind))
    for done, _, _ in open_nodes:
        subtree[done] = len(tree) - done - 1

    nodes, ranges, top_class = [], [], 0
    for number, (kind, (centre, half, _, _), (_, depth, flags)) in enumerate(tree):
        if kind == world_materials.KIND_CITY:
            if depth == 0:
                top_class = flags & 7
            klass = top_class
        elif kind == world_materials.KIND_BARRIER:
            klass = SIGN_KLASS if depth == 0 else DRESSING_KLASS
        else:
            klass = ROUTE_KLASS
        require(klass < 6, f'node {number} has class {klass}')
        own = sorted(by_node[number].items())
        require(len(own) <= 0xffff and subtree[number] <= 0xffff, f'node {number} exceeds the record limits')
        nodes.append((centre, half, len(ranges), len(own), subtree[number], klass, kind))
        for batch, (corner, triangles) in own:
            require(triangles <= 0xffff and batch <= 0xffff, f'node {number} batch {batch} exceeds the record limits')
            ranges.append((corner, triangles, batch, number))
    return {'tree': tree, 'groups': groups, 'materials': materials, 'batches': batches,
            'nodes': nodes, 'ranges': ranges, 'corners': first}


def check_coverage(ranges, batches, corners):
    """Every corner of the mesh in exactly one range, and every range inside its batch."""
    expected = 0
    for corner, triangles, batch, _ in sorted(ranges):
        require(corner == expected, f'corners {min(corner, expected)}.. are covered '
                f'{"twice" if corner < expected else "by no range"}')
        start, count, _ = batches[batch]
        require(start <= corner and corner + 3 * triangles <= start + count, f'a range leaves batch {batch}')
        expected += 3 * triangles
    require(expected == corners, f'ranges end at corner {expected} of {corners}')


def rebuild_mesh(groups, materials):
    merged = [tri for material in materials for tri in groups[material]]
    with tempfile.TemporaryDirectory(prefix='msr-cells-') as scratch:
        path = Path(scratch) / 'city.msh'
        write_msh(path, merged, diagnostic_lighting=False, unindexed=True)
        return path.read_bytes()


def check_mesh(mesh, rebuilt, cells):
    """Compare every range with the pack's mesh, and every corner with its node's own vertices.
    Returns (corner positions as fixed-point triples, and per kind the largest distance a corner lies outside the box
    of its node or of an ancestor whose box a hierarchical cull tests; city top nodes only get the visibility test)."""
    require(len(mesh) == len(rebuilt) and mesh[:MESH_BYTES] == rebuilt[:MESH_BYTES],
            f'city mesh has {(len(mesh) - MESH_BYTES) // CORNER_BYTES} corners, '
            f'the disc grouping {(len(rebuilt) - MESH_BYTES) // CORNER_BYTES}')
    positions = list(struct.iter_unpack('<3i8x', memoryview(mesh)[MESH_BYTES:]))
    outside = [0.0, 0.0, 0.0]
    parent, open_nodes = [-1] * len(cells['nodes']), []
    for number, node in enumerate(cells['nodes']):
        while open_nodes and number > open_nodes[-1][1]:
            open_nodes.pop()
        parent[number] = open_nodes[-1][0] if open_nodes else -1
        open_nodes.append((number, number + node[4]))
    for corner, triangles, batch, number in cells['ranges']:
        low, high = MESH_BYTES + CORNER_BYTES * corner, MESH_BYTES + CORNER_BYTES * (corner + 3 * triangles)
        if mesh[low:high] != rebuilt[low:high]:
            for k in range(corner, corner + 3 * triangles):
                at = MESH_BYTES + CORNER_BYTES * k
                if mesh[at:at + CORNER_BYTES] != rebuilt[at:at + CORNER_BYTES]:
                    field = 'position' if mesh[at:at + 12] != rebuilt[at:at + 12] else 'colour or uv'
                    raise CellsError(f'mesh mismatch ({field}) at corner {k}, node {number}, batch {batch}')
        kind, (centre, half, verts, _), _ = cells['tree'][number]
        own = {tuple(round((centre[a] + v[a]) * 262144) for a in range(3)) for v in verts}
        points = positions[corner:corner + 3 * triangles]
        for k, point in enumerate(points, corner):
            require(point in own, f'corner {k} is not a vertex of node {number} (batch {batch})')
        low = [min(point[a] for point in points) / 262144 for a in range(3)]
        high = [max(point[a] for point in points) / 262144 for a in range(3)]
        box = number
        while box >= 0 and (kind != world_materials.KIND_CITY or parent[box] >= 0):
            c, h = cells['nodes'][box][:2]
            outside[kind] = max(outside[kind], *(c[a] - h[a] - low[a] for a in range(3)),
                                *(high[a] - c[a] - h[a] for a in range(3)))
            box = parent[box]
    return positions, outside


def encode_cells(cells, mesh_fnv, materials_crc, ranks):
    nodes, ranges = cells['nodes'], cells['ranges']
    city = sum(node[6] == world_materials.KIND_CITY for node in nodes)
    out = [CELLS_HEADER.pack(b'MSCC', 1, CELLS_HEADER.size, cells['corners'], len(cells['batches']),
                             mesh_fnv, materials_crc, len(nodes), city, len(ranges))]
    for centre, half, first, count, subtree, klass, kind in nodes:
        out.append(CELL_NODE.pack(*centre, *half, first, count, subtree, klass, kind, 0))
    out += [CELL_RANGE.pack(corner, triangles, batch) for corner, triangles, batch, _ in ranges]
    out.append(bytes(ranks))
    return b''.join(out)


# ---------------------------------------------------------------- VRAM rank

def build_kernel(folder):
    native = msr_native.library()
    if native:
        return str(native)
    # Compile locally for other architectures.
    library = Path(folder) / ('city_coverage.dylib' if sys.platform == 'darwin' else 'city_coverage.so')
    subprocess.run(['cc', '-std=c11', '-O2', '-ffp-contract=off', '-shared', '-fPIC',
                    str(HERE / 'city_coverage.c'), '-lm', '-o', str(library)], check=True, timeout=60)
    return str(library)


def coverage(library, positions, tri_batch, blend, cameras):
    """pixels[frame][batch] from the C kernel. positions: flat floats, 9 per triangle."""
    kernel = ctypes.CDLL(library).cityCoverage
    kernel.restype = None
    batches, frames, triangles = len(blend), len(cameras) // 12, len(tri_batch)
    require(0 < frames <= 16384 and len(cameras) == 12 * frames, 'invalid camera samples')
    require(0 < triangles <= 0xffffffff and len(positions) == triangles * 9, 'invalid triangle array')
    require(0 < batches <= 1024 and max(tri_batch) < batches, 'invalid triangle material indices')
    counts = array.array('I', bytes(4 * batches * frames))
    pointer = lambda kind, data: (kind * len(data)).from_buffer(data)
    kernel(pointer(ctypes.c_float, positions), pointer(ctypes.c_uint16, tri_batch), ctypes.c_uint32(triangles),
           pointer(ctypes.c_uint8, blend), ctypes.c_uint32(batches), pointer(ctypes.c_float, cameras),
           ctypes.c_uint32(frames), ctypes.c_float(TAN_X), ctypes.c_float(TAN_Y), ctypes.c_float(FAR_Z),
           pointer(ctypes.c_uint32, counts))
    return [counts[f * batches:(f + 1) * batches] for f in range(frames)]


def read_route(path):
    lines = path.read_text(encoding='ascii').split('\n')
    require(lines[0].strip() == 'MSRRT1', f'{path.name} is not a route file')
    points = [tuple(map(float, line.split()[:2])) for line in lines[2:2 + int(lines[1])]]
    require(len(points) >= 2, f'{path.name} has no route')
    return points


def route_cameras(points, grid):
    """12 floats per camera, and the number of samples that found no road under them."""
    by_key = {}
    for cell in grid['cells']:
        by_key.setdefault(tuple(cell['key']), []).append(cell)
    cameras, height, off_road, carry, waiting = array.array('f'), None, 0, 0.0, []
    for (ax, az), (bx, bz) in zip(points, points[1:]):
        length = math.hypot(bx - ax, bz - az)
        if length == 0:
            continue
        dx, dz = (bx - ax) / length, (bz - az) / length
        along = carry
        while along < length:
            x, z = ax + dx * along, az + dz * along
            local = (math.floor((x - grid['origin_and_scale'][0]) / 16),
                     math.floor((z - grid['origin_and_scale'][1]) / 16))
            hits = area_collision.vertical_hits({**grid, 'cells': by_key.get(local, [])}, x, z)
            if hits:
                height = max(hits) if height is None else min(hits, key=lambda y: abs(y - height))
            else:
                off_road += 1
            waiting.append((x, z, dx, dz))
            if height is not None:
                for sx, sz, ux, uz in waiting:
                    for yaw in YAWS:
                        c, s = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
                        fx, fz = ux * c - uz * s, ux * s + uz * c
                        cameras.extend((sx - fx * BACK_M, height + UP_M, sz - fz * BACK_M,
                                        fx, 0.0, fz, -fz, 0.0, fx, 0.0, 1.0, 0.0))
                waiting = []
            along += STEP_M
        carry = along - length
    require(len(cameras), 'no route sample has road under it')
    return cameras, off_road


def texture_sizes(folder, fields, table, paths):
    """GPU bytes of every city texture the pack holds, by path."""
    sizes = {}
    archive = fields.get('city_texture_archive')
    if archive:
        with (folder / archive).open('rb') as stream:
            magic, count, crc = struct.unpack('<4sII', stream.read(12))
            require(magic == b'MTX1' and count == len(paths) and crc == zlib.crc32(table),
                    f'{archive} does not belong to city_materials.txt')
            for token in paths:
                name_crc, = struct.unpack('<I', stream.read(4))
                header = TEXF_HEADER.unpack(stream.read(TEXF_HEADER.size))
                require(name_crc == zlib.crc32(token) and header[0] == b'TEXF', f'{archive} row order differs')
                sizes[token.decode('ascii')] = header[7]
                stream.seek(header[7], os.SEEK_CUR)
    else:
        for token in set(paths):
            with (folder / token.decode('ascii')).open('rb') as stream:
                sizes[token.decode('ascii')] = TEXF_HEADER.unpack(stream.read(TEXF_HEADER.size))[7]
    return sizes


def rank_textures(frames, names, sizes):
    """Rank per batch (0 best) from pixels per byte."""
    pixels = {name: 0 for name in names}
    for frame in frames:
        for batch, count in enumerate(frame):
            pixels[names[batch]] += count
    order = sorted((name for name in pixels if pixels[name]),
                   key=lambda name: (-pixels[name] / sizes[name], -pixels[name], name))
    # A u8 holds fewer ranks than a city has textures: scale the positions, so that the order is never lost.
    rank = {name: number * RANK_UNSEEN // max(len(order), RANK_UNSEEN) for number, name in enumerate(order)}
    return [rank.get(name, RANK_UNSEEN) for name in names]


def manifest_fields(text):
    lines = [line.strip() for line in text.splitlines()]
    require(next((line for line in lines if line and not line.startswith('#')), '') == 'MSR3', 'not an MSR3 manifest')
    return dict(line.split('=', 1) for line in lines if '=' in line and not line.startswith('#'))


def _manifest(text, pair):
    discard = {'night_manifest_fnv', 'city_cells', 'city_pvs'}
    lines = [line for line in text.splitlines() if line.partition('=')[0].strip() not in discard]
    # Keep the mesh, material archive and visibility references together.
    at = next((i + 1 for i, line in enumerate(lines) if line.startswith('city_texture_archive=')), len(lines))
    lines[at:at] = ['city_cells=city_cells.bin', 'city_pvs=city_pvs.bin']
    if pair:
        lines.append(f'night_manifest_fnv={pair[1]:08x}')
    return ('\n'.join(lines) + '\n').encode('utf-8')


def scene(folder, files, slots, library, variant, pair=None):
    manifest = folder / 'manifest.txt'
    require(not folder.is_symlink() and not manifest.is_symlink(), 'scene paths must be local files')
    text = manifest.read_text(encoding='utf-8')
    fields = manifest_fields(text)
    circuit = fields.get('circuit_id')
    require(circuit in slots and fields.get('scene_variant') == variant, 'invalid scene or circuit')
    require(fields.get('city') == 'models/stjames_city.msh', 'unexpected city mesh path')
    require(fields.get('city_texture_archive') in (None, 'city_textures.bin'), 'unexpected texture archive')
    if pair:
        require(pair[0] == circuit, 'day and night scenes belong to different circuits')
    print(f"Building visibility for {circuit} ({variant})", flush=True)
    area = circuit.split()[0]
    route_index = slots[circuit]
    p, t, r = area_files(files, area, variant)
    cells = build_cells(p, t, r, route_index)
    check_coverage(cells['ranges'], cells['batches'], cells['corners'])
    mesh = (folder / fields['city']).read_bytes()
    positions, _ = check_mesh(mesh, rebuild_mesh(cells['groups'], cells['materials']), cells)
    table, paths = city_material_paths(folder / 'city_materials.txt', cells['corners'])
    rows = [row.split() for row in table.decode('ascii').splitlines()[1:]]
    require([(int(a), int(b), c) for a, b, c, *_ in rows] == cells['batches'],
            'city_materials.txt batches differ from the disc grouping')

    grid = road_grid(files, area, variant)
    block = pvs_block(p)
    city_nodes = sum(node[6] == world_materials.KIND_CITY for node in cells['nodes'])
    ids = {record[3] for cell in grid['cells'] for record in cell['triangles']}
    check_streams(block, [node[4] for node in cells['nodes'][:city_nodes]], ids)
    check_collision(folder / 'selected_collision.bin', grid)

    sizes = texture_sizes(folder, fields, table, paths)
    cameras, _ = route_cameras(read_route(folder / 'selected_route.txt'), grid)
    flat = array.array('f', (value / 262144 for point in positions for value in point))
    tri_batch = array.array('H')
    for batch, (_, count, _) in enumerate(cells['batches']):
        tri_batch.extend([batch] * (count // 3))
    blend = array.array('B', (1 if len(row) >= 4 and row[3] == '2' else 0 for row in rows))
    frames = coverage(library, flat, tri_batch, blend, cameras)
    ranks = rank_textures(frames, [batch[2] for batch in cells['batches']], sizes)

    encoded = encode_cells(cells, fnv(mesh), zlib.crc32(table), ranks)
    pvs = PVS_HEADER.pack(b'MSPV', 1, len(block)) + block

    for name, data in [('city_cells.bin', encoded), ('city_pvs.bin', pvs)]:
        with (folder / name).open('xb') as target:
            target.write(data)
    result = _manifest(text, pair)
    manifest.write_bytes(result)
    return circuit, fnv(result)


def _circuit(folder, files, slots, library):
    # Build the pair on the same worker so that the day checksum uses the final night manifest.
    night = folder / 'night'
    pair = scene(night, files, slots, library, 'night') if night.is_dir() else None
    scene(folder, files, slots, library, 'day', pair)


def add(pack, files, jobs=1):
    """Populate all loose scenes in a fresh scratch pack. The caller stamps it afterwards."""
    require(1 <= jobs <= 32, 'choose between 1 and 32 visibility workers')
    pack, files = Path(pack), Path(files)
    slots = {row['circuit']: row['slot'] for row in routes(files)}
    circuits = pack / 'circuits'
    require(not pack.is_symlink() and not circuits.is_symlink(), 'unexpected pack link')
    folders = [pack]
    if circuits.is_dir():
        folders.extend(sorted(path for path in circuits.iterdir() if path.is_dir()))
    for folder in folders:
        require(not folder.is_symlink(), 'unexpected circuit link')
    with tempfile.TemporaryDirectory(prefix='msr-visibility-') as scratch:
        convert = functools.partial(_circuit, files=files, slots=slots, library=build_kernel(scratch))
        workers = min(jobs, len(folders))
        if workers == 1:
            for folder in folders:
                convert(folder)
        else:
            with ProcessPoolExecutor(workers, mp_context=multiprocessing.get_context('spawn')) as pool:
                list(pool.map(convert, folders))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('pack', type=Path, help='newly built scratch pack')
    parser.add_argument('--files', type=Path, required=True, help='extracted work/files')
    parser.add_argument('--jobs', type=int, default=1, help='visibility workers (1 to 32)')
    args = parser.parse_args()
    try:
        add(args.pack, args.files, args.jobs)
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        parser.exit(1, f'Cannot generate city visibility. {error}\n')
