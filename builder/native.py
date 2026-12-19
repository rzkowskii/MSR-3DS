"""Build the optional disc converters from this checkout. No disc required."""
import argparse
from pathlib import Path
import shlex
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'work/scripts'))
import msr_native

SOURCE = 'work/port/3ds/proto/source/'
UNITS = ['builder/city_coverage.c', 'work/scripts/tiles.c', 'builder/host_collision.c']
UNITS += [SOURCE + name + '.c' for name in ('vehicle_groundprobe', 'aimem', 'ai_roster', 'gate')]


def compile_library(destination, compiler, target):
    flags = ['-std=gnu11', '-O2', '-ffp-contract=off', '-fno-ident', '-Wall', '-Wextra']
    filename = msr_native.LIBRARIES[target]
    if target == 'macos':
        flags += ['-arch', 'arm64', '-arch', 'x86_64', '-mmacosx-version-min=11.0',
                  '-dynamiclib', '-Wl,-install_name,@rpath/' + filename]
    elif target == 'windows':
        # MinGW otherwise derives the preferred base from the full output path.
        # Keep the existing base and allow the loader to relocate the DLL at runtime.
        flags += ['-shared', '-static-libgcc', '-Wl,--export-all-symbols,--no-insert-timestamp',
                  '-Wl,--image-base,0x3bd1c0000,--dynamicbase', '-s']
    else:
        flags += ['-shared', '-fPIC', '-Wl,-z,noexecstack', '-s']
    output = destination.resolve() / filename
    output.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run([*compiler, *flags, *UNITS, '-lm', '-o', str(output)], cwd=ROOT, check=True, timeout=300)
    if target == 'macos':
        subprocess.run(['strip', '-x', str(output)], check=True, timeout=30)
        subprocess.run(['codesign', '-s', '-', '--force', '--timestamp=none', str(output)],
                       check=True, timeout=30)
    print(output.name)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cc', default='cc', help='compiler and optional target flags')
    parser.add_argument('--target', choices=msr_native.LIBRARIES, default=msr_native.host())
    parser.add_argument('--out', type=Path, default=ROOT / 'bin')
    args = parser.parse_args()
    if not args.target:
        parser.error('Specify the target platform')
    compile_library(args.out, shlex.split(args.cc), args.target)
