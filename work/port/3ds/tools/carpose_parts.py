#!/usr/bin/env python3
"""Write carpose_parts.txt for proto/source/car_pose.c from an owner hard model (same part selection as prepare_car.py).

  low            minimum source y over the body part and WFL/WFR/WBL/WBR, exactly as prepare_car.py grounds the mesh
  wheel origins  the original re-bases every wheel part at load time (0x8c08f3b4, called from the car model setup 0x8c033d38
                 for the W parts with no output): it takes the bounding box of (vertex + part centre) over the part, moves the
                 vertices by (centre - box centre) and zeroes the centre. The draw then places the part with the wheel matrix
                 alone. In the 3DS mesh coordinates of prepare_car.py, m = (-(x+cx), y+cy-low, -(z+cz)), that origin is
                 (-bx, by-low, -bz) with b the box centre (float32 arithmetic like the original).
The body is drawn with the car matrix and its centre added (0x8c0dcb90 -> 0x8c097690 / 0x8c093484), so its origin is (0, -low, 0).
Retail data stays local: the output is written into the (local) pack directory only."""
import argparse, math, struct, sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parent))
from car_model import decode

def f32(v):return struct.unpack('<f',struct.pack('<f',v))[0]

def rebased_origin(part,low):
    cx,cy,cz=part['centre'];lo=[3.4028235e38]*3;hi=[-3.4028235e38]*3
    for b in part['batches']:
        for v in b['vertices']:
            p=(f32(v[0]+cx),f32(v[1]+cy),f32(v[2]+cz))
            for i in range(3):lo[i]=min(lo[i],p[i]);hi[i]=max(hi[i],p[i])
    if any(lo[i]>hi[i] for i in range(3)):
        raise ValueError(f"wheel {part['name']} has no geometry")
    m=[f32(f32(lo[i]+hi[i])*0.5) for i in range(3)]
    return (-m[0],m[1]-low,-m[2])

WHEEL_NAMES = ('WFL','WFR','WBL','WBR')


def wheel_radius(part):
    return max(abs(vertex[1]) for batch in part['batches'] for vertex in batch['vertices'])


def wheel_pose_text(model):
    names=WHEEL_NAMES
    wheel_parts=[p for p in model['parts'][1:] if p['name'] in names]
    wheels={p['name']:p for p in wheel_parts}
    if len(wheels)!=4 or len(wheel_parts)!=4:raise ValueError('expected one of each named wheel part')
    parts=[model['parts'][0]]+[wheels[n] for n in names]
    low=min(v[1]+p['centre'][1] for p in parts for b in p['batches'] for v in b['vertices'])
    origins=[rebased_origin(wheels[name],low) for name in names]
    if not math.isfinite(low) or abs(low)>=10 or any(
        not math.isfinite(value) or abs(value)>=10 for origin in origins for value in origin
    ):
        raise ValueError('wheel pose outside runtime bounds')
    # Model conversion places front wheels toward positive Z.
    if min(origin[2] for origin in origins[:2]) <= max(origin[2] for origin in origins[2:]):
        raise ValueError('front wheel pivots must be ahead of both rear wheel pivots')
    lines=['MSRCP1\n','low %.9g\n'%low]
    for name,origin in zip(names,origins):
        lines.append('wheel %s %.9g %.9g %.9g\n'%((name,)+origin))
    return ''.join(lines)


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--model',type=Path,required=True,help='the same owner render model given to prepare_car.py')
    ap.add_argument('--pack',type=Path,required=True,help='pack directory (writes carpose_parts.txt)')
    args=ap.parse_args();model=decode(args.model.read_bytes())
    text=wheel_pose_text(model)
    args.pack.mkdir(parents=True,exist_ok=True)
    (args.pack/'carpose_parts.txt').write_text(text, encoding='utf-8', newline='\n')
    sys.stdout.write(text)

if __name__=='__main__':main()
