"""Export the horizon and the two start gate posts for each area and lighting phase."""
from collections import defaultdict
import struct

import area_textures
from area_sky import named
from area_to_msh import city_nodes, triangles, write_msh
from scenery_paths import load
from world_materials import write_city_texture


DAY, NIGHT = 0x80808080, 0x80303030     # 0x8c0441d4 argument, day / night (0x8c042da8)


def model_textures(t, name):
    """The model's own texture list from its chunk in the .xxT file: (entries, names)."""
    off, end = named(t, 0x1f, name)
    blob = bytes(t[off:end])
    if len(blob) < 0x34:
        raise ValueError('truncated %s texture chunk' % name)
    start = 0x28 + struct.unpack_from('<I', blob, 0x28)[0]   # list = (chunk+0x28) + word there; 72 in the files
    count = struct.unpack_from('<I', blob, 0x30)[0]
    entries = area_textures.entries(blob, start, count)
    names, pos = [], start
    for _ in range(count):
        size = struct.unpack_from('<I', blob, pos)[0]
        names.append(blob[pos + 4:pos + 36].split(b'\0')[0].decode('latin1'))
        pos += size
    return entries, names


def startline_groups(p, t, night):
    """({material index: [triangle]}, local entries, local names): triangles with the original's colour override."""
    entries, names = model_textures(t, 'StartLine')
    off, end = named(p, 0x1f, 'StartLine')
    if off + 72 > end:
        raise ValueError('truncated StartLine model')
    colour = NIGHT if night else DAY
    groups = {}
    for centre, half, verts, strips in city_nodes(p[:end], off + 72):
        for strip in strips:
            index = strip.material & 0x0fffffff
            if index >= len(entries):
                raise ValueError('StartLine material outside its texture list')
            # 0x8c0441d4 rewrites the colour word of every strip entry; keep alpha opaque
            for i, e in enumerate(strip):
                strip[i] = (e[0], e[1], (colour & 0x00ffffff) | 0xff000000, e[3])
            groups.setdefault(strip.material, []).extend(triangles([(centre, half, verts, [strip])], 1e9))
    groups = {k: v for k, v in groups.items() if v}
    if not groups:
        raise ValueError('StartLine has no triangles')
    return groups, entries, names


def horizon_groups(area, entries):
    """{material word: [triangle]} of the Horizon model."""
    off, end = named(area, 0x1f, 'Horizon')
    if off + 72 > end:
        raise ValueError('truncated Horizon model')
    groups = defaultdict(list)
    for centre, half, verts, strips in city_nodes(area[:end], off + 72):
        for strip in strips:
            if (strip.material & 0x0fffffff) >= len(entries):
                raise ValueError('Horizon material outside the texture table')
            groups[strip.material].extend(triangles([(centre, half, verts, [strip])], 1e9))
    return {k: v for k, v in groups.items() if v}


def export(groups, entries, pack, prefix):
    merged, lines, first, formats = [], [], 0, {}
    for material, tris in sorted(groups.items()):
        index = material & 0x0fffffff
        name = f"textures/{prefix}_{index:03}.tex"
        if index not in formats:
            w, h, rgba = area_textures.decode(entries[index])
            formats[index] = write_city_texture(pack / name, w, h, rgba)
        mode = {"rgb565": 0, "rgba5551": 1, "rgba4": 2}[formats[index]]
        lines.append(f"{first} {len(tris) * 3} {name} {mode}\n")
        first += len(tris) * 3
        merged.extend(tris)
    write_msh(pack / f"models/{prefix}.msh", merged, diagnostic_lighting=False, unindexed=True)
    (pack / f"{prefix}_materials.txt").write_text("MSRM2\n" + "".join(lines), encoding="ascii", newline="\n")


def build(folders, areas):
    import shutil

    prepared = {}
    for folder, circuit, phase in folders:
        sequence = circuit.split()[0] + (".NT" if phase == "night" else ".DY")
        if sequence in prepared:
            source = prepared[sequence]
            for prefix in ("startline", "horizon"):
                for rel in (f"models/{prefix}.msh", f"{prefix}_materials.txt"):
                    shutil.copyfile(source / rel, folder / rel)
                for file in (source / "textures").glob(f"{prefix}_*.tex"):
                    shutil.copyfile(file, folder / "textures" / file.name)
            continue
        geometry = load(areas / (sequence + "P"))
        textures = load(areas / (sequence + "T"))
        groups, entries, _ = startline_groups(geometry, textures, phase == "night")
        export(groups, entries, folder, "startline")
        entries, _ = model_textures(textures, "Horizon")
        groups = horizon_groups(geometry, entries)
        if not groups:
            raise ValueError(f"Missing horizon geometry for {sequence}")
        export(groups, entries, folder, "horizon")
        prepared[sequence] = folder
