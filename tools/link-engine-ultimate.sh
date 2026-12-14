#!/bin/bash
set -euo pipefail
export HOME="${HOME:-/c/Users/Admin}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
ORIGIN_BUILD="${ORIGIN_BUILD:-$HOME/origin-build}"
PY="python3"; command -v python >/dev/null 2>&1 && python -c "import sys; assert sys.version_info[0]>=3" 2>/dev/null && PY="python"
ZIG="${ZIG:-$ORIGIN_BUILD/zig-x86_64-windows-0.17.0/zig.exe}"
W="${ENGINE_WORK:-$ORIGIN_BUILD/engine}"
B="$W/build-webos"
LT="$B/_deps/nuvio_libtorrent-build/libtorrent-rasterbar.a"
OUT="$ROOT/build/ultimate-webos/libsbengine.so"
OBJ="$ROOT/build/ultimate-webos/eng-obj"
mkdir -p "$(dirname "$OUT")" "$OBJ"
echo '{ global: sbe_get; local: *; };' > "$OBJ/exports.map"
FL="-ffunction-sections -fdata-sections -fvisibility=hidden -fvisibility-inlines-hidden -D_LARGEFILE64_SOURCE -D_LARGEFILE_SOURCE -D_FILE_OFFSET_BITS=64 -ffile-prefix-map=$W=/engine -ffile-prefix-map=$HOME=/src -ffile-prefix-map=$ROOT=/app"
"$ZIG" c++ -target arm-linux-gnueabi.2.17 -mcpu=cortex_a9-neon -mfloat-abi=softfp -std=c++20 -Os -fPIC $FL -shared \
  -I"$W/src/include" -I"$ROOT/src" "$ROOT/tools/engine/sbengine.cpp" "$B/libnuvio_engine.a" "$LT" \
  -Wl,--gc-sections -Wl,-T,"$ROOT/tools/webos-relocs.ld" \
  -Wl,--version-script="$OBJ/exports.map" -Wl,--strip-all -Wl,-soname,libsbengine.so -lpthread -o "$OUT"
"$PY" "$ROOT/tools/relocs-check.py" "$OUT"
ls -l "$OUT" | awk '{printf "%s  %.2f MB\n", $NF, $5/1048576}'
