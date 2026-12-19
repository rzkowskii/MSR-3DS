"""Compile and load the texture converter locally. No network or binary cache."""
import ctypes as C
from functools import lru_cache
from pathlib import Path
import subprocess
import tempfile
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import msr_native


@lru_cache(maxsize=1)
def library():
    with tempfile.TemporaryDirectory(prefix="pixels-") as temp:
        path = msr_native.library()
        if path is None:
            path = Path(temp) / "tiles.so"
            subprocess.run(["cc", "-std=c11", "-O3", "-ffp-contract=off", "-shared", "-fPIC",
                            str(Path(__file__).with_suffix(".c")), "-o", str(path)], check=True, timeout=120)
        lib = C.CDLL(str(path))
        lib.unpack_area.argtypes = [C.c_void_p, C.c_char_p, C.c_size_t] + [C.c_uint] * 5
        lib.pack_pica.argtypes = [C.c_void_p, C.c_char_p] + [C.c_uint] * 4
        lib.backdrop.argtypes = [C.c_void_p, C.c_size_t, C.c_char_p, C.c_size_t, C.c_uint]
        lib.backdrop.restype = C.c_int
        lib.unpack_area.restype = lib.pack_pica.restype = C.c_int
        return lib


def unpack(raw, w, h, storage, colour, mip):
    if not (0 < w <= 1024 and 0 < h <= 1024):
        raise ValueError("unsupported texture dimensions")
    out = bytearray(w * h * 4)
    dst = (C.c_ubyte * len(out)).from_buffer(out)
    if library().unpack_area(dst, bytes(raw), len(raw), w, h, storage, colour, mip):
        raise ValueError("invalid area texture")
    return out


def pack(rgba, w, h, fmt, premultiply):
    if not (0 < w <= 4096 and 0 < h <= 4096 and len(rgba) == w * h * 4):
        raise ValueError("invalid texture dimensions")
    out = C.create_string_buffer(w * h * (4 if fmt == 0 else 2))
    if library().pack_pica(out, bytes(rgba), w, h, fmt, int(premultiply)):
        raise ValueError("invalid PICA texture")
    return out.raw


def backdrop(pages, width):
    if width not in (320, 400) or len(pages) != 5 * 256 * 256 * 2:
        raise ValueError("invalid background dimensions")
    out = C.create_string_buffer(512 * 256 * 2)
    if library().backdrop(out, len(out), pages, len(pages), width):
        raise ValueError("invalid background data")
    return out.raw
