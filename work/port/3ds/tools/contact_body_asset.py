"""Owner-model collision dimensions from reviewed refreshed part-bound rules."""
import math
import struct
from car_model import decode


def f32(value):return struct.unpack('<f',struct.pack('<f',value))[0]


def fnv(data):
    value=2166136261
    for byte in data:value=((value^byte)*16777619)&0xffffffff
    return value


def dimensions(data):
    model=decode(data);bounds=[]
    for part in model['parts']:
        if part['flags']&0x40:continue
        centre=part['centre']
        if not all(math.isfinite(v) for v in centre):raise ValueError('nonfinite body part centre')
        vertices=[tuple(f32(v[i]+centre[i]) for i in range(3)) for batch in part['batches'] for v in batch['vertices']]
        if vertices:
            low=[min(v[i] for v in vertices) for i in range(3)]
            high=[max(v[i] for v in vertices) for i in range(3)]
            midpoint=[f32(f32(a+b)*.5) for a,b in zip(low,high)]
            extent=[f32(a-b) for a,b in zip(high,midpoint)]
        else:extent=[0.,0.,0.]
        bounds.append(([f32(c-e) for c,e in zip(centre,extent)],
                       [f32(c+e) for c,e in zip(centre,extent)]))
    if not bounds:raise ValueError('model has no eligible collision bounds')
    low=[min(b[0][i] for b in bounds) for i in range(3)]
    high=[max(b[1][i] for b in bounds) for i in range(3)]
    centre=[f32(f32(a+b)*.5) for a,b in zip(low,high)]
    extent=[f32(a-b) for a,b in zip(high,centre)]
    if not all(math.isfinite(v) for v in centre+extent) or not .5<extent[0]<16 or not .5<extent[2]<32:
        raise ValueError('body dimensions outside supported range')
    return low,high,centre,extent


def race_packet(game_cars,mesh):
    """D36. Use the same detached race hull as the physics packet, even for showroom graphics."""
    from prepare_car_params import chain_bounds32, game_cars_level, hull_chain
    _,level=game_cars_level(game_cars)
    _,_,centre,extent=chain_bounds32(hull_chain(decode(level)['parts']))
    if not all(math.isfinite(v) for v in centre+extent) or not .5<extent[0]<16 or not .5<extent[2]<32:
        raise ValueError('race hull dimensions outside supported range')
    return struct.pack('<4sIII6f',b'MSCB',1,fnv(mesh),0,*centre,*extent)


def packet(model,mesh):
    _,_,centre,extent=dimensions(model)
    return struct.pack('<4sIII6f',b'MSCB',1,fnv(mesh),0,*centre,*extent)
