"""Locate and validate the small, local CPU converters used by the packer."""
import hashlib
import platform
import sys
from functools import lru_cache
from pathlib import Path

BIN = Path(__file__).resolve().parents[2] / 'bin'
LIBRARIES = {'macos': 'convert-macos.dylib', 'windows': 'convert-windows.dll',
             'linux-x64': 'convert-linux-x64.so', 'linux-arm64': 'convert-linux-arm64.so'}


def host():
    arch = platform.machine().lower()
    arm = arch in ('arm64', 'aarch64')
    x64 = arch in ('x86_64', 'amd64')
    if sys.maxsize < (1 << 32):
        return None
    if sys.platform == 'darwin' and (x64 or arm):
        return 'macos'
    if sys.platform == 'win32' and x64:
        return 'windows'
    if sys.platform == 'linux' and (x64 or arm):
        return 'linux-arm64' if arm else 'linux-x64'
    return None


def verify(name):
    path = BIN / name
    expected = {file: sha for sha, file in (row.split() for row in
                (BIN / 'SHA256SUMS').read_text(encoding='ascii').splitlines())}
    if not path.is_file() or hashlib.sha256(path.read_bytes()).hexdigest() != expected.get(name):
        raise ValueError(f'Invalid engine file {name}. Extract a fresh copy of MSR-3DS.')
    return path


@lru_cache(maxsize=1)
def library():
    target = host()
    return verify(LIBRARIES[target]) if target else None
