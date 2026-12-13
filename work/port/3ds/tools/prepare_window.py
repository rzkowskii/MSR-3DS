#!/usr/bin/env python3
"""Export source window geometry and normal streams for renderer integration."""
import argparse
import math
import struct
import sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parent))
from car_model import decode
from car_normals import prepare
from area_to_msh import write_msh
from area_sky import texture_packet
import area_textures
sys.path.insert(0,str(Path(__file__).resolve().parents[3]/'scripts'))
import pica_tex

def geometry(window,low,*,reflected,colour):
    """The ordinary copy keeps its strips; only the reflected mesh is welded."""
    cx,cy,cz=window['centre'];triangles=[];normals=[]
    for batch in window['batches']:
        if reflected:
            vertices,strips=prepare(batch['vertices'],batch['strips'],window['centre'],(0,1,.5))
        else:vertices,strips=batch['vertices'],batch['strips']
        for strip in strips:
            for j in range(2,len(strip)):
                indices=[strip[j-2],strip[j-1],strip[j]]
                if j&1:indices[0],indices[1]=indices[1],indices[0]
                if len(set(indices))<3:continue
                tri=[]
                for i in indices:
                    x,y,z,a,b,c=vertices[i]
                    if not all(math.isfinite(n) for n in (x,y,z,a,b,c)):
                        raise ValueError('nonfinite source window vertex')
                    tri.append((-(x+cx),y+cy-low,-(z+cz),(0 if reflected else b,0 if reflected else c,colour,i)))
                    if reflected:normals.extend((-a,b,-c))
                triangles.append(tri)
    return triangles,normals

def write_normals(path,normals):
    path.write_bytes(struct.pack('<4sHHII',b'MSRN',1,12,len(normals)//3,0)+struct.pack('<%df'%len(normals),*normals))

def export(model,common,pack,*,race_model=False):
    parts=[model['parts'][0]]+[p for p in model['parts'][1:] if p['name'] in ('WFL','WFR','WBL','WBR')]
    if len(parts)!=5:raise ValueError('body and four wheel parts required')
    low=min(v[1]+p['centre'][1] for p in parts for b in p['batches'] for v in b['vertices'])
    secondary=[p for p in model['parts'] if p['name']=='WS2']
    reflection_part='HLC' if race_model else 'WS2'
    windows=[p for p in model['parts'] if p['name']==reflection_part]
    player=[p for p in model['parts'] if p['name']=='WSM']
    if len(windows)>1 or len(player)>1 or len(secondary)>1:
        raise ValueError('duplicate source window part')
    if not windows and not player and not (race_model and secondary):
        return
    (pack/'models').mkdir(parents=True,exist_ok=True);(pack/'textures').mkdir(exist_ok=True)
    if windows:
        triangles,normals=geometry(windows[0],low,reflected=True,colour=0x20202020)
        write_msh(pack/'models/vehicle_window.msh',triangles,diagnostic_lighting=False,unindexed=True)
        write_normals(pack/'models/vehicle_window.nrm',normals)
        print('source %s: %d reflected triangles, %d normal corners'%(reflection_part,len(triangles),len(normals)//3))
    if race_model and secondary:
        ordinary,_=geometry(secondary[0],low,reflected=False,colour=0xffffffff)
        write_msh(pack/'models/vehicle_secondary_window.msh',ordinary,diagnostic_lighting=False,unindexed=True)
    if player:
        reflected,player_normals=geometry(player[0],low,reflected=True,colour=0xffffffff)
        ordinary,_=geometry(player[0],low,reflected=False,colour=0xffffffff)
        write_msh(pack/'models/vehicle_player_window.msh',reflected,diagnostic_lighting=False,unindexed=True)
        write_normals(pack/'models/vehicle_player_window.nrm',player_normals)
        write_msh(pack/'models/vehicle_window_shade.msh',ordinary,diagnostic_lighting=False,unindexed=True)
        print('source WSM: %d reflected triangles, %d ordinary-copy triangles'%(len(reflected),len(ordinary)))
    if not windows and not player:
        return
    packet=texture_packet(common,'EnvMap')
    if len(packet)<20:raise ValueError('truncated environment texture')
    flags,x,y,w,h=struct.unpack_from('<5I',packet)
    if (flags,x,y,w,h)!=(0xa0000001,0,0,64,64) or len(packet)!=20+w*h*2:
        raise ValueError('unsupported source EnvMap packet')
    w,h,rgba=area_textures.decode((w,h,3,0,packet[20:]))
    _,_,payload=pica_tex.encode('rgb565',w,h,rgba,premul=False)
    pica_tex.write_tex(pack/'textures/vehicle_env.tex','rgb565',w,h,payload)

if __name__=='__main__':
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('model',type=Path);ap.add_argument('common',type=Path);ap.add_argument('pack',type=Path)
    args=ap.parse_args();export(decode(args.model.read_bytes()),args.common.read_bytes(),args.pack,
                               race_model=args.model.name.endswith('_RAC'))
