#!/usr/bin/env python3
"""Extract the selected owner HOTLAP configuration, without inventing race rules.

Time syntax follows INI type 6 in 0x8c0168cc: %d.%d:%d, converted to
minutes*60000 + seconds*1000 + milliseconds. Unlike a decimal, :5 means 5 ms.
The pack validator intentionally accepts only complete nonnegative fields.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re


def time_ms(value):
    match = re.fullmatch(r'\s*(\d+)\.(\d+)(?::(\d+))?\s*', value)
    if not match:
        raise ValueError('expected minutes.seconds[:milliseconds]')
    minutes, seconds, milliseconds = (int(v or 0) for v in match.groups())
    result = minutes * 60000 + seconds * 1000 + milliseconds
    if result > 0x7fffffff:
        raise ValueError('event time exceeds signed runtime range')
    return result


def time_ms_scan(value):
    """INI type 6 exactly as the original reads it (0x8c0168cc case 6 at 0x8c016a62): the text is scanned
    with "%d.%d:%d" into three ints that start at 0 and scanning stops at the first mismatch, so
    "4:00" is 4 minutes, "5:00" is 5 and the retail typo "1.OO" is 1 minute. Ints past 32 bits
    saturate."""
    text = value
    if not text:
        return 0
    pos, fields = 0, [0, 0, 0]
    seps = ('.', ':', None)
    for i in range(3):
        while pos < len(text) and text[pos] in ' \t\n\v\f\r':
            pos += 1
        start = pos
        if pos < len(text) and text[pos] in '+-':
            pos += 1
        digits = pos
        while pos < len(text) and text[pos] in '0123456789':
            pos += 1
        if pos == digits:
            break
        magnitude = int(text[digits:pos])
        if magnitude > 0xffffffff:                     # the digits overflowed 32 bits: saturate
            fields[i] = -0x80000000 if text[start] == '-' else 0x7fffffff
        else:                                          # otherwise the 32-bit value, negated by the sign
            value = -magnitude if text[start] == '-' else magnitude
            value &= 0xffffffff
            fields[i] = value - (1 << 32) if value >= 1 << 31 else value
        if seps[i] is None or pos >= len(text) or text[pos] != seps[i]:
            break
        pos += 1
    result = (fields[0] * 60000 + fields[1] * 1000 + fields[2]) & 0xffffffff
    return result - (1 << 32) if result >= 1 << 31 else result


def sections(data):
    # Retail text uses actual CR/LF. Repeated section and chapter Kudos keys
    # are meaningful; do not merge these with a generic INI dictionary.
    result = []
    for line in data.decode('latin1').splitlines():
        line = line.split(';', 1)[0].strip()
        if not line:
            continue
        if line.startswith('[') and line.endswith(']'):
            result.append((line[1:-1], []))
        elif '=' in line and result:
            key, value = (v.strip() for v in line.split('=', 1))
            result[-1][1].append((key, value))
        else:
            raise ValueError('invalid chapter syntax')
    return result


def select_hotlap(data, circuit):
    matches = []
    for kind, fields in sections(data):
        if kind != 'HOTLAP' or ('Circuit', circuit) not in fields:
            continue
        values = dict(fields)
        if len(values) != len(fields):
            raise ValueError('selected event has duplicate fields/circuits')
        if values.get('Type') != 'FASTEST':
            raise ValueError('only the selected FASTEST event is supported')
        laps = int(values['Laps'])
        if not 1 <= laps <= 32:
            raise ValueError('event lap count out of range')
        rain, fog = int(values['Rain']), int(values['Fog'])
        if rain != 0 or fog != 0:
            raise ValueError('selected milestone expects dry clear weather')
        matches.append({'kind': kind, 'type': values['Type'], 'circuit': circuit,
                        'laps': laps, 'target_raw': values['Time'],
                        'target_ms': time_ms(values['Time']), 'rain': rain, 'fog': fog})
    if len(matches) != 1:
        raise ValueError('selected event must occur exactly once')
    return matches[0]


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('chapter', type=Path)
    ap.add_argument('output', type=Path)
    ap.add_argument('--circuit', default='STJAMES 27')
    args = ap.parse_args()
    data = args.chapter.read_bytes()
    event = select_hotlap(data, args.circuit)
    args.output.write_text(json.dumps({'schema': 'msr3ds.event-research/1',
        'event': event, 'chapter_sha256': hashlib.sha256(data).hexdigest(),
        'time_parser': '0x8c0168cc, INI type 6',
        'limits': 'Configuration only; no runtime countdown, crossings, finish or Kudos verification'}, indent=2)+'\n')
    print('%s: %d laps, target %d ms' % (event['circuit'], event['laps'], event['target_ms']))


if __name__ == '__main__':
    main()
