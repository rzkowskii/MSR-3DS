#!/bin/sh
# Finder starts this file with an arbitrary working directory.
set -eu
here=$(CDPATH='' cd "$(dirname "$0")" && pwd -P)
export PATH="/opt/homebrew/bin:/usr/local/bin:$PATH"
exec /bin/sh "$here/Build MSR.sh" "$@"
