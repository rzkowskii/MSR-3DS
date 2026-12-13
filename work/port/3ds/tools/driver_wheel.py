#!/usr/bin/env python3
"""Read the steering-wheel geometry and material in an owner DRV archive."""

from bisect import bisect_right
from itertools import accumulate
import math
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "scripts"))
from area_textures import decode, entries, pica_format
from area_to_msh import write_msh
from pak_unpack import unpak


def pose_basis(data, slot):
    """Recover the orthonormal basis constructed by retail 0x8c0a7584."""
    return basis_from_record(struct.unpack_from("<12f", data, 12 + 64 * slot))


def basis_from_record(pose):
    def unit(vector):
        length = math.hypot(*vector)
        if not 0 < length < math.inf:
            raise ValueError("degenerate driver pose")
        return tuple(value / length for value in vector)

    origin = pose[:3]
    forward = unit(tuple(end - start for start, end in zip(origin, pose[4:7])))
    reference = pose[8:11]
    projection = sum(a * b for a, b in zip(reference, forward))
    up = unit(tuple(a - projection * b for a, b in zip(reference, forward)))
    right = unit((up[1] * forward[2] - up[2] * forward[1],
                  up[2] * forward[0] - up[0] * forward[2],
                  up[0] * forward[1] - up[1] * forward[0]))
    return origin, (right, up, forward)


def pose_local(xyz, pose):
    origin, basis = pose
    relative = tuple(value - base for value, base in zip(xyz, origin))
    return tuple(sum(a * b for a, b in zip(relative, axis)) for axis in basis)


def read_wheel(data, body_group=None):
    """Return the texture, wheel rest pose and ordered strip corners."""
    def word(offset):
        return struct.unpack_from("<I", data, offset)[0]

    version, length, pose_count = struct.unpack_from("<3I", data)
    if version != 1 or length != len(data) - 8 or pose_count != 8:
        raise ValueError("unsupported driver header")
    extra_poses = word(12 + 64 * pose_count)
    offset = 16 + 64 * pose_count * (1 + extra_poses) + 28
    group_count = word(offset)
    if group_count not in (5, 6):
        raise ValueError("unexpected driver mesh group count")
    offset += 4
    groups = []
    for _ in range(group_count):
        vertex_count = word(offset + 4)
        vertex_offset = offset + 8
        offset = vertex_offset + 32 * vertex_count
        *counts, strip_bytes = struct.unpack_from("<5I", data, offset)
        offset += 20
        end = offset + strip_bytes
        strips = []
        for _ in range(sum(counts)):
            corners, material = struct.unpack_from("<2I", data, offset)
            offset += 8
            if offset + 16 * corners > end:
                raise ValueError("driver strip exceeds its mesh group")
            strips.append((material, offset, corners))
            offset += 16 * corners
        if offset != end:
            raise ValueError("driver strip sizes disagree with mesh group")
        vertices_per_pose = struct.unpack_from("<8I", data, offset)
        if sum(vertices_per_pose) != vertex_count:
            raise ValueError("driver pose counts disagree with mesh vertex count")
        wheel_start = sum(vertices_per_pose[:6])
        wheel_end = wheel_start + vertices_per_pose[6]
        groups.append((vertex_offset, tuple(accumulate(vertices_per_pose)), wheel_start, wheel_end, strips))
        offset += 4 * pose_count

    texture_count = word(offset)
    offset += 4
    textures = entries(data, offset, texture_count)
    wheel_materials = []
    for index in range(texture_count):
        if data[offset + 4:offset + 36].split(b"\0", 1)[0] == b"LEE_STEERINGWHEEL":
            wheel_materials.append(index)
        offset += word(offset)
    if data[offset:] != bytes(4) or len(wheel_materials) != 1:
        raise ValueError("expected one driver wheel texture and a zero terminator")
    material, = wheel_materials

    wheel_groups = []
    wheel_pose = pose_basis(data, 6)
    for vertex_offset, _, wheel_start, wheel_end, strips in groups:
        matches = [(start, count) for index, start, count in strips if index == material]
        if len(matches) != 1 or matches[0][1] != 6:
            raise ValueError("expected one six-corner steering-wheel strip per group")
        start, count = matches[0]
        corners = []
        for offset in range(start, start + 16 * count, 16):
            u, v, colour, index = struct.unpack_from("<2f2I", data, offset)
            if not wheel_start <= index < wheel_end:
                raise ValueError("steering-wheel vertex is outside its pose range")
            vertex = struct.unpack_from("<8f", data, vertex_offset + 32 * index)
            if not all(math.isfinite(value) for value in (*vertex, u, v)):
                raise ValueError("nonfinite steering-wheel vertex")
            local = pose_local(vertex[:3], wheel_pose)
            corners.append((index, vertex, (u, v), colour, local))
        if len({corner[0] for corner in corners}) != 4:
            raise ValueError("expected four steering-wheel vertices per group")
        wheel_groups.append(tuple(corners))
    body = None
    if body_group is not None:
        if not 0 <= body_group < len(groups):
            raise ValueError("driver mesh group out of range")
        vertex_offset, pose_limits, _, _, strips = groups[body_group]
        poses = [pose_basis(data, slot) for slot in range(pose_count)]
        body = {}
        for index, start, count in strips:
            if index == material:
                continue
            if index >= len(textures):
                raise ValueError("driver material index exceeds its texture table")
            corners = []
            for offset in range(start, start + 16 * count, 16):
                u, v, colour, vertex = struct.unpack_from("<2f2I", data, offset)
                if vertex >= pose_limits[-1]:
                    raise ValueError("driver strip index exceeds its mesh group")
                xyz = struct.unpack_from("<3f", data, vertex_offset + 32 * vertex)
                if not all(math.isfinite(value) for value in (*xyz, u, v)):
                    raise ValueError("nonfinite driver vertex")
                slot = bisect_right(pose_limits, vertex)
                corners.append((*xyz, (u, v, colour, vertex), slot, pose_local(xyz, poses[slot])))
            body.setdefault(index, []).extend(strip_triangles(corners))
        body = [(index, textures[index], triangles) for index, triangles in body.items() if triangles]
    return textures[material], wheel_pose, wheel_groups, body


def strip_triangles(vertices):
    for end in range(2, len(vertices)):
        first, second, third = vertices[end - 2:end + 1]
        if len({first[3][3], second[3][3], third[3][3]}) == 3:
            yield (second, first, third) if end & 1 else (first, second, third)
