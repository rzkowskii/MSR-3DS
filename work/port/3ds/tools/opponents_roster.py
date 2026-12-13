"""Read opponent choices from the extracted INI files and resolve vehicle variants."""
import argparse, ctypes as C, json, struct, subprocess, sys, tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import roster_memory as H

from frontend_dump import unpak

FRONT = None
FILES = ['CHAPTER%02d.INI' % i for i in range(1, 25)] + ['FINAL_CHAPTER.INI', 'EXTRAS.INI']
# race section -> type byte (order of the type name table built by 0x8c015108)
TYPES = {'HOTLAP': 0, 'TIMEDRUN': 1, 'TIMEATTACK': 2, 'ONEONONE': 3, 'HEADTOHEAD': 4,
         'STREETRACE': 5, 'CHALLENGE': 6, 'CHAMPIONSHIP': 7, 'CARCHALLENGE': 8}

G = 0x8c186044
CARS, NCARS = G + 0xbc04, G + 0x1ca70
OPPS, NOPPS = G + 0x143c4, G + 0x1ca84
RACES, NRACES = G + 0x163cc, G + 0x1ca90
SETUP, DREC = G + 0x2d60, G + 0x1caa0
CHAPTERS, NTABLE = G + 0x1bf34, G + 0x1c128
HEAP = 0x8c700000


def sections(name):
    data = (FRONT / name).read_bytes()
    if data[:4] == b'Pak\x1b':
        data = unpak(data)
        data = data[0] if isinstance(data, tuple) else data
    out = []
    for line in bytes(data).decode('latin1').splitlines():
        line = line.split(';', 1)[0].strip()
        if line.startswith('[') and ']' in line:
            out.append((line[1:line.index(']')].strip(), []))
        elif '=' in line and out:
            k, v = line.split('=', 1)
            out[-1][1].append((k.strip(), v.strip()))
    return out


def atof(v):
    try:
        return float(v.split()[0])
    except (ValueError, IndexError):
        return 0.0


def load_ini():
    cars = []
    for kind, f in sections('CARS.INI'):
        if kind.upper() != 'CAR':
            continue
        d = dict(f)
        cols = []
        for k, v in f:
            if k == 'Colour':
                if v.startswith('"'):
                    nm, rest = v[1:].split('"', 1)
                else:
                    nm, _, rest = v.partition(' ')
                n = [int(x) for x in rest.split()[:7]]
                cols.append((nm, n + [0] * (7 - len(n))))
        cars.append({'d': d, 'colours': cols})
    for i, c in enumerate(cars):           # "0" colour entries, as in 0x8c015a60
        for j, (nm, _) in enumerate(c['colours']):
            if nm == '0':
                p = cars[i - 1] if i else None
                if p and p['d'].get('Group') == c['d'].get('Group') and j < len(p['colours']):
                    c['colours'][j] = p['colours'][j]
                else:
                    del c['colours'][j:]
                    break
    opps = [dict(f) for k, f in sections('OPPONENTS.INI') if k.upper() == 'OPPONENT']
    chapters, races = [], []
    for fn in FILES:
        for kind, f in sections(fn):
            key = kind.upper().replace(' ', '').replace('_', '')
            if key == 'CHAPTER':
                d = dict(f)
                chapters.append({'file': fn, 'name': d.get('Name'), 'scale': atof(d.get('AIPerformanceScale', '0'))})
            elif key in TYPES:
                names = []
                for k, v in f:
                    if k == 'Opponent':
                        names.append('%02d_%s' % (len(chapters), v) if len(v) == 2 else v)
                races.append({'file': fn, 'section': kind, 'type': TYPES[key], 'chapter': max(len(chapters) - 1, 0),
                              'fields': dict(f), 'opponents': names})
    return cars, opps, chapters, races


class Heap:
    def __init__(self, size):
        self.buf = bytearray(size)
        self.used = 4
        self.seen = {}

    def alloc(self, data, align=4):
        self.used = (self.used + align - 1) & ~(align - 1)
        a = self.used
        assert a + len(data) <= len(self.buf)
        self.buf[a:a + len(data)] = data
        self.used += len(data)
        return HEAP + a

    def string(self, s):
        if s not in self.seen:
            self.seen[s] = self.alloc(s.encode('latin1') + b'\0')
        return self.seen[s]


def retail_regions(cars, opps, chapters, race, mode=8, player_car=0):
    """Memory image for one race: {addr: bytearray}, plus the race entry address."""
    h = Heap(0x8000)
    cb = bytearray(len(cars) * 0x1bc)
    for i, c in enumerate(cars):
        d, o = c['d'], i * 0x1bc
        for off, k in ((0, 'Model'), (4, 'Name'), (8, 'Ident'), (12, 'Style'), (16, 'Group')):
            H.put(cb, o + off, 'I', h.string(d.get(k, '')))
        H.put(cb, o + 0x20, 'f', atof(d.get('Scale', '0')))
        H.put(cb, o + 0xec, 'f', atof(d.get('AIBrakeForce', '0')))
        for off, k in ((0x28, 'Topless'), (0x29, 'Hard'), (0x2a, 'Soft')):
            cb[o + off] = int(d.get(k, '0')) & 255
        H.put(cb, o + 0x11c, 'I', len(c['colours']))
        for j, (nm, n) in enumerate(c['colours'][:13]):
            r, g, b, e, f, gg, hh = [x & 255 for x in n]
            H.put(cb, o + 0x120 + 12 * j, 'III', h.string(nm), r << 16 | g << 8 | b,
                  e | f << 8 | gg << 16 | hh << 24)
    ob = bytearray(len(opps) * 20)
    for i, p in enumerate(opps):
        H.put(ob, i * 20, 'IIiII', h.string(p['Name']), h.string(p.get('Car', '')), int(p.get('Driver', '0')),
              h.string(p.get('Colour', '')), h.string(p.get('Numberplate', '')))
    names = h.alloc(b''.join(struct.pack('<I', h.string(n)) for n in race['opponents']) or bytes(4))
    entry = bytearray(0x28)
    entry[4], entry[5] = race['type'], len(race['opponents'])
    H.put(entry, 0x20, 'I', names)
    reg = {HEAP: h.buf, CARS: cb, OPPS: ob, RACES: entry}
    glob = bytearray(0x40)
    n = len(race['opponents']) + 1
    H.put(glob, 8, 'I', 1)                       # G+0xb8 humans
    H.put(glob, 0x28, 'II', race['type'], mode)  # G+0xd8, G+0xdc
    reg[G + 0xb0] = glob
    ch = bytearray(0x300)
    for i, c in enumerate(chapters[:25]):
        H.put(ch, i * 20 + 16, 'f', c['scale'])
    reg[CHAPTERS] = ch
    g3 = bytearray(0x20); H.put(g3, 0x10, 'I', race['chapter']); reg[G + 0x3a0] = g3
    cnt = bytearray(0x34)
    H.put(cnt, NCARS - (G + 0x1ca6c), 'I', len(cars))
    H.put(cnt, NOPPS - (G + 0x1ca6c), 'I', len(opps))
    reg[G + 0x1ca6c] = cnt
    reg[DREC] = H.image(DREC, 6 * 0x28c)
    setup = bytearray(7 * 0x40)
    H.put(setup, 0, 'II', player_car, 1)
    H.put(setup, 8, 'i', -1)
    reg[SETUP] = setup
    reg[G + 0x1dee0] = bytearray(0x60)
    for a, ln in ((0x8c0f7698, 4), (0x8c112134, 4), (0x8c10747c, 256), (0x8c114b08, 0x18)):
        reg[a] = H.image(a, ln)
    reg[0x8c53bb00] = bytearray(0x50)
    reg[0x8c1ac2d0] = bytearray(8)
    reg[0x8c1ac34c] = bytearray(8)
    assert n <= 6, 'more than 5 opponents'
    return reg, RACES


def build_lib(workdir=None):
    workdir = workdir or tempfile.mkdtemp(prefix='aib-roster-lib-')
    return H.build(workdir, 'roster', [H.LSRC / 'aimem.c', H.LSRC / 'ai_roster.c'])


def run_race(lib, reg):
    m = H.AiMem(); lib.aiMemInit(C.byref(m)); bufs = {}
    for a, d in sorted(reg.items()):
        bufs[a] = C.create_string_buffer(bytes(d), len(d))
        assert lib.aiMemMap(C.byref(m), C.c_uint32(a), len(d), bufs[a]) == 0, hex(a)
    p = C.byref(m); u = C.c_uint32; stale = u(0)
    lib.ai_8c015bcc(p, u(0))
    lib.ai_8c0161f2(p, C.byref(stale))
    lib.ai_8c01c5fa(p, u(RACES))
    lib.ai_8c012302(p)
    lib.ai_8c012808(p)
    lib.ai_8c07f1dc(p)
    assert m.faults == 0, 'unmapped access %#x' % m.faultAddr
    return {a: b.raw[:len(reg[a])] for a, b in bufs.items()}
