#!/bin/bash
# Unified Phase 1-6 + Quality Acceptance Suite for Ultimate Alpha 10.0.0
set -euo pipefail
export HOME="${HOME:-/c/Users/Admin}"
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
ZIG="${ZIG:-$HOME/origin-build/zig-x86_64-windows-0.17.0/zig.exe}"
OUT="$ROOT/build/ultimate-host"
mkdir -p "$OUT"
printf '#!/bin/sh\nexec "%s" cc "$@"\n' "$ZIG" > "$OUT/zcc"
chmod 755 "$OUT/zcc"

cd "$ROOT"
echo "=== 1. Existing Quality Suite (--large) ==="
CC="$OUT/zcc" bash tests/quality/run.sh --large

echo "=== 2. i18n Waitlines Check ==="
python tests/waitlines/i18n_check.py

echo "=== 3. Phase 1: Alpha Isolation & Strict Updater ==="
"$ZIG" cc -std=c11 -O2 -Isrc -Ithird_party/cjson tests/ultimate/test_phase1_isolation.c third_party/cjson/cJSON.c -o "$OUT/test_phase1.exe"
"$OUT/test_phase1.exe"

echo "=== 4. Phase 2: Unified 500 MB Dynamic Storage Budget ==="
"$ZIG" cc -std=c11 -O2 -Isrc -Ithird_party/cjson tests/ultimate/test_phase2_budget.c src/core/storage_budget.c third_party/cjson/cJSON.c -o "$OUT/test_phase2.exe"
"$OUT/test_phase2.exe"

echo "=== 5. Phase 3: Smart Streaming & 4-Step Stall Recovery ==="
"$ZIG" cc -std=c11 -O2 -Isrc tests/ultimate/test_phase3_streaming.c src/core/stall_guard.c -o "$OUT/test_phase3.exe"
"$OUT/test_phase3.exe"

echo "=== 6. Phase 4: Probe Pause, Sanitized Stats & Rating ==="
"$ZIG" cc -std=c11 -D_GNU_SOURCE -D_USE_MATH_DEFINES -O2 -DSB_BEST_PURE -Isrc -Ithird_party/cjson tests/ultimate/test_phase4_probe_rating.c src/core/best.c third_party/cjson/cJSON.c -lm -o "$OUT/test_phase4.exe"
"$OUT/test_phase4.exe"

echo "=== 7. Phase 5: Real Silero VAD + Whisper Tiny + Subtitle Filtering ==="
"$ZIG" cc -std=c11 -O2 -Isrc -Ithird_party/cjson tests/ultimate/test_phase5_subtitles.c src/core/sub_smart.c -lm -o "$OUT/test_phase5.exe"
"$OUT/test_phase5.exe"

echo "=== 8. Phase 6: Arabic RTL FriBidi, i18n Keys & Cleanup ==="
"$ZIG" cc -std=c11 -O2 -w -DHAVE_CONFIG_H -Isrc -Ithird_party/cjson -Ithird_party/fribidi/lib -Ithird_party/config/fribidi \
  tests/ultimate/test_phase6_media_ui.c src/core/sub_smart.c third_party/cjson/cJSON.c third_party/fribidi/lib/fribidi*.c \
  -lm -o "$OUT/test_phase6.exe"
"$OUT/test_phase6.exe"

echo "=== 9. Comparative Benchmark ==="
"$ZIG" cc -std=c11 -O2 -Isrc -Ithird_party/cjson tests/ultimate/benchmark_compare.c src/core/sub_smart.c src/core/storage_budget.c src/core/voice_match.c third_party/cjson/cJSON.c -lm -o "$OUT/benchmark_compare.exe"
"$OUT/benchmark_compare.exe"

echo "=== ALL ACCEPTANCE TESTS & BENCHMARKS PASSED ==="
