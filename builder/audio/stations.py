#!/usr/bin/env python3
"""Lane 5.5: symbolic trace of the 9 MSR radio station builders in MSR.BIN.

Called by the local audio converter.

Finds every literal-pool reference to a station-name string (file 0x107b4c +
0x18*k), locates the code that loads the station table pointer (0x8c11918c),
and runs a tiny symbolic SH-4 interpreter (subset) from there until rts or a
budget, recording struct stores and calls. Output is derived data only (offsets,
small integers); no retail bytes are copied out.
"""
import struct
import re

BASE = 0x8c010000
NAMES = 0x107b4c
FREQS = 0x107c24

def s8(x): return x - 256 if x & 0x80 else x

class V:
    """Symbolic value: base (str or None) + integer offset."""
    __slots__ = ("b", "o")
    def __init__(s, b, o=0): s.b, s.o = b, o & 0xffffffff
    def add(s, other):
        if isinstance(other, int): return V(s.b, s.o + other)
        if s.b is None: return V(other.b, other.o + s.o)
        if other.b is None: return V(s.b, s.o + other.o)
        return V("(%s+%s)" % (s, other))
    def key(s): return (s.b, s.o)
    def __repr__(s):
        if s.b is None: return hex(s.o)
        o = s.o if s.o < 0x80000000 else s.o - (1 << 32)
        return s.b if o == 0 else "%s%+#x" % (s.b, o)

def rd32(d, a): return struct.unpack_from("<I", d, a - BASE)[0]
def rd16(d, a): return struct.unpack_from("<h", d, a - BASE)[0]

def trace(d, start, budget=1200):
    R = [V("r%d" % i) for i in range(16)]
    R[15] = V("SP")
    mem = {}
    calls, stores = [], []
    pc = start
    delay = None
    steps = 0
    def load(addr):
        k = addr.key()
        if k in mem: return mem[k]
        if addr.b is None and BASE <= addr.o < BASE + len(d) - 3:
            return V(None, rd32(d, addr.o))
        return V("[%r]" % addr)
    def store(addr, val):
        mem[addr.key()] = val
        if addr.b != "SP": stores.append((repr(addr), repr(val)))
    while steps < budget:
        steps += 1
        op = struct.unpack_from("<H", d, pc - BASE)[0]
        n, m, lo, hi = (op >> 8) & 15, (op >> 4) & 15, op & 15, op >> 12
        nxt = pc + 2
        jump = None
        if hi == 0xd:  # mov.l @(disp,pc),rn
            R[n] = V(None, rd32(d, (pc & ~3) + 4 + (op & 0xff) * 4))
        elif hi == 0x9:
            R[n] = V(None, rd16(d, pc + 4 + (op & 0xff) * 2))
        elif hi == 0xe:
            R[n] = V(None, s8(op & 0xff))
        elif hi == 0x7:
            R[n] = R[n].add(s8(op & 0xff))
        elif hi == 0x3 and lo == 0xc:
            R[n] = R[n].add(R[m])
        elif hi == 0x6 and lo == 0x3:
            R[n] = R[m]
        elif hi == 0x6 and lo == 0x2:
            R[n] = load(R[m])
        elif hi == 0x6 and lo == 0x6:
            R[n] = load(R[m]); R[m] = R[m].add(4)
        elif hi == 0x5:
            R[n] = load(R[m].add(lo * 4))
        elif hi == 0x1:
            store(R[n].add(lo * 4), R[m])
        elif hi == 0x2 and lo == 0x2:
            store(R[n], R[m])
        elif hi == 0x2 and lo == 0x6:
            R[n] = R[n].add(-4); store(R[n], R[m])
        elif hi == 0x0 and lo == 0xe:
            R[n] = load(R[m].add(R[0]))
        elif hi == 0x0 and lo in (0x4, 0x5, 0x6):  # mov.{b,w,l} rm,@(r0,rn)
            store(R[n].add(R[0]), R[m] if lo == 6 else V("%s.%s" % (R[m], "bw"[lo - 4])))
        elif hi == 0x0 and lo in (0xc, 0xd):
            R[n] = V("[%r].%s" % (R[m].add(R[0]), "bw"[lo - 0xc]))
        elif hi == 0x2 and lo in (0x0, 0x1):  # mov.{b,w} rm,@rn
            store(R[n], V("%s.%s" % (R[m], "bw"[lo])))
        elif hi == 0x8 and n in (0x0, 0x1):  # mov.{b,w} r0,@(disp,rm)
            sc = 1 if n == 0 else 2
            store(R[m].add((op & 15) * sc), V("%s.%s" % (R[0], "bw"[n])))
        elif hi == 0x8 and n == 0x8:
            pass  # cmp/eq #imm,r0 (flags ignored; straight-line builders)
        elif hi == 0xb:  # bsr
            disp = op & 0xfff
            if disp & 0x800: disp -= 0x1000
            jump = ("call", V(None, pc + 4 + disp * 2))
        elif hi == 0x4 and (op & 0xff) == 0x0b:  # jsr
            jump = ("call", R[n])
        elif hi == 0x4 and (op & 0xff) == 0x2b:  # jmp (tail)
            jump = ("tail", R[n])
        elif hi == 0xa:
            disp = op & 0xfff
            if disp & 0x800: disp -= 0x1000
            jump = ("bra", pc + 4 + disp * 2)
        elif op == 0x000b:
            jump = ("rts", None)
        elif op in (0x0009, 0x4f22, 0x4f26):
            pass
        else:
            calls.append({"pc": hex(pc), "unhandled": hex(op)})
            break
        if delay is not None:
            kind, tgt = delay; delay = None
            if kind == "call":
                calls.append({"pc": hex(pc - 2), "fn": repr(tgt),
                              "r4": repr(R[4]), "r5": repr(R[5]),
                              "r6": repr(R[6]), "r7": repr(R[7])})
                R[0] = V("ret@%x" % (pc - 2))
                pc = nxt; continue
            if kind == "bra": pc = tgt; continue
            if kind == "tail":
                calls.append({"pc": hex(pc - 2), "fn": repr(tgt), "tail": True,
                              "r4": repr(R[4]), "r5": repr(R[5])})
            return calls, stores, "end@%x" % pc
        if jump: delay = jump
        pc = nxt
    return calls, stores, "budget"

FUNC = 0x8c0cc694  # station-table builder (prologue e6 2f 22 4f c0 7f)

def records(d):
    calls, stores, why = trace(d, FUNC, budget=40000)
    names = {BASE + NAMES + 0x18 * k: d[NAMES + 0x18 * k:].split(b"\0")[0].decode()
             for k in range(9)}
    # group stores by station record: a store of a name pointer opens a record
    recs, cur = [], None
    for addr, val in stores:
        try: v = int(val, 16)
        except ValueError: v = None
        if v in names:
            cur = {"name": names[v], "rec": addr, "fields": {}}
            recs.append(cur); continue
        if cur is None: continue
        off = int(addr, 16) - int(cur["rec"], 16) if addr.startswith("0x") else None
        if off is not None and 0 <= off < 0x88:
            cur["fields"]["+%#04x" % off] = val
    return sorted(recs, key=lambda item: int(item["rec"], 16))


def tables(d):
    def va(a, n): o = a - BASE; return d[o:o + n]
    bases = struct.unpack('<4I', va(0x8c119070, 16))
    gt = [struct.unpack('<HBBI', va(0x8c118828 + 8 * i, 8)) for i in range(249)]
    vol = struct.unpack('<256i', va(0x8c118428, 1024))
    plist = struct.unpack('<30I', va(0x8c118ff8, 120))
    tmpl = [tuple(va(0x8c106d3b + 4 * i, 4)) for i in range(14)]

    def val(expr):
        """-> (kind, value): ('g', global index) | ('c', const)"""
        m = re.fullmatch(r'\[\[0x8c54fe84\]\+(0x[0-9a-f]+)\]\+(0x[0-9a-f]+)(?:\.[wb])?', expr)
        if m: return bases[int(m.group(1), 16) // 4] + int(m.group(2), 16)
        m = re.fullmatch(r'\[\[0x8c54fe84\]\]\+(0x[0-9a-f]+)(?:\.[wb])?', expr)
        if m: return bases[0] + int(m.group(1), 16)
        m = re.fullmatch(r'\[\[0x8c54fe84\]\+(0x[0-9a-f]+)\](?:\.[wb])?', expr)
        if m: return bases[int(m.group(1), 16) // 4]
        m = re.fullmatch(r'\[\[0x8c54fe84\]\](?:\.[wb])?', expr)
        if m: return bases[0]
        m = re.fullmatch(r'(0x[0-9a-f]+)(?:\.[wb])?', expr)
        if m: return int(m.group(1), 16)
        raise ValueError(expr)
    # station names come from the first literal pool the lane found; take them from the trace
    sts = []
    for s in records(d):
        f = s['fields']
        g = lambda off: val(f['+0x%02x' % off])
        voice = [g(8 + 4 * k) for k in range(14)]
        song = []
        for j in range(3):
            b = 0x4c + 0x14 * j
            tri = [(g(b + 4 + 4 * k), g(b + 6 + 4 * k), g(b + 7 + 4 * k)) for k in range(3)]
            song.append((g(b), tri, g(b + 0x10), g(b + 0x12)))
        sts.append((s['name'], int(s['rec'], 16), voice, song))
    sts.sort(key=lambda x: x[1])

    if len(sts) != 9:
        raise ValueError("Could not reconstruct station layouts")
    blob = bytearray(b"RDO1" + struct.pack("<4I", *bases))
    for seconds, track, part, _ in gt:
        blob += struct.pack("<HBB", seconds, track, part)
    blob += struct.pack("<256i", *vol) + bytes(plist)
    for template in tmpl:
        blob += bytes(template)
    for name, _, voice, songs in sts:
        blob += struct.pack("<24s14H", name.encode(), *voice)
        for music, triples, t10, t12 in songs:
            blob += struct.pack("<H", music)
            for triple in triples:
                blob += struct.pack("<HBB", *triple)
            blob += struct.pack("<HH", t10, t12)
    return bytes(blob)
