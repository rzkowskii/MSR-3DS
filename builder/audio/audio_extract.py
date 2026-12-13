"""Decode AICA sample banks and read the ADX tracks from a local AFS archive."""
import array, math, os, struct, sys

def afs_entries(path):
    """Standard AFS: 'AFS\\0', count, count*(offset,size).  No name table on this disc."""
    with open(path, 'rb') as f:
        h = f.read(8)
        if h[:4] != b'AFS\0':
            raise ValueError('not an AFS: %s' % path)
        n = struct.unpack('<I', h[4:])[0]
        t = struct.unpack('<%dI' % (2 * n), f.read(8 * n))
    return [(t[2 * i], t[2 * i + 1]) for i in range(n)]

def adx_header(b):
    if b[0:2] != b'\x80\x00':
        raise ValueError('not ADX')
    cro = struct.unpack('>H', b[2:4])[0]
    enc, bsz, bits, ch = b[4], b[5], b[6], b[7]
    sr, total = struct.unpack('>II', b[8:16])
    hp, ver, flags = struct.unpack('>HBB', b[16:20])
    return dict(data_off=cro + 4, enc=enc, block=bsz, bits=bits, ch=ch, rate=sr,
                samples=total, highpass=hp, version=ver, flags=flags)

def adx_coefs(hp, sr):
    a = math.sqrt(2) - math.cos(2 * math.pi * hp / sr)
    b = math.sqrt(2) - 1
    c = (a - math.sqrt((a + b) * (a - b))) / b
    return int(c * 2 * 4096), int(-c * c * 4096)

def adx_decode(b, max_samples=None):
    """Standard ADX (encoding 3, 4-bit, 18-byte frames).  Returns (hdr, [array('h') per channel])."""
    h = adx_header(b)
    if h['enc'] != 3 or h['bits'] != 4 or h['block'] != 18:
        raise ValueError('unsupported ADX variant %r' % h)
    ch = h['ch']
    c1, c2 = adx_coefs(h['highpass'], h['rate'])
    n = h['samples'] if max_samples is None else min(h['samples'], max_samples)
    frames = (n + 31) // 32
    out = [array.array('h') for _ in range(ch)]
    hist = [[0, 0] for _ in range(ch)]
    pos = h['data_off']
    for _ in range(frames):
        for c in range(ch):
            fr = b[pos:pos + 18]; pos += 18
            if len(fr) < 18:
                break
            scale = (((fr[0] << 8) | fr[1]) & 0x1fff) + 1
            s1, s2 = hist[c]
            o = out[c]
            for k in range(2, 18):
                v = fr[k]
                for nib in (v >> 4, v & 15):
                    if nib > 7:
                        nib -= 16
                    s = nib * scale + ((c1 * s1 + c2 * s2) >> 12)
                    s = -32768 if s < -32768 else 32767 if s > 32767 else s
                    o.append(s)
                    s2 = s1; s1 = s
            hist[c] = [s1, s2]
    for c in range(ch):
        del out[c][n:]
    return h, out

def afs_track(city, idx, disc):
    p = os.path.join(disc, 'SOUND', city.upper() + '.AFS')
    ents = afs_entries(p)
    off, size = ents[idx]
    with open(p, 'rb') as f:
        f.seek(off)
        return f.read(size)

# ---------------------------------------------------------------- SMPB (AICA sample bank)

QM = (1, 3, 5, 7, 9, 11, 13, 15, -1, -3, -5, -7, -9, -11, -13, -15)
IS = (0xe6, 0xe6, 0xe6, 0xe6, 0x133, 0x199, 0x200, 0x266)

def aica_adpcm(data, n):
    """Yamaha AICA 4-bit ADPCM, low nibble first, step starts 0x7f."""
    out = array.array('h')
    sig, q = 0, 0x7f
    for i in range(n):
        b = data[i >> 1] if (i >> 1) < len(data) else 0
        nib = (b >> 4) if (i & 1) else (b & 15)
        t = q * QM[nib]
        x = t // 8 if t >= 0 else -((-t) // 8)
        sig += x
        sig = -32768 if sig < -32768 else 32767 if sig > 32767 else sig
        out.append(sig)
        q = (q * IS[nib & 7]) >> 8
        q = 0x7f if q < 0x7f else 0x6000 if q > 0x6000 else q
    return out

FMT_NAMES = {0: 'pcm16/pcm8?', 1: 'adpcm', 2: 'pcm16', 3: 'adpcm'}

def smpb_layers(d):
    """Return a list of sample layer dicts from an SMPB v2 bank image."""
    if d[:4] != b'SMPB' or struct.unpack_from('<I', d, 4)[0] != 2:
        raise ValueError('not SMPB v2')
    u = lambda o: struct.unpack_from('<I', d, o)[0]
    nprog, ptab = u(0x14), u(0x10)
    res = []
    for k in range(nprog):
        p = u(ptab + 4 * k)
        q = u(p)
        if not q:
            continue
        cnt, a = u(q), u(q + 4)
        for i in range(cnt):
            b = a + i * 0x30
            b0, b1 = d[b], d[b + 1]
            lo, lp, ln = struct.unpack_from('<HHH', d, b + 2)
            if ln == 0:
                continue
            # Manatee copies record bits 7..9 to the AICA slot control.
            # Bits 7..8 select the codec; bit 9 enables looping.
            codec = ((b1 & 1) << 1) | (b0 >> 7)
            res.append(dict(prog=k, layer=i, loop=bool(b1 & 2), fmt=b1, codec=codec,
                            off=((b0 & 0x7f) << 16) | lo, loop_start=lp, n=ln,
                            root=d[b + 0x26], rec=d[b:b + 0x30]))
    return res

def smpb_decode(d, L):
    o, n = L['off'], L['n']
    codec = L['codec']
    size = (2 * n, n, (n + 1) // 2, (n + 1) // 2)[codec]
    pcm = d[o:o + size]
    if len(pcm) != size:
        raise ValueError('truncated SMPB sample')
    if codec == 1:
        return array.array('h', [((c - 256 if c > 127 else c) << 8) for c in pcm])
    if codec == 0:
        a = array.array('h'); a.frombytes(pcm)
        if sys.byteorder == 'big':
            a.byteswap()
        return a
    return aica_adpcm(pcm, n)

def load_bank(name, disc):
    with open(os.path.join(disc, 'SOUND', name.upper() + '.MPB'), 'rb') as f:
        return f.read()
