#!/usr/bin/env python3
"""Build a material-batched city and owner-local PICA texture pack.

PNG inputs must use the verified area's texture indices (tex_NNN.png).
No texture decoding guesses or asset discovery are performed here.
"""
import argparse
import hashlib
import os
import shutil
import sys
import struct
import zlib
from collections import defaultdict
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from area_to_msh import city_nodes, triangles, write_msh
import area_textures
import area_barriers

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'scripts'))
import pica_tex
from prepare_user_assets import TEXF_HEADER


def write_city_texture(path, w, h, rgba, lower_levels=()):
    fmt = area_textures.pica_format(rgba)
    levels = []
    for width, height, pixels in lower_levels:
        level_fmt = area_textures.pica_format(pixels)
        if (fmt == 'rgb565' and level_fmt != fmt
                or fmt == 'rgba5551' and level_fmt == 'rgba4'):
            # Keep the base material's pass and alpha precision.
            print(f'{path.name}: lower mip alpha exceeds the base material format')
            levels = []
            break
        levels.append((width, height, pixels))
    out_fmt = fmt
    if out_fmt == fmt:
        picafmt, bpp, base = pica_tex.encode(fmt, w, h, rgba, premul=False)
        chain = [base] + [pica_tex.encode(fmt, lw, lh, lp, premul=False)[2] for lw, lh, lp in levels]
    if len(chain) == 1:
        pica_tex.write_tex(path, out_fmt, w, h, chain[0])
    else:
        payload = b''.join(chain)
        path.write_bytes(TEXF_HEADER.pack(b'TEXF', 2, picafmt, w, h, bpp, 1,
                                          len(payload), zlib.crc32(payload)) + payload)
    return fmt


KIND_CITY, KIND_BARRIER, KIND_ROUTE = 0, 1, 2


def publish_cached_file(staged, cached):
    """Publish a complete texture or format file shared by parallel circuit builds."""
    try:
        # Windows rename leaves the winner in place, even if another worker is
        # reading it. On POSIX the rename atomically replaces equivalent bytes.
        os.rename(staged, cached)
    except (FileExistsError, PermissionError):
        if not cached.is_file() or staged.read_bytes() != cached.read_bytes():
            raise
        staged.unlink()


def texture_cache_dir(root, area_bytes, t_bytes, mipmaps):
    """MSR_TEXTURE_CACHE: the converted city textures of one area, shared by its circuits.

    Which city_NNN.tex a material index becomes depends only on the area's P and T files, the mipmap flag and
    the converter code; the route only changes which indexes are used and how many triangles each batch has
    (city_materials.txt), never the texture. The key hashes all of those, so a changed converter is a miss.
    """
    h = hashlib.sha256()
    for part in (area_bytes, t_bytes, b'mip' if mipmaps else b''):
        h.update(hashlib.sha256(part).digest())
    here = Path(__file__).resolve().parent
    code = [Path(__file__).resolve(), here / 'area_textures.py', Path(__file__).resolve().parents[3] / 'scripts' / 'pica_tex.py']
    for path in code:
        h.update(hashlib.sha256(path.read_bytes()).digest())
    return Path(root) / h.hexdigest()[:32]


def world_groups(area, data, texture_entries, route_data, route_index, radius, nodes=None, runs=None):
    """The city mesh: {material word: [triangle]}; the mesh holds the groups in material-word order.

    data and texture_entries are the decoded T file and its texture list (both None without one);
    route-mesh textures are appended to texture_entries. tools/add_city_cells.py calls this too, so
    that its ranges come from the same grouping as the .msh: nodes, if given, receives one
    (kind, (centre, half, verts, strips), (offset, depth, flag byte)) per tree node in visit order, and
    runs one (node number, material word, first triangle within its group, triangle count) per strip
    that produced triangles.
    """
    groups = defaultdict(list)

    def add(kind, part, info, material_of):
        for node, where in zip(part, info):
            centre, half, verts, strips = node
            if nodes is not None:
                nodes.append((kind, node, where))
            for strip in strips:
                material = material_of(strip)
                before = len(groups[material])
                groups[material].extend(triangles([(centre, half, verts, [strip])], radius))
                count = len(groups[material]) - before
                if runs is not None and count:
                    runs.append((len(nodes) - 1, material, before, count))

    info = []
    part = city_nodes(area, info=info)
    add(KIND_CITY, part, info, lambda strip: strip.material)
    if texture_entries is not None:
        if route_data is not None:
            info = []
            part = area_barriers.models(data, route_data, route_index, info=info)

            def barrier_material(strip):
                if (strip.material & 0x0fffffff) >= len(texture_entries):
                    raise ValueError('barrier material outside world table')
                return strip.material
            add(KIND_BARRIER, part, info, barrier_material)
        route_offset, = struct.unpack_from('<I', data, 0x24)
        if route_offset:
            header = 0x24 + route_offset
            tex_offset, _, tex_count = struct.unpack_from('<3I', data, header)
            base_index = len(texture_entries)
            texture_entries.extend(area_textures.entries(data, header + tex_offset, tex_count))
            root = header + 32
            child, = struct.unpack_from('<I', data, root + 4)
            branch = root + child if child else 0
            for _ in range(route_index):
                if not branch:
                    raise ValueError('route branch index exceeds tree')
                sibling, = struct.unpack_from('<i', data, branch)
                branch = branch + sibling if sibling else 0
            if not branch or route_index < 0:
                raise ValueError('invalid selected route branch')
            info = []
            part = city_nodes(data, branch, root_only=True, info=info)

            def route_material(strip):
                local_index = strip.material & 0x0fffffff
                if local_index >= tex_count:
                    raise ValueError('route material outside texture table')
                return (strip.material & 0xf0000000) | (base_index + local_index)
            add(KIND_ROUTE, part, info, route_material)
    return {k: v for k, v in groups.items() if v}


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('area', type=Path)
    ap.add_argument('textures', type=Path)
    ap.add_argument('pack', type=Path)
    ap.add_argument('--radius', type=float, default=2000)
    ap.add_argument('--route-index', type=int, default=0, help='area-local route branch; default first route')
    ap.add_argument('--route-data', type=Path, help='decoded area R file for selected barriers')
    ap.add_argument('--mipmaps', action='store_true', help='export authored city VQ levels through 8x8')
    args = ap.parse_args()
    data = args.textures.read_bytes()
    texture_entries = area_textures.entries(data)
    route_data = args.route_data.read_bytes() if args.route_data else None
    groups = world_groups(args.area.read_bytes(), data, texture_entries, route_data, args.route_index, args.radius)
    cache = None
    if os.environ.get('MSR_TEXTURE_CACHE') and texture_entries is not None:
        cache = texture_cache_dir(os.environ['MSR_TEXTURE_CACHE'], args.area.read_bytes(), data, args.mipmaps)
    args.pack.mkdir(parents=True, exist_ok=True)
    (args.pack / 'textures').mkdir(exist_ok=True)
    (args.pack / 'models').mkdir(exist_ok=True)
    merged, lines, first, converted, formats = [], [], 0, set(), {}
    for material, tris in sorted(groups.items()):
        index = material & 0x0fffffff
        name = 'textures/city_%03d.tex' % index
        if index not in converted:
            cached = cache / ('city_%03d.tex' % index) if cache else None
            if cached is not None and cached.is_file() and cached.with_suffix('.fmt').is_file():
                shutil.copyfile(cached, args.pack / name)
                formats[index] = cached.with_suffix('.fmt').read_text().strip()
                converted.add(index)
            else:
                lower_levels = ()
                entry = texture_entries[index]
                w, h, rgba = area_textures.decode(entry)
                if args.mipmaps:
                    lower_levels = (area_textures.decode(entry, level)
                                    for level in range(1, area_textures.vq_level_count(entry)))
                formats[index] = write_city_texture(args.pack / name, w, h, rgba, lower_levels)
                converted.add(index)
                if cache:                      # tmp + rename: a second circuit never reads half a file
                    cache.mkdir(parents=True, exist_ok=True)
                    tmp = cache / ('.%d.%s' % (os.getpid(), cached.name))
                    shutil.copyfile(args.pack / name, tmp)
                    tmp_fmt = cache / ('.%d.%s' % (os.getpid(), cached.with_suffix('.fmt').name))
                    tmp_fmt.write_text(formats[index] + '\n', encoding='utf-8', newline='\n')
                    publish_cached_file(tmp_fmt, cached.with_suffix('.fmt'))
                    publish_cached_file(tmp, cached)
        count = len(tris) * 3
        # 0 opaque, 1 binary cutout, 2 straight-alpha blend. Keep graded alpha.
        mode = {'rgb565': 0, 'rgba5551': 1, 'rgba4': 2}[formats[index]]
        # Retail 0x8c0d207c / 0x8c0d1e9e sets PVR cull mode 0 (two-sided) when texture flag 0x1000 is set.
        two_sided = 1 if texture_entries is not None and (texture_entries[index][2] & 0x1000) else 0
        lines.append('%d %d %s %d %d\n' % (first, count, name, mode, two_sided))
        first += count
        merged.extend(tris)
    write_msh(args.pack / 'models/stjames_city.msh', merged, diagnostic_lighting=False, unindexed=True)
    (args.pack / 'city_materials.txt').write_text('MSRM3\n' + ''.join(lines), encoding='utf-8', newline='\n')
    print('%d batches, %d textures, %d corners' % (len(lines), len(converted), first))


if __name__ == '__main__':
    main()
