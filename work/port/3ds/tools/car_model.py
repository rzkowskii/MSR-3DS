#!/usr/bin/env python3
"""Read hard-model parts and counted strips from an owner ASYNC HRD file.

Layout follows the retained hard-model loader/name/material walkers. Material
words and part flags are preserved; animation and visibility are separate.
"""
import argparse
import json
import math
import struct
from pathlib import Path


def driver_mount_record(data):
    """Return driver draw bit and both source mount vectors in slot order."""
    if len(data) < 380 or struct.unpack_from("<I", data)[0] != 380:
        raise ValueError("unsupported driver mount parameter prefix")
    mounts = struct.unpack_from("<6f", data, 0xdc)
    if not all(math.isfinite(value) for value in mounts):
        raise ValueError("nonfinite driver mount position")
    draw = bool(struct.unpack_from("<I", data, 0x178)[0] & 0x10)
    return " ".join([str(int(draw)), *(format(value, ".9g") for value in mounts)])


def validate_driver_mount_record(record):
    values = record.split()
    if len(values) != 7 or values[0] not in {"0", "1"}:
        raise ValueError("invalid driver mount record")
    if not all(math.isfinite(float(value)) for value in values[1:]):
        raise ValueError("nonfinite driver mount position")


def physics_only(data):
    return len(data)==388 and data[:4]==struct.pack('<I',380) and data[380:]==b'\0\0\0\0\x04\0\0\0'


def race_model_level(data, level):
    """Return one decoded GAME/CARS level in the single-model ASYNC layout.

    Accept already decompressed Pak data. The game container uses a six-bit
    presence mask and six length-prefixed blocks. Length is counted from
    the block length word itself. Empty slots contain only a length of four.
    Retain the original parameter prefix and set only the single-model bit.
    """
    if not 0 <= level < 6:
        raise ValueError('race model level must be in 0..5')
    if len(data) < 4:
        raise ValueError('truncated race model container')
    header, = struct.unpack_from('<I', data)
    if not 4 <= header <= len(data) - 28:
        raise ValueError('invalid race model header')
    flags, = struct.unpack_from('<I', data, header)
    if flags & ~0x3f:
        raise ValueError('invalid race model presence mask')
    offset = header + 4
    selected = None
    for slot in range(6):
        if offset > len(data) - 4:
            raise ValueError('truncated race model block')
        length, = struct.unpack_from('<I', data, offset)
        present = bool(flags & (1 << slot))
        if length > len(data) - offset or (present and length < 36) or (not present and length != 4):
            raise ValueError(f'invalid race model level {slot} length')
        if slot == level and present:
            selected = data[offset:offset + length]
        offset += length
    if offset != len(data):
        raise ValueError('unexpected data after race model blocks')
    if selected is None:
        raise ValueError(f'race model level {level} has no drawable geometry')
    return data[:header] + struct.pack('<I', 1) + selected


def decode(data):
    if len(data)<4: raise ValueError('truncated hard model')
    if physics_only(data):
        raise ValueError('physics-only ASYNC entry has no render geometry')
    header,=struct.unpack_from('<I',data)
    if header+40>len(data): raise ValueError('invalid hard-model header')
    flags,_,extent,texture_count,part_count=struct.unpack_from('<5I',data,header)
    if not flags&1 or part_count>1024: raise ValueError('unsupported hard-model header')
    offset=header+40
    if extent>len(data)-offset: raise ValueError('hard-model geometry extent outside file')
    end=offset+extent
    parts=[];seen=set()
    while offset:
        if offset in seen or offset+40>end: raise ValueError('invalid hard-model part link')
        seen.add(offset)
        centre=struct.unpack_from('<3f',data,offset)
        nxt,part_flags,unknown=struct.unpack_from('<3I',data,offset+28)
        batch=offset+40; batches=[]
        while True:
            if batch+16>end: raise ValueError('truncated hard-model batch')
            size,material,nv,reserved=struct.unpack_from('<4I',data,batch)
            if nv>65535 or batch+16+24*nv>end: raise ValueError('invalid hard-model vertices')
            vertices=[struct.unpack_from('<6f',data,batch+16+24*i) for i in range(nv)]
            # XYZ/W must be finite. 104 UV words in 22 retail files are quiet NaNs (0xffc000xx; U keeps the
            # lit-palette index in its low byte), so UVs are kept as stored and sanitised by the exporter.
            if not all(math.isfinite(v) for p in vertices for v in p[:4]): raise ValueError('nonfinite hard-model vertex')
            cursor=batch+16+24*nv;strips=[]
            if nv:
                while True:
                    if cursor+2>end: raise ValueError('unterminated hard-model strips')
                    count,=struct.unpack_from('<H',data,cursor);cursor+=2
                    if not count: break
                    if count<3 or cursor+2*count>end: raise ValueError('invalid hard-model strip extent')
                    indices=struct.unpack_from('<%dH'%count,data,cursor);cursor+=2*count
                    if max(indices)>=nv: raise ValueError('hard-model strip index outside batch')
                    strips.append(indices)
            batches.append({'material':material,'vertices':vertices,'strips':strips,'reserved':reserved})
            if not size: break
            if size<16 or cursor>batch+size or batch+size>end: raise ValueError('hard-model batch span mismatch')
            batch+=size
        name_at=(cursor+7-offset)&~7
        name_at+=offset
        label=data[name_at:min(name_at+16,end)].split(b'\0')[0]
        name=label.decode('ascii') if all(32<=b<127 for b in label) else None
        parts.append({'at':offset,'centre':centre,'flags':part_flags,'unknown':unknown,'name':name,'batches':batches})
        offset=offset+nxt if nxt else 0
    if len(parts)!=part_count: raise ValueError('hard-model part count mismatch')
    return {'parts':parts,'texture_count':texture_count,'header':header}


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('model',type=Path)
    ap.add_argument('--race-level',type=int,help='slot in the compressed GAME/CARS container')
    ap.add_argument('--out-model',type=Path,help='write validated single-model data for conversion')
    args=ap.parse_args()
    if args.out_model and args.race_level is None:
        ap.error('--out-model requires --race-level')
    data=args.model.read_bytes()
    if args.race_level is not None:
        import sys
        sys.path.insert(0,str(Path(__file__).resolve().parents[3]/'scripts'))
        from pak_unpack import unpak
        data=race_model_level(unpak(data),args.race_level)
    model=decode(data)
    if args.out_model:
        args.out_model.write_bytes(data)
        return
    print(json.dumps({'texture_count':model['texture_count'],'parts':[
        {'at':hex(p['at']),'name':p['name'],'vertices':sum(len(b['vertices']) for b in p['batches']),
         'triangles':sum(len(s)-2 for b in p['batches'] for s in b['strips'])} for p in model['parts']]},indent=2))

if __name__=='__main__': main()
