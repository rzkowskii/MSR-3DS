#!/bin/sh
# Double-click entry point on Linux. Finder calls the same script.
set -eu
here=$(CDPATH='' cd "$(dirname "$0")" && pwd -P)
os=$(uname -s)

works() {
    "$1" -I -B -c 'import ctypes, ssl, sys; sys.exit(sys.version_info < (3, 11) or sys.maxsize < 2**32)' 2>/dev/null
}

for python in python3 python3.15 python3.14 python3.13 python3.12 python3.11; do
    path=$(command -v "$python") || continue
    # Calling Apple's stub on a clean Mac can open the developer tools installer.
    if [ "$os" = Darwin ] && [ "$path" = /usr/bin/python3 ] && ! /usr/bin/xcode-select -p >/dev/null 2>&1; then
        continue
    fi
    if works "$path"; then
        exec "$path" -I -B -X utf8 "$here/build.py" --gui "$@"
    fi
done

. "$here/builder/runtime.sh"
prepare_runtime
exec "$runtime/bin/python3" -I -B -X utf8 "$here/build.py" --gui "$@"
