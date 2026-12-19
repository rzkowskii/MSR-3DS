"""Small ctypes bridge to the port's opponent selection code."""
import ctypes as C
import struct
import subprocess
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'scripts'))
import msr_native

LSRC = Path(__file__).resolve().parent.parent / 'proto/source'
BIN = b""
BASE = 0x8c010000


def image(addr, length):
    o = addr - BASE
    d = BIN[o:o + length] if 0 <= o < len(BIN) else b''
    return bytearray(d + bytes(length - len(d)))


def put(buf, off, fmt, *v): struct.pack_into('<' + fmt, buf, off, *v)


def build(workdir, name, sources):
    native = msr_native.library()
    if native:
        return C.CDLL(str(native))
    so = Path(workdir) / (name + '.so')
    flags = ['-O2', '-std=gnu11', '-ffp-contract=off', '-shared', '-fPIC']
    subprocess.run(['cc', *flags, *map(str, sources), '-lm', '-o', str(so)], check=True, timeout=120)
    return C.CDLL(str(so))


class Region(C.Structure):
    _fields_ = [('addr', C.c_uint32), ('len', C.c_uint32), ('p', C.c_void_p)]


class AiMem(C.Structure):
    _fields_ = [('n', C.c_int), ('last', C.c_int), ('faultAddr', C.c_uint32), ('faults', C.c_uint32), ('r', Region * 48),
                ('hint', C.c_uint8 * 256)]
