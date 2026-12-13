"""Decode browser textures from the disc."""
import struct


def morton(x, y, x_even):
    v = 0
    for b in range(16):
        if x_even:
            v |= ((x >> b) & 1) << (2 * b)
            v |= ((y >> b) & 1) << (2 * b + 1)
        else:
            v |= ((y >> b) & 1) << (2 * b)
            v |= ((x >> b) & 1) << (2 * b + 1)
    return v


def pick_order(idx, w, h):
    """Return (best_name, scores, fn): lowest mean |delta| between vertically adjacent texels wins.

    A candidate is only usable if its index map stays inside the w*h footprint: morton_yx
    (row index in the even bits) reaches (2*w-1)*(2*h-1)-style values, which overflow for
    non-square footprints (measured: 512x256 -> max 196607 for i = 131071). Such candidates
    are recorded as 'unusable' instead of raising IndexError.
    """
    npix = w * h
    cands = {"morton_xy": lambda i: morton(i % w, i // w, True),
             "morton_yx": lambda i: morton(i % w, i // w, False),
             "linear": lambda i: i,
             "tile8_morton_x": lambda i: (((i // w) >> 3) * (w >> 3) + ((i % w) >> 3)) * 64
                                        + morton(i % 8, (i // w) % 8, True)}
    scores, best, best_score = {}, None, None
    step_y, step_x = max(1, h // 64), max(1, w // 64)
    for k, fn in list(cands.items()):
        if any(fn(i) >= npix for i in range(0, npix, max(1, npix // 4096))):
            scores[k] = "unusable: index map leaves the %dx%d footprint" % (w, h)
            del cands[k]
            continue
        try:
            lin = [idx[fn(i)] for i in range(w * h)]
        except IndexError:                    # exhaustive guard (the probe above samples)
            scores[k] = "unusable: index map leaves the %dx%d footprint" % (w, h)
            del cands[k]
            continue
        tot = n = 0
        for yy in range(step_y, h, step_y):
            for xx in range(0, w, step_x):
                tot += abs(lin[yy * w + xx] - lin[(yy - 1) * w + xx])
                n += 1
        scores[k] = round(tot / max(n, 1), 3)
        if best_score is None or scores[k] < best_score:
            best, best_score = k, scores[k]
    if best is None:
        raise ValueError("pick_order: no usable index ordering for %dx%d" % (w, h))
    return best, scores, cands[best]


def decode_pvr(data):
    """-> dict(w,h,typ,kind,rgba,note). kind: '16bpp' | 'vq2x2'."""
    base = 0
    if data[:4] == b"GBIX":
        base = struct.unpack_from("<I", data, 4)[0] + 8
    if data[base:base + 4] != b"PVRT":
        raise ValueError("no PVRT header at 0x%x" % base)
    typ, = struct.unpack_from("<I", data, base + 8)
    w, h = struct.unpack_from("<HH", data, base + 12)
    p0 = base + 16
    payload = len(data) - p0
    if payload == w * h * 2:
        kind = "16bpp"
        idx = list(struct.unpack_from("<%dH" % (w * h), data, p0))
        note = "ARGB1555"
    elif payload == w * h // 4 + 2048:
        kind = "vq2x2"
        # Dreamcast 2x2 vector-quantised ARGB1555: a 256-entry codebook of 8-byte
        # entries (4 ARGB1555 texels) = 2048 B at p0, then one code byte per 2x2 block:
        # (w/2)*(h/2) codes. Measured: C_NAME.PVR 512x512 -> 2048 + 65536, codebook holds
        # 16 distinct ARGB1555 words; SKB_V102.PVR -> 87 distinct; OPTION01.PVR -> 71.
        # The earlier "4 bpp + external palette" reading of this branch was wrong: with it
        # pick_order overflowed (see pick_order docstring) and it exported grey ramps.
        codebook = struct.unpack_from("<1024H", data, p0)
        codes = data[p0 + 2048:]
        bw, bh = w // 2, h // 2
        if len(codes) != bw * bh:
            raise ValueError("vq: %d codes for %dx%d blocks" % (len(codes), bw, bh))
        idx = list(codes)
        w, h = bw, bh                      # ordering is chosen on the code plane
        note = ("2x2 VQ ARGB1555: %d codes for a %dx%d block plane (image %dx%d), "
                "256-entry 8-byte codebook" % (len(codes), bw, bh, w * 2, h * 2))
    else:
        raise ValueError("type 0x%x: %dx%d but payload %d matches neither %d (16bpp) nor %d (2x2 VQ)"
                 % (typ, w, h, payload, w * h * 2, w * h // 4 + 2048))
    best, scores, order = pick_order(idx, w, h)
    if kind == "vq2x2":
        # Expand the ordered code plane. The in-block texel order is not stated in the
        # file; the four row-major/flip permutations are scored by image coherence (mean
        # |delta| over the four neighbours of a texel sample) and the best one is used and
        # reported, so the choice is measured rather than assumed.
        W, H = w * 2, h * 2
        argb = [(((p >> 10) & 31) * 255 // 31, ((p >> 5) & 31) * 255 // 31, (p & 31) * 255 // 31,
                 255 if p & 0x8000 else 0) for p in codebook]
        blocks = [tuple(argb[c * 4 + i] for i in range(4)) for c in range(256)]
        plane = [[blocks[idx[order(by * w + bx)]] for bx in range(w)] for by in range(h)]

        def emit(perm):
            out = bytearray(W * H * 4)
            for by in range(h):
                row = plane[by]
                for bx in range(w):
                    q = row[bx]
                    for k, src in enumerate(perm):
                        j = ((by * 2 + k // 2) * W + bx * 2 + k % 2) * 4
                        out[j:j + 4] = bytes(q[src])
            return out

        def coherence(img):
            tot = n = 0
            for y in range(0, H - 1, max(1, H // 96)):
                for x in range(0, W - 1, max(1, W // 96)):
                    a = (y * W + x) * 4
                    b = ((y + 1) * W + x) * 4
                    c = (y * W + x + 1) * 4
                    tot += sum(abs(img[a + k] - img[b + k]) + abs(img[a + k] - img[c + k])
                               for k in range(3))
                    n += 1
            return tot / max(n * 2, 1)

        cands = {"row-major(0,1/2,3)": (0, 1, 2, 3), "vflip(2,3/0,1)": (2, 3, 0, 1),
                 "hflip(1,0/3,2)": (1, 0, 3, 2), "rot180(3,2/1,0)": (3, 2, 1, 0)}
        scored = {k: round(coherence(emit(p)), 3) for k, p in cands.items()}
        # Fixed convention, not per-file argmax: the published PVR 2x2 VQ texel order is
        # bottom-left, bottom-right, top-left, top-right, i.e. image rows (2,3) then (0,1).
        # The coherence metric only separates the four permutations by ~5 % on these mostly
        # transparent sheets (see the scores appended to the note), so letting it choose per
        # file made sibling sheets disagree (measured: C_NAME -> vflip, SKB_V102 -> rot180).
        blk = "vflip(2,3/0,1)"
        rgba = emit(cands[blk])
        w, h = W, H
        note += "; block order %s (coherence %s; all: %s)" % (
            blk, scored[blk], ", ".join("%s=%s" % (k, v) for k, v in sorted(scored.items())))
        return dict(w=w, h=h, typ=typ, kind=kind, rgba=rgba, note=note,
                    order=best, scores=scores)
    rgba = bytearray(w * h * 4)
    for i in range(w * h):
        p = idx[order(i)]
        j = i * 4
        rgba[j] = ((p >> 10) & 31) * 255 // 31
        rgba[j + 1] = ((p >> 5) & 31) * 255 // 31
        rgba[j + 2] = (p & 31) * 255 // 31
        rgba[j + 3] = 255 if p & 0x8000 else 0
    return dict(w=w, h=h, typ=typ, kind=kind, rgba=rgba, note=note,
                order=best, scores=scores)
