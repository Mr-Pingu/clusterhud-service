#!/bin/sh
# Builds and runs the overlay decision tests (rule 10, host only). Run from anywhere:
#   sh tests/overlay/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT=${TMPDIR:-/tmp}/chs-ovl-tests.$$
mkdir -p "$OUT"
trap 'rm -rf "$OUT"' EXIT
CC=${CC:-cc}
FLAGS="-std=c99 -Wall -Wextra -Werror -DCHS_HOST -Iinclude -Isrc/proto -Isrc/backend -Isrc/svc"
$CC $FLAGS -g -fsanitize=address,undefined -fno-sanitize-recover=undefined \
   -o "$OUT/test_overlay" tests/overlay/test_overlay.c src/svc/overlay.c
"$OUT/test_overlay"
# overlay.c ships to the unit: no division, no floating point (docs/BUILD_RULES.md 2, 3)
if grep -nE '[^/*]/[^/*=]|%|float|double' src/svc/overlay.c | grep -vE '^[0-9]+: *(/\*|\*)' | grep -vE '#include|//' ; then
  echo "overlay: division, modulo or floating point in src/svc/overlay.c"; exit 1
fi
echo "overlay tests: all passed"
