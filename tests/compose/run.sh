#!/bin/sh
# Builds and runs the composite tests (compose.c, host only). Run from anywhere:
#   sh tests/compose/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT=${TMPDIR:-/tmp}/chs-comp-tests.$$
mkdir -p "$OUT"
trap 'rm -rf "$OUT"' EXIT
CC=${CC:-cc}
FLAGS="-std=c99 -Wall -Wextra -Werror -DCHS_HOST -Iinclude -Isrc/proto -Isrc/backend -Isrc/svc"
$CC $FLAGS -g -fsanitize=address,undefined -fno-sanitize-recover=undefined \
   -o "$OUT/test_compose" tests/compose/test_compose.c src/svc/compose.c
"$OUT/test_compose"
# compose.c ships to the unit: no division, no floating point (docs/BUILD_RULES.md 2, 3)
if grep -nE '[^/*]/[^/*=]|%|float|double' src/svc/compose.c | grep -vE '^[0-9]+: *(/\*|\*)' | grep -vE '#include|//' ; then
  echo "compose: division, modulo or floating point in src/svc/compose.c"; exit 1
fi
echo "compose tests: all passed"
