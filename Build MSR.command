#!/bin/bash
# Finder opens this launcher in Terminal. Dropped arguments stay separate from shell code.
set -e
folder=$(cd "$(dirname "$0")" && pwd)
export PATH="/opt/homebrew/bin:/usr/local/bin:$PATH"
printf '\n   MSR-3DS    /    Local disc builder\n\n'
for python in python3 python3.14 python3.13 python3.12 python3.11; do
    if command -v "$python" >/dev/null && "$python" -I -B -c 'import sys; sys.exit(sys.version_info < (3, 11))'; then
        exec "$python" -I -B "$folder/build.py" --pick "$@"
    fi
done
printf 'Install Python 3.11 or newer and open this launcher again. See README.md for setup.\n' >&2
exit 1
