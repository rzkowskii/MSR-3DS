#!/usr/bin/env python3
"""Recover owner-local race markers and verify R-slot/route-list association.

Marker endpoint offsets follow the original StartPos/RaceStartPos consumer.
This does not assign lap-validity order, countdown timing or scoring rules.
Output contains owner course data and belongs in the local research/asset pack.
"""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import struct
import sys
sys.path.insert(0,str(Path(__file__).resolve().parent))
from area_routes import load_routes
from area_sky import chunks

MARKERS=('StartPos','SplitPos1','SplitPos2','SplitPos3','RaceStartPos')

def slots(data):
    if len(data)<4:raise ValueError('truncated area route table')
    first=struct.unpack_from('<I',data)[0]
    if first<4 or first%4 or first>len(data) or first//4>4096:
        raise ValueError('invalid area route table size')
    offsets=struct.unpack_from('<%dI'%(first//4),data)
    if offsets[0]!=first or any(a>=b for a,b in zip(offsets,offsets[1:])):
        raise ValueError('invalid area route offsets')
    result=[]
    for i,offset in enumerate(offsets):
        limit=offsets[i+1] if i+1<len(offsets) else len(data)
        if offset+16>limit:raise ValueError('truncated route container')
        size,flags=struct.unpack_from('<II',data,offset)
        if size<12 or offset+4+size>limit or (flags>>8)&65535!=0x22:
            raise ValueError('invalid route container extent or kind')
        # Adapt one route container to the existing bounded chunk-tree walker.
        # Its outer sibling link reaches the record terminator; do not cross
        # into a different route. Child offsets retain their original relation.
        wrapped=bytearray(struct.pack('<5I',0x10001,0,0,0,0)+data[offset+4:offset+size])
        struct.pack_into('<I',wrapped,24,0)
        markers={};records=list(chunks(wrapped))
        # Registration 0x8c0746e0 searches the first type-0x23 section.
        # Other sections can contain identically named replay/camera nodes.
        sections=[(at,end) for at,kind,end in records if kind==0x23]
        if not sections:raise ValueError('missing route marker section')
        section_start,section_end=sections[0]
        for at,kind,end in records:
            if not section_start<at<section_end:continue
            if kind!=0x26:continue
            if at+40>end:raise ValueError('truncated named route marker')
            name=bytes(wrapped[at+8:at+40]).split(b'\0')[0].decode('ascii')
            if name not in MARKERS:continue
            payload=at+8
            if name in markers or payload+0x84>end:
                raise ValueError('duplicate or truncated race marker %s in slot %d (%d bytes)'%(name,i,end-payload))
            a=struct.unpack_from('<3f',wrapped,payload+0x50)
            b=struct.unpack_from('<3f',wrapped,payload+0x78)
            if not all(math.isfinite(v) and abs(v)<8192 for v in (*a,*b)):
                raise ValueError('invalid marker endpoints')
            markers[name]={'a':a,'b':b}
        result.append(markers)
    return result

def associate(routes,data,area):
    entries=[(i,r) for i,r in enumerate(routes) if r['Area']==area]
    markers=slots(data)
    if len(entries)!=len(markers):raise ValueError('route-list and area-slot counts differ')
    matched=[]
    for local,((global_index,route),group) in enumerate(zip(entries,markers)):
        if not route['points']:
            # The original availability reader rejects zero-point routes.
            # Unused/editor records can retain auxiliary data without splits.
            matched.append({'global_index':global_index,'area_slot':local,'route':route,'markers':group,'empty':True})
            continue
        for name in MARKERS:
            if name not in group:raise ValueError('missing '+name+' in '+route['Ident'])
        # PTS stores the first four named endpoint pairs at half-unit precision.
        # All records must establish the association; no suffix-number guess.
        packed=[]
        for name in MARKERS[:4]:
            for endpoint in ('a','b'):
                point=group[name][endpoint];packed.append((math.trunc(point[0]*2),math.trunc(point[2]*2)))
        if packed!=route['auxiliary_pairs']:
            raise ValueError('marker/auxiliary mismatch for '+route['Ident'])
        matched.append({'global_index':global_index,'area_slot':local,'route':route,'markers':group})
    return matched

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('definitions',type=Path);ap.add_argument('points',type=Path);ap.add_argument('area_routes',type=Path)
    ap.add_argument('output',type=Path);ap.add_argument('--area',default='STJAMES');ap.add_argument('--circuit',default='STJAMES 27')
    args=ap.parse_args()
    routes=load_routes(args.definitions.read_bytes(),args.points.read_bytes())
    matches=associate(routes,args.area_routes.read_bytes(),args.area)
    selected=[r for r in matches if r['route']['Ident']==args.circuit]
    if len(selected)!=1:raise ValueError('selected circuit not uniquely associated')
    if selected[0].get('empty'):raise ValueError('selected circuit has no available point route')
    # The owner pack retains this report, so omit its temporary directory from source labels.
    owner_pack = os.environ.get('MSR_RUNTIME_PACK_ONLY') == '1'
    source_files = {
        (path.name if owner_pack else str(path)): hashlib.sha256(path.read_bytes()).hexdigest()
        for path in (args.definitions, args.points, args.area_routes)
    }
    result={'schema':'msr3ds.race-course-research/1','selected':selected[0],
            'route_records':len(matches),'marker_associations_checked':sum(not r.get('empty',False) for r in matches),
            'empty_routes':[r['route']['Ident'] for r in matches if r.get('empty')],
            'marker_coordinate_scope':'Source float endpoints; no additional 0.5 scale',
            'source_files':source_files,
            'limits':'Association and marker extraction only; does not verify lap order/validity, spawn heading/offsets, countdown or Kudos'}
    args.output.parent.mkdir(parents=True,exist_ok=True);args.output.write_text(json.dumps(result,indent=2)+'\n')
    print('%s -> area slot %d; %d marker associations checked; %d empty records excluded'%(
        args.circuit,selected[0]['area_slot'],result['marker_associations_checked'],len(result['empty_routes'])))

if __name__=='__main__':main()
