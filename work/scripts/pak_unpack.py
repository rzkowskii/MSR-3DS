#!/usr/bin/env python3
"""Decode MSR ``Pak\x1b`` streams for the owner-supplied asset pipeline.

The format is the game's byte-oriented LZ stream: big-endian 32-bit flag words,
30 flags per word, followed by either literals or 16-bit length/distance pairs.
This tool writes only to the explicitly requested output directory.
"""
import os
import sys


def unpak(data):
    if data[:4] != b"Pak\x1b":
        raise ValueError("no Pak magic")
    size = int.from_bytes(data[4:7], "little")
    pos = 8
    flags = nflag = remaining = shift = mask = dist = 0
    out = bytearray()
    while len(out) < size:
        if remaining == 0 and nflag == 0:
            if pos + 4 > len(data):
                raise ValueError("out of input reading flags at out=%d" % len(out))
            flags = int.from_bytes(data[pos:pos + 4], "big")
            pos += 4
            k = flags & 3
            shift, mask = 14 - k, 0x3FFF >> k
        if flags & 0x80000000:
            if remaining == 0:
                if pos + 2 > len(data):
                    raise ValueError("out of input reading match at out=%d" % len(out))
                word = int.from_bytes(data[pos:pos + 2], "big")
                pos += 2
                remaining = (word >> shift) + 3
                dist = (word & mask) + 1
            source = len(out) - dist
            if source < 0:
                raise ValueError("match before start (dist %d at out=%d)" % (dist, len(out)))
            out.append(out[source])
            remaining -= 1
        else:
            if pos >= len(data):
                raise ValueError("out of input reading literal at out=%d" % len(out))
            out.append(data[pos])
            pos += 1
        if remaining == 0:
            nflag += 1
            flags = (flags << 1) & 0xffffffff
            if nflag == 30:
                nflag = 0
    return bytes(out)


def main(argv):
    if len(argv) < 3 or argv[0] != "--out":
        raise SystemExit("usage: pak_unpack.py --out DIR FILE [FILE ...]")
    outdir, paths = argv[1], argv[2:]
    os.makedirs(outdir, exist_ok=True)
    for path in paths:
        decoded = unpak(open(path, "rb").read())
        dest = os.path.join(outdir, os.path.basename(path) + ".unpak")
        with open(dest, "wb") as f:
            f.write(decoded)
        print("ok %s -> %s (%d bytes)" % (path, dest, len(decoded)))
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
