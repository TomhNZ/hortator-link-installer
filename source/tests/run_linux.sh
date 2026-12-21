#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# The host tests on Linux: upstream's scripts call cc as on macOS (clang). Needs clang and rsync.
#   tests/run_linux.sh
set -e
cd "$(dirname "$0")/.."
command -v clang >/dev/null || { echo "run_linux.sh: no clang"; exit 1; }
command -v rsync >/dev/null || { echo "run_linux.sh: no rsync"; exit 1; }
S="${TMPDIR:-/tmp}/hortator-cc"
mkdir -p "$S"
ln -sf "$(command -v clang)" "$S/cc"
PATH="$S:$PATH" exec sh tests/run_tests.sh "$@"
