#!/usr/bin/env python3
"""Convert the hard-model body and four wheel parts, with owner textures.

Owner paint plus part ranges/axle pivots for runtime wheel roll and steering.
Glass/reflection passes, damage and auxiliary visibility remain incomplete.
"""
import argparse
import hashlib
import math
import struct
import sys
from collections import defaultdict
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parent))
from car_model import decode, driver_mount_record
from area_to_msh import write_msh
import area_textures
import car_plate
from vehicle_plate import write_plate
from car_paint import remap,read_colours
from carpose_parts import WHEEL_NAMES,rebased_origin,wheel_radius
from prepare_car_params import car_sections,check_async_model
from contact_body_asset import packet as body_packet, race_packet
sys.path.insert(0,str(Path(__file__).resolve().parents[3]/'scripts'))
import pica_tex

ap=argparse.ArgumentParser(description=__doc__)
ap.add_argument('model',type=Path);ap.add_argument('pack',type=Path)
ap.add_argument('--cars-ini',type=Path,required=True,help='decoded owner FRONTEND/CARS.INI')
ap.add_argument('--car-id',default='ASTRA_SPORT')
ap.add_argument('--paint-name',help='owner paint definition name; default first listed colour')
ap.add_argument('--game-cars',type=Path,help='matching GAME/CARS race container for the collision hull (D36)')
ap.add_argument('--check-source-model',action='store_true',
                help='require a retail ASYNC filename matching the selected car model')
ap.add_argument('--plate-part',choices=('NP','NP2'),default='NP',
                help='source plate part: London uses NP; other areas use NP2')
ap.add_argument('--plate-atlas-front',type=Path,required=True,help='decoded owner front registration TGA')
ap.add_argument('--plate-atlas-rear',type=Path,required=True,help='decoded owner rear registration TGA')
ap.add_argument('--registration',help='plate text override (e.g. an OPPONENTS.INI Numberplate, may contain a space); default CARS.INI RegPlate')
args=ap.parse_args()
cars=args.cars_ini.read_bytes()
if args.check_source_model:
    _,car=car_sections(cars,args.car_id)
    check_async_model(car,args.car_id,args.model,
                      ('HRD_CTH','HRD_FEC','SFT_CTH','SFT_FEC','NRM_CTH','NRM_FEC',
                       'HRD_RAC','SFT_RAC','NRM_RAC'))
if args.game_cars and args.game_cars.name!=args.model.name.rsplit('_',1)[0]:
    raise ValueError('race container and visual model name or roof differ')
data=args.model.read_bytes();model=decode(data)
colours=read_colours(cars,args.car_id)
paint=next((c for c in colours if c[0]==args.paint_name),None) if args.paint_name else colours[0]
if paint is None:raise ValueError('selected paint name not found')
wheel_order=WHEEL_NAMES
wheel_names=set(wheel_order)
wheel_parts=[p for p in model['parts'][1:] if p['name'] in wheel_names]
if len(wheel_parts)!=len(wheel_names) or {p['name'] for p in wheel_parts}!=wheel_names:
    raise ValueError('expected one of each named wheel part: WFL, WFR, WBL, WBR')
parts=[model['parts'][0],*wheel_parts]
plates=[p for p in model['parts'] if p['name']==args.plate_part]
# Some cth variants carry no plate part (MGR SFT_CTH, BLACKCAB/YELLOWCAB/USBUS HRD_CTH, LAWNMOWER NRM_CTH): draw none.
if len(plates)>1: raise ValueError('expected at most one selected source plate part')
low=min(v[1]+p['centre'][1] for p in parts for b in p['batches'] for v in b['vertices'])
h=model['header'];texture_offset=h+8+struct.unpack_from('<I',data,h+8)[0]
textures=area_textures.entries(data,texture_offset,model['texture_count'])
plate_images=[]
if plates:
    registration=args.registration if args.registration is not None else car_plate.registration(cars,args.car_id)
    plate_images=[car_plate.rgba(car_plate.compose(car_plate.read_atlas(path.read_bytes()),registration,
                                                 3 if args.plate_part=='NP' else 4))
                  for path in (args.plate_atlas_front,args.plate_atlas_rear)]
race_model=args.model.name.endswith('_RAC')
uv_version=2 if race_model else 1
uv_factor=2048 if uv_version==2 else 4096
uv_min,uv_max=-32768/uv_factor,32767/uv_factor
groups=defaultdict(list)
brake_names=tuple(prefix+wheel[1:] for prefix in ('D','B') for wheel in wheel_order)
brakes=[p for p in model['parts'] if p['name'] in brake_names]
brake_parts={p['name']:p for p in brakes}
if len(brakes)!=len(brake_parts) or any(
    name.startswith('B') and 'D'+name[1:] not in brake_parts for name in brake_parts
):
    raise ValueError('duplicate brake part or caliper without its disc pivot')
parts.extend(brakes)
# Plates share the body transform; their own source centre is still applied.
geometry_parts=list(enumerate(parts))+[(0,p) for p in plates]
if race_model:
    # RSM stays in the retail race body's normal chain and uses paint materials.
    body_trim=[p for p in model['parts'][1:] if p['name']=='RSM' and not p['flags']&0x20]
    if len(body_trim)>1:
        raise ValueError('duplicate source RSM part')
    geometry_parts.extend((0,p) for p in body_trim)
steering_parts=[p for p in model['parts'] if p['name']=='STW']
if len(steering_parts)>1:
    raise ValueError('duplicate source STW part')
steering_index=len(parts)
geometry_parts.extend((steering_index,p) for p in steering_parts)
lamp_names=('HLM','RLM','FFL','BLM','RVL','ILL','ILR','HLC')
if race_model:
    lamp_names=tuple(name for name in lamp_names if name!='HLC')+('PUH','RFL')
lamps=[p for p in model['parts'] if p['name'] in lamp_names]
if len({p['name'] for p in lamps})!=len(lamps):
    raise ValueError('duplicate source lamp part')
lamp_first=steering_index+1
geometry_parts.extend(enumerate(lamps,start=lamp_first))
interior_parts=[p for p in model['parts'] if p['name'] in ('LST','RST')]
if len({p['name'] for p in interior_parts})!=len(interior_parts):
    raise ValueError('duplicate source LST or RST part')
interior_first=lamp_first+len(lamps)
geometry_parts.extend(enumerate(interior_parts,start=interior_first))
for part_index,p in geometry_parts:
    cx,cy,cz=p['centre']
    for batch in p['batches']:
        material=batch['material']
        if material>=len(textures):
            raise ValueError(f"{args.model.name} {p['name'] or 'body'}: material {material} outside texture table")
        if plates and p is plates[0]:
            if material not in (0,1): raise ValueError('unknown source registration surface')
            material+=len(textures)
        for strip in batch['strips']:
            for j in range(2,len(strip)):
                indices=[strip[j-2],strip[j-1],strip[j]]
                if j&1: indices[0],indices[1]=indices[1],indices[0]
                if len(set(indices))<3: continue
                tri=[]
                for i in indices:
                    x,y,z,w,u,v=batch['vertices'][i]
                    # Retail quiet-NaN UVs (22 files): keep U's low byte (lit-palette index) in a denormal, V -> 0.
                    if u!=u:u=struct.unpack('<f',struct.pack('<I',struct.unpack('<I',struct.pack('<f',u))[0]&255))[0]
                    if v!=v:v=0.0
                    # Rest-pose centre plus local vertices, grounded at mesh minimum.
                    # Half-turn aligns source forward -Z with the driving engine +Z.
                    tri.append((-(x+cx),y+cy-low,-(z+cz),(u,v,0xffffffff,i)))
                # Wheel UVs reach V -9..10 (MGF, CELICA, SL320, LAWNMOWER) beyond the runtime's +-8 range. Shift the
                # triangle's V by a whole number (identical sampling under repeat wrap, INFERRED); U keeps its bits.
                tv=[1-c[3][1] for c in tri]
                if not all(math.isfinite(value) for value in tv):
                    raise ValueError(f"{args.model.name} {p['name'] or 'body'}: nonfinite V coordinate")
                if min(tv)<uv_min or max(tv)>uv_max:
                    k=math.floor(min(tv))
                    if max(tv)-k<=uv_max: tri=[(a,b,c,(d[0],d[1]+k)+d[2:]) for a,b,c,d in tri]
                if any(not (uv_min<=d[0]<=uv_max and uv_min<=1-d[1]<=uv_max) for _,_,_,d in tri):
                    raise ValueError(f"{args.model.name} {p['name'] or 'body'}: UV outside high-precision runtime range")
                groups[(part_index,material)].append(tri)
steering_groups={key:groups.pop(key) for key in list(groups) if key[0]==steering_index}
interior_groups={key:groups.pop(key) for key in list(groups) if key[0]>=interior_first}
lamp_groups={key:groups.pop(key) for key in list(groups) if key[0]>=lamp_first}
if len({index for index,_ in interior_groups})!=len(interior_parts):
    raise ValueError('LST or RST part has no drawable geometry')
if steering_parts and not steering_groups:
    raise ValueError('STW part has no drawable geometry')
corner_count=sum(3*len(triangles) for triangles in groups.values())
if len(groups)>128 or corner_count>60000:
    raise ValueError('vehicle exceeds runtime material or lighting corner capacity')
if {index for index,_ in groups}!=set(range(len(parts))):
    raise ValueError('body or wheel part has no drawable corners')
wheel_radii={}
for wheel in wheel_parts:
    cx,cy,cz=wheel['centre']
    left=wheel['name'] in ('WFL','WBL')
    radius=wheel_radius(wheel)
    if not all(map(math.isfinite,(cx,cy,cz))) or cx==0 or (cx<0)!=left or not 0<radius<=10:
        raise ValueError(f"invalid vehicle pivot or radius for {wheel['name']}")
    wheel_radii[wheel['name']]=radius
args.pack.mkdir(parents=True,exist_ok=True)
(args.pack/'models').mkdir(exist_ok=True);(args.pack/'textures').mkdir(exist_ok=True)
material_modes={}
# Retail 0x8c033d38 -> 0x8c08ecca marks every texture state referenced by WFL..WBR two-sided (mode 0), plus any
# texture entry carrying flag 0x1000 (0x8c0d207c / 0x8c0d1e9e); remapped registration plates stay one-sided.
two_sided_materials=({batch['material'] for wheel in wheel_parts for batch in wheel['batches']} |
                     {i for i,entry in enumerate(textures) if entry[2]&0x1000})


def write_surfaces(surface_groups, mesh, lighting, materials):
    merged=[];lines=[];ranges={}
    for (part_index,material),tris in sorted(surface_groups.items()):
        name='textures/car_%03d.tex'%material
        if material not in material_modes:
            if material>=len(textures):w,h,rgba=64,16,plate_images[material-len(textures)]
            else:w,h,rgba=area_textures.decode(remap(textures[material],paint[1]))
            fmt=area_textures.pica_format(rgba)
            out_fmt=fmt
            if out_fmt==fmt:
                _,_,payload=pica_tex.encode(fmt,w,h,rgba,premul=False)
            pica_tex.write_tex(args.pack/name,out_fmt,w,h,payload)
            material_modes[material]={'rgb565':0,'rgba5551':1,'rgba4':2}[fmt]
        if part_index not in ranges:ranges[part_index]=[len(merged)*3,0]
        ranges[part_index][1]+=len(tris)*3
        two_sided=1 if material in two_sided_materials else 0
        lines.append('%d %d %s %d %d\n'%(len(merged)*3,len(tris)*3,name,material_modes[material],two_sided))
        merged.extend(tris)
    write_msh(args.pack/mesh,merged,diagnostic_lighting=False,unindexed=True)
    light_corners=[]
    for tri in merged:
        for _,_,_,(u,v,_,_) in tri:
            # The source lit projector indexes its palette from U's low byte.
            normal_id=struct.unpack('<I',struct.pack('<f',u))[0]&255
            light_corners.append(struct.pack('<I2f',normal_id,u,v))
    (args.pack/lighting).write_bytes(
        struct.pack('<4sHHII',b'MSVL',uv_version,12,len(light_corners),0)+b''.join(light_corners))
    (args.pack/materials).write_text('MSRM3\n'+''.join(lines), encoding='utf-8', newline='\n')
    return ranges


ranges=write_surfaces(groups,'models/vehicle_source.msh','models/vehicle_lighting.bin','car_materials.txt')
if plates: write_plate(args.pack,len(textures))
if steering_parts:
    write_surfaces(steering_groups,'models/vehicle_steering.msh','models/vehicle_steering_lighting.bin',
                   'models/vehicle_steering_materials.txt')
    cx,cy,cz=steering_parts[0]['centre']
    (args.pack/'models/vehicle_steering_pivot.txt').write_text('%.9g %.9g %.9g\n'%(-cx,cy-low,-cz), encoding='utf-8', newline='\n')
if lamp_groups:
    if len(lamp_groups)>32 or sum(3*len(triangles) for triangles in lamp_groups.values())>60000:
        raise ValueError('vehicle lamps exceed runtime material or lighting corner capacity')
    lamp_ranges=write_surfaces(lamp_groups,'models/vehicle_lamps.msh','models/vehicle_lamps_lighting.bin',
                              'models/vehicle_lamps_materials.txt')
    rows=['MSRVL1\n']
    for index,lamp in enumerate(lamps,start=lamp_first):
        if index in lamp_ranges:
            rows.append('%s %d %d\n'%(lamp['name'],*lamp_ranges[index]))
    (args.pack/'models/vehicle_lamps_parts.txt').write_text(''.join(rows),encoding='ascii',newline='\n')
if interior_groups:
    if len(interior_groups)>128 or sum(3*len(triangles) for triangles in interior_groups.values())>60000:
        raise ValueError('vehicle interior exceeds runtime material or lighting corner capacity')
    interior_ranges=write_surfaces(interior_groups,'models/vehicle_interior.msh',
                                   'models/vehicle_interior_lighting.bin','models/vehicle_interior_materials.txt')
    rows=['MSRVI1\n']
    for index,part in enumerate(interior_parts,start=interior_first):
        cx,cy,cz=part['centre']
        rows.append('%s %d %d %.9g %.9g %.9g\n'%(part['name'],*interior_ranges[index],-cx,cy-low,-cz))
    (args.pack/'models/vehicle_interior_parts.txt').write_text(''.join(rows),encoding='ascii',newline='\n')
part_lines=[]
for index,p in enumerate(parts):
    cx,cy,cz=p['centre'];first,count=ranges[index]
    origin=(-cx,cy-low,-cz)
    slot=0;radius=0.0;front=False
    if index:
        name=p['name']
        wheel='W'+name[1:]
        front=wheel in ('WFL','WFR')
        if name in wheel_names:
            slot=1+wheel_order.index(name)
            radius=wheel_radii[name]
        else:
            slot=5+brake_names.index(name)
            origin=rebased_origin(brake_parts['D'+name[1:]],low)
            if name.startswith('D'):
                radius=wheel_radii[wheel]
    part_lines.append('%d %d %.9g %.9g %.9g %.9g %d %d\n'%
        (first,count,*origin,radius,front,slot))
(args.pack/'car_parts.txt').write_text('MSRP2\n'+''.join(part_lines), encoding='utf-8', newline='\n')
mesh=(args.pack/'models/vehicle_source.msh').read_bytes()
body=race_packet(args.game_cars.read_bytes(),mesh) if args.game_cars else body_packet(data,mesh)
(args.pack/'selected_body.bin').write_bytes(body)
(args.pack/'vehicle_paint_slot.txt').write_text(f'{colours.index(paint)}\n',encoding='ascii',newline='\n')
(args.pack/'vehicle_paint_name.txt').write_text(paint[0]+'\n',encoding='utf-8',newline='\n')
plate_used=args.plate_part if plates else 'none'
(args.pack/'vehicle_source.txt').write_text(
    f'{hashlib.sha256(data).hexdigest()} {plate_used}\n{driver_mount_record(data)}\n',encoding='ascii',newline='\n')
print('%d selected parts, %d material batches, %d source triangles'%(len(parts),len(groups),corner_count//3))
print('owner paint definition: '+paint[0])
print('body attachment: '+(args.plate_part if plates else 'none in source model'))
