#!/usr/bin/env python3
"""Create the owner-local milestone event packet; provisional cadence is explicit."""
import argparse
import json
from pathlib import Path
import struct


def fnv(data):
    value=2166136261
    for byte in data:
        value=((value^byte)*16777619)&0xffffffff
    return value


def packet(course,event,route):
    selected=course['selected']
    event=event['event']
    if selected['route']['Ident']!='STJAMES 27' or event['circuit']!='STJAMES 27' or selected['area_slot']!=18:
        raise ValueError('milestone course/event association mismatch')
    if event['type']!='FASTEST' or event['laps']!=3 or event['target_ms']!=24000:
        raise ValueError('unexpected milestone rules')
    expected='MSRRT1\n%d\n'%len(selected['route']['world_points'])+''.join('%.1f %.1f\n'%(p[0],p[2]) for p in selected['route']['world_points'])
    if route!=expected.encode():
        raise ValueError('runtime route differs from selected owner course')
    markers=selected['markers']
    order=[name for name in markers if name.startswith('Split')]
    if order!=['SplitPos1','SplitPos2','SplitPos3']:
        raise ValueError('unexpected source split registration order')
    points=[markers['StartPos'][key] for key in ('a','b')]
    points.extend(markers[name][key] for name in order for key in ('a','b'))
    # Refresh 30.0 / 1 blank: the race tick 0x8c1bb95c = [0x8c1bb960]/2 while the
    # race task list 0x8c10a910 is installed. The
    # Release delay D+0x2c = 4.0 s (0x8c01b68e players, 0x8c0123fc AI); go flag at now > stamp+4.0 (0x8c074204).
    return struct.pack('<4sIIIIfII24f',b'MSRE',1,event['laps'],event['target_ms'],4000,
                       30.0,1,fnv(route),*(v for point in points for v in point))


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('course',type=Path);ap.add_argument('event',type=Path)
    ap.add_argument('route',type=Path);ap.add_argument('output',type=Path)
    args=ap.parse_args()
    args.output.write_bytes(packet(json.loads(args.course.read_text()),json.loads(args.event.read_text()),args.route.read_bytes()))
    print('milestone event: source splits/start/target; 30 Hz/1-blank race tick; native 4.0 s start')


if __name__=='__main__':main()
