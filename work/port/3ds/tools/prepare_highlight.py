#!/usr/bin/env python3
"""Export owner ENV/HighMap data, preserving stored normals and source strips."""
import argparse
import math
from pathlib import Path
import struct
import sys
sys.path.insert(0,str(Path(__file__).resolve().parent))
from car_model import decode
from area_to_msh import write_msh
from area_sky import texture_packet
import area_textures
sys.path.insert(0,str(Path(__file__).resolve().parents[3]/'scripts'))
import pica_tex

def export(model,common,pack):
    parts=[model['parts'][0]]+[p for p in model['parts'][1:] if p['name'] in ('WFL','WFR','WBL','WBR')]
    if len(parts)!=5:raise ValueError('body and four wheel parts required')
    low=min(v[1]+p['centre'][1] for p in parts for b in p['batches'] for v in b['vertices'])
    env=[p for p in model['parts'] if p['name']=='ENV']
    if len(env)>1:raise ValueError('duplicate source ENV part')
    if not env:return
    cx,cy,cz=env[0]['centre'];triangles=[];corners=[];selection=[];groups=[]
    for batch in env[0]['batches']:
        vertices=batch['vertices']
        for strip in batch['strips']:
            first=len(triangles)*3;normal_first=len(selection)//3
            # Original rejection examines every strip entry, including repeated
            # entries that may disappear when degenerate triangles are removed.
            for i in strip:
                nx,ny,nz=vertices[i][3:];selection.extend((-nx,ny,-nz))
            for j in range(2,len(strip)):
                indices=[strip[j-2],strip[j-1],strip[j]]
                if j&1:indices[0],indices[1]=indices[1],indices[0]
                if len(set(indices))<3:continue
                tri=[]
                for i in indices:
                    x,y,z,nx,ny,nz=vertices[i]
                    length=nx*nx+ny*ny+nz*nz
                    if not math.isfinite(length) or not .98<=length<=1.01:
                        raise ValueError('invalid stored ENV normal')
                    tri.append((-(x+cx),y+cy-low,-(z+cz),(0,0,0xffffffff,i)))
                    corners.extend((-nx,ny,-nz))
                triangles.append(tri)
            groups.append((first,len(triangles)*3-first,normal_first,len(strip)))
    if len(corners)//3>60000 or len(selection)//3>60000:raise ValueError('highlight budget exceeded')
    (pack/'models').mkdir(parents=True,exist_ok=True);(pack/'textures').mkdir(exist_ok=True)
    write_msh(pack/'models/vehicle_highlight.msh',triangles,diagnostic_lighting=False,unindexed=True)
    (pack/'models/vehicle_highlight.nrm').write_bytes(struct.pack('<4sHHII',b'MSRN',1,12,len(corners)//3,0)+
        struct.pack('<%df'%len(corners),*corners))
    # MSHG: bounded group records followed by source-order float3 normals.
    data=struct.pack('<4sHHII',b'MSHG',1,16,len(groups),len(selection)//3)
    data+=b''.join(struct.pack('<4I',*g) for g in groups)
    data+=struct.pack('<%df'%len(selection),*selection)
    (pack/'models/vehicle_highlight.grp').write_bytes(data)
    packet=texture_packet(common,'HighMap')
    if len(packet)!=8212 or struct.unpack_from('<5I',packet)!=(0xa0000001,0,0,64,64):
        raise ValueError('unsupported source HighMap packet')
    w,h,rgba=area_textures.decode((64,64,3,0,packet[20:]))
    _,_,payload=pica_tex.encode('rgb565',w,h,rgba,premul=False)
    pica_tex.write_tex(pack/'textures/vehicle_highlight.tex','rgb565',w,h,payload)
    print('source ENV: %d triangles, %d strips, %d selection normals'%(len(triangles),len(groups),len(selection)//3))

if __name__=='__main__':
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('model',type=Path);ap.add_argument('common',type=Path);ap.add_argument('pack',type=Path)
    args=ap.parse_args();export(decode(args.model.read_bytes()),args.common.read_bytes(),args.pack)
