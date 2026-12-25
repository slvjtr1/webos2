#!/bin/bash
# tests/extaud/run.sh: unit tests for cross-source audio sync math, drift analysis, chapters & servo
cd "$(dirname "$0")/../.." || exit 1
CC="${CC:-cc}"
T=$(mktemp -d)
$CC -std=c11 -O2 -Wall -Wextra -Isrc tests/extaud/test_sync.c src/core/extaud_sync.c -lm -o "$T/t" && "$T/t"
r=$?
rm -rf "$T"
exit $r
