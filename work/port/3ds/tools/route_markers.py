#!/usr/bin/env python3
"""Original-faithful race-marker resolver for one area route slot.

Models, from the SH-4 disassembly of MSR.BIN (USA Rev A) and checked against the
original executable by ``check_route_markers.py``:

* Loader 0x8c076992: copies ``size`` bytes from slot+4 (the 0x22 route
  chunk) into a heap block; 0x8c53b4e4 points at it.
* 0x8c0746e0 registration: ``find_first(root, 0x23)`` (0x8c0735e8) then
  ``find_first(section, 0x26)`` and ``find_next(record, 0x26)`` (0x8c07365e).
  Both walks are depth-first over node, children, then later siblings; neither
  climbs to a parent.  Every type-0x26 record whose name is not exactly
  (case-sensitive strcmp 0x8c098a70) ``Reverb`` becomes a 20-byte entry, in
  walk order, duplicates included.  Name/payload = record+8 (record+12 for an
  indirect-child record).
* 0x8c0c85f8: every entry with case-insensitive prefix ``StartPos`` (strnicmp
  0x8c095ab8, n=8) is copied in turn, so the LAST one wins; likewise
  ``RaceStartPos``.  A duplicate only prints a warning.
* 0x8c0c8746: every entry with case-insensitive prefix ``Split`` (n=5) is copied
  in walk order into a 40-entry table at base+0x1dae4 (endpoints a=payload+0x50,
  b=payload+0x78, 12 bytes each).  More than 40 prints a warning but is NOT
  clamped: entries 40.. overwrite base+0x1dea4.. (count, RaceStartPos and
  StartPos copies).  The count is stored at base+0x1dea4 afterwards.
* 0x8c0c87f8: copies StartPos flag+a+b (28 bytes at base+0x1dec4) to
  base+0x1da08, copies table entries 0..2 to the active gates at base+0x1da24
  and sets the active count to 3, whatever the table count was.

So the lap gates are the first three ``Split``-prefixed records in walk order
(by position, not by name); later duplicates/extra splits are copied into the
table and never read again (no other literal reference to base+0x1dae4/0x1dea4
exists in MSR.BIN).  Gate tests (0x8c0c8a82 -> 0x8c0c8978) and the split map
loop at 0x8c049cc4 read X/Z only; the only reads of a split Y are active
split 0 (base+0x1da24/0x1da30: ground snap at 0x8c042e56, start-line object at
0x8c043032/0x8c0430ca).  A non-finite Y in active split 1 or 2 is never read.

Owner-derived course data: keep outputs local.
"""
import math
import struct

BASE = 0x8c186044
ROOT_ADDR = 0x8c700000           # where check_route_markers.py places the route copy
TAIL = 0x200                     # zero bytes the checker places after the copy
TYPE_SECTION, TYPE_RECORD = 0x23, 0x26
OFF = {'active_count': 0x1da04, 'start_copy': 0x1da08, 'active': 0x1da24,
       'table': 0x1dae4, 'table_count': 0x1dea4, 'race_flag': 0x1dea8, 'race_a': 0x1deac,
       'race_b': 0x1deb8, 'start_flag': 0x1dec4, 'start_a': 0x1dec8, 'start_b': 0x1ded4}
REGION = (0x1da00, 0x1df00)      # compared output window (offsets from BASE)
TABLE_CAPACITY = 40
ACTIVE = 3
SPLIT_Y_READ = (0,)              # active split indices whose Y the executable reads
TYPE_NAMES = [('Train', 5, 10)] + [(n, None, t) for n, t in (
    ('f18', 11), ('BOEING', 12), ('PLANE', 12), ('CHOPPER', 13), ('TRAFFIC', 14),
    ('BOAT', 15), ('BIRDPATH', 16), ('Cones', 17), ('Slalom', 18), ('Weave', 19))] + [
    ('StartPos', 8, 1), ('SplitPos', 8, 1)]


class MarkerError(ValueError):
    pass


def _fold(c):
    return c - 32 if 0x61 <= c <= 0x7a else c


class Route:
    """The loaded route copy: ``size`` bytes from slot+4, then TAIL zero bytes."""

    def __init__(self, data):
        self.mem = bytes(data) + bytes(TAIL)
        self.size = len(data)

    def u32(self, off):
        if not 0 <= off <= len(self.mem) - 4:
            raise MarkerError('read outside the route copy at +0x%x' % off)
        return struct.unpack_from('<I', self.mem, off)[0]

    def link(self, off, rel):
        n = (ROOT_ADDR + off + rel) & 0xffffffff
        return n - ROOT_ADDR

    def child(self, off):
        flags = self.u32(off)
        if not flags & 0x80000000:
            return None
        if flags & 0x40000000:
            return self.link(off, 12 + self.u32(off + 8))
        return off + 8

    def kind(self, off):
        return (self.u32(off) >> 8) & 0xffff

    def payload(self, off):
        """0x8c0736de."""
        flags = self.u32(off)
        if not flags & 0x80000000:
            return off + 8
        if flags & 0x40000000:
            return off + 12
        raise MarkerError('record at +0x%x has no payload (child without offset)' % off)

    def cstr(self, off, limit=256):
        end = self.mem.find(b'\0', off, off + limit)
        if off < 0 or end < 0:
            raise MarkerError('unterminated name at +0x%x' % off)
        return self.mem[off:end]

    def bytes12(self, off):
        if not 0 <= off <= len(self.mem) - 12:
            raise MarkerError('endpoint read outside the modelled copy at +0x%x' % off)
        return self.mem[off:off + 12]


def find_first(r, off, kind, depth=0):
    """0x8c0735e8: node, its children (recursively), then later siblings."""
    seen = 0
    while True:
        if depth > 64 or seen > 100000:
            raise MarkerError('chunk walk too deep/long')
        seen += 1
        if r.kind(off) == kind:
            return off
        c = r.child(off)
        if c is not None:
            hit = find_first(r, c, kind, depth + 1)
            if hit is not None:
                return hit
        nxt = r.u32(off + 4)
        if not nxt:
            return None
        off = r.link(off, nxt)


def find_next(r, start, kind):
    """0x8c07365e: like find_first but skips the start node itself."""
    off, seen = start, 0
    while True:
        if seen > 100000:
            raise MarkerError('chunk walk too long')
        seen += 1
        if r.kind(off) == kind and off != start:
            return off
        c = r.child(off)
        if c is not None:
            hit = find_first(r, c, kind, 1)
            if hit is not None:
                return hit
        nxt = r.u32(off + 4)
        if not nxt:
            return None
        off = r.link(off, nxt)


def prefix_match(name, prefix, case_insensitive=True):
    n = len(prefix)
    head = name[:n]
    if len(head) < n:
        return False
    if case_insensitive:
        return bytes(_fold(c) for c in head) == bytes(_fold(c) for c in prefix)
    return head == prefix


def equal_i(name, other):
    return len(name) == len(other) and prefix_match(name, other)


def entry_type(name):
    for text, n, t in TYPE_NAMES:
        if (prefix_match(name, text.encode()) if n else equal_i(name, text.encode())):
            return t
    return 0


def register(r, all_depths=False):
    """0x8c0746e0 -> (entries, reverbs) as lists of payload offsets, walk order.

    ``all_depths`` is a mutation control (whole-section walk, as route_all does)."""
    sec = find_first(r, 0, TYPE_SECTION)
    if sec is None:
        return None
    first = find_first(r, sec, TYPE_RECORD)
    if first is None:
        return None
    recs, rec = [], first
    while rec is not None:
        recs.append(rec)
        if len(recs) > 4096:
            raise MarkerError('too many records')
        rec = find_next(r, rec, TYPE_RECORD)
    entries, reverbs = [], []
    for rec in recs:
        p = r.payload(rec)
        (reverbs if r.cstr(p) == b'Reverb' else entries).append(p)
    return entries, reverbs


def resolve(data, mutation=None):
    """Resolve one route copy.  ``mutation`` names a negative control."""
    r = Route(data)
    reg = register(r)
    if reg is None:
        raise MarkerError('no type-0x23 section or no type-0x26 record (registration returns early)')
    entries, reverbs = reg
    names = [r.cstr(p) for p in entries]
    ci = mutation != 'case_sensitive_prefix'

    def having(prefix):
        return [p for p, n in zip(entries, names) if prefix_match(n, prefix, ci)]
    starts, races, splits = having(b'StartPos'), having(b'RaceStartPos'), having(b'Split')
    if mutation == 'first_start_wins':
        starts, races = starts[:1], races[:1]
    if mutation == 'split_by_name':        # route_all's first-occurrence-by-name policy
        byname = []
        for want in (b'SplitPos1', b'SplitPos2', b'SplitPos3'):
            byname += [p for p, n in zip(entries, names) if n == want][:1]
        splits = byname + [p for p in splits if p not in byname]
    if mutation == 'clamp_table':
        splits = splits[:TABLE_CAPACITY]
    # memory model of the output window (None = untouched)
    hi = max(REGION[1], OFF['table'] + 24 * len(splits))
    mem = {}

    def put(off, raw):
        for i, b in enumerate(raw):
            mem[off + i] = b

    def get(off, n):
        if not all(off + i in mem for i in range(n)):
            return None
        return bytes(mem[off + i] for i in range(n))
    w32 = lambda off, v: put(off, struct.pack('<I', v))
    w32(OFF['race_flag'], 0)
    w32(OFF['start_flag'], 0)
    for p in starts:
        put(OFF['start_a'], r.bytes12(p + 0x50)); put(OFF['start_b'], r.bytes12(p + 0x78))
        w32(OFF['start_flag'], 1)
    for p in races:
        put(OFF['race_a'], r.bytes12(p + 0x50)); put(OFF['race_b'], r.bytes12(p + 0x78))
        w32(OFF['race_flag'], 1)
    for i, p in enumerate(splits):
        put(OFF['table'] + 24 * i, r.bytes12(p + 0x50) + r.bytes12(p + 0x78))
    w32(OFF['table_count'], len(splits))
    for i in range(28):
        src = OFF['start_flag'] + i
        if src in mem:
            mem[OFF['start_copy'] + i] = mem[src]
        else:
            mem.pop(OFF['start_copy'] + i, None)
    for i in range(ACTIVE * 24):
        src = OFF['table'] + i
        if src in mem:
            mem[OFF['active'] + i] = mem[src]
        else:
            mem.pop(OFF['active'] + i, None)
    w32(OFF['active_count'], ACTIVE)

    def point(raw):
        return None if raw is None else struct.unpack('<3f', raw)
    active = []
    for k in range(ACTIVE):
        a = get(OFF['active'] + 24 * k, 12)
        b = get(OFF['active'] + 24 * k + 12, 12)
        active.append({'a': point(a), 'b': point(b),
                       'name': names[entries.index(splits[k])].decode('ascii', 'replace') if k < len(splits) else None})
    fl = get(OFF['start_flag'], 4)
    start_ok = fl is not None and struct.unpack('<I', fl)[0] == 1
    rf = get(OFF['race_flag'], 4)
    race_ok = rf is not None and struct.unpack('<I', rf)[0] == 1
    return {
        'entries': entries, 'reverbs': reverbs, 'names': names,
        'types': [entry_type(n) for n in names],
        'start_count': len(starts), 'race_count': len(races), 'split_count': len(splits),
        'split_names': [names[entries.index(p)].decode('ascii', 'replace') for p in splits],
        'start': {'a': point(get(OFF['start_a'], 12)), 'b': point(get(OFF['start_b'], 12))} if start_ok else None,
        'race': {'a': point(get(OFF['race_a'], 12)), 'b': point(get(OFF['race_b'], 12))} if race_ok else None,
        'active': active, 'overflow': len(splits) > TABLE_CAPACITY,
        'region': {o: mem[o] for o in mem if o < hi + 64}, 'route': r,
    }


def slot_copy(rdata, offsets, i):
    """Bytes the loader copies for area slot ``i`` (``size`` bytes from slot+4)."""
    o = offsets[i]
    size = struct.unpack_from('<I', rdata, o)[0]
    if o + 4 + size > len(rdata):
        raise MarkerError('route copy extends past the area file')
    return rdata[o + 4:o + 4 + size]


def gates(res):
    """Gate endpoints as route_all consumes them (names map to resolved roles)."""
    out = {}
    if res['start']:
        out['StartPos'] = res['start']
    for k, n in enumerate(('SplitPos1', 'SplitPos2', 'SplitPos3')):
        if k < res['split_count']:
            out[n] = res['active'][k]
    if res['race']:
        out['RaceStartPos'] = res['race']
    return out


def _finite_xz(p):
    return p is not None and math.isfinite(p[0]) and math.isfinite(p[2]) and abs(p[0]) < 8192 and abs(p[2]) < 8192


def assess(res, auxiliary_pairs):
    """route_all-compatible verdict: (reasons, caveats, notes, aux_exact).

    reasons  -> unverified; caveats -> verified-caveat; notes are informational
    facts the original handles deterministically (duplicates, extra splits,
    unread non-finite Y) and do not block verification."""
    reasons, caveats, notes = [], [], []
    g = gates(res)
    for n in ('StartPos', 'SplitPos1', 'SplitPos2', 'SplitPos3', 'RaceStartPos'):
        if n not in g:
            reasons.append('original resolves no %s' % n)
    if res['overflow']:
        reasons.append('%d Split records overflow the 40-entry table (overwrites start/race copies)' % res['split_count'])
    if reasons:
        return reasons, caveats, notes, False
    expect = ['SplitPos1', 'SplitPos2', 'SplitPos3']
    got = [a['name'] for a in res['active']]
    if got != expect:   # the executable matches by position and 'Split' prefix only
        notes.append('active split records are named %s' % got)
    for n, p in g.items():
        for k in ('a', 'b'):
            if not _finite_xz(p[k]):
                reasons.append('non-finite/out-of-range X/Z in %s.%s' % (n, k))
    for k, p in enumerate(res['active']):
        for e in ('a', 'b'):
            if not math.isfinite(p[e][1]):
                (caveats if k in SPLIT_Y_READ else notes).append(
                    'non-finite Y in active split %d (%s.%s) %s' % (k, p['name'], e,
                    'is read by the executable' if k in SPLIT_Y_READ else 'is never read (X/Z-only consumers)'))
    for n in ('StartPos', 'RaceStartPos'):
        for e in ('a', 'b'):
            if not math.isfinite(g[n][e][1]):
                caveats.append('non-finite Y in %s.%s (consumer Y use not decoded)' % (n, e))
    if res['start_count'] > 1 or res['race_count'] > 1:
        notes.append('StartPos x%d / RaceStartPos x%d: the last one is used' % (res['start_count'], res['race_count']))
    if res['split_count'] > ACTIVE:
        notes.append('%d Split records; the first three by position are the gates, the rest are copied to an unread table'
                     % res['split_count'])
    aux_exact = False
    if not reasons:
        packed = [(math.trunc(g[n][k][0] * 2), math.trunc(g[n][k][2] * 2))
                  for n in ('StartPos', 'SplitPos1', 'SplitPos2', 'SplitPos3') for k in ('a', 'b')]
        aux_exact = packed == auxiliary_pairs
        if not aux_exact:
            reasons.append('resolved marker/auxiliary pair mismatch')
    return reasons, caveats, notes, aux_exact


# ------------------------------------------------------- route_all integration
def route_all_entry(rdata, offsets, local, route):
    """Drop-in for route_all.resolve_area's marker block.

    Returns {'reasons', 'caveats', 'marker_notes', 'gates', 'aux_exact',
    'active_split_names', 'split_count'}; gates carry Y as stored (route_all
    zeroes Y before its X/Z-only checks)."""
    try:
        res = resolve(slot_copy(rdata, offsets, local))
    except (MarkerError, struct.error) as e:
        return {'reasons': ['marker resolve: %s' % e], 'caveats': [], 'marker_notes': [], 'gates': {}}
    reasons, caveats, notes, aux = assess(res, route['auxiliary_pairs'])
    g = gates(res)
    return {'reasons': reasons, 'caveats': caveats, 'marker_notes': notes, 'aux_exact': aux,
            'gates': {n: {'a': list(v['a']), 'b': list(v['b'])} for n, v in g.items()},
            'active_split_names': [a['name'] for a in res['active']], 'split_count': res['split_count']}
