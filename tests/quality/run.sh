#!/usr/bin/env bash
# Run with --large to exercise the rolling queue over 24 GiB of synthetic input.
set -euo pipefail
cd "$(dirname "$0")/../.."
mkdir -p build/quality
flags=(-std=c11 -D_GNU_SOURCE -O2 -UNDEBUG -I./src -I./third_party/cjson)
run_test() {
  local test="$1"; shift
  "${CC:-cc}" "${flags[@]}" "tests/quality/test_$test.c" "$@" -lm -pthread -o "build/quality/$test"
  "build/quality/$test" "$mode"
}
mode="${1:-}"
run_test beta4
run_test quality -DSB_BEST_PURE src/core/best.c third_party/cjson/cJSON.c
run_test voice src/core/voice_match.c
run_test sync third_party/cjson/cJSON.c
run_test read_ahead
