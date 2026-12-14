#!/bin/bash
# Builds libsbasr (Silero VAD + Whisper Tiny q5_1 C ABI wrapper, all C++ symbols hidden)
#   tools/build-asr.sh host   -> build/ultimate-host/libsbasr.dll   (Windows x86_64 host tests)
#   tools/build-asr.sh webos  -> build/ultimate-webos/libsbasr.so   (LG webOS ARMv7 softfp, glibc 2.17)
set -euo pipefail
export HOME="${HOME:-/c/Users/Admin}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
ORIGIN_BUILD="${ORIGIN_BUILD:-$HOME/origin-build}"
ZIG="${ZIG:-$ORIGIN_BUILD/zig-x86_64-windows-0.17.0/zig.exe}"
SDK="${SDK:-$ORIGIN_BUILD/sdk/arm-webos-linux-gnueabi_sdk-buildroot/arm-webos-linux-gnueabi/sysroot}"
WCPP="${WCPP:-$ORIGIN_BUILD/asr/whisper.cpp}"
TARGET="${1:-webos}"

if [ ! -f "$WCPP/include/whisper.h" ]; then
  echo "missing whisper.cpp at $WCPP" >&2
  exit 1
fi

case "$TARGET" in
  host)
    B="$ROOT/build/ultimate-host"
    CC="$ZIG cc"
    CXX="$ZIG c++"
    CFLAGS_EXTRA="-O2 -DSB_HOST_TEST=1"
    ARCH_SRCS="$WCPP/ggml/src/ggml-cpu/arch/x86/quants.c $WCPP/ggml/src/ggml-cpu/arch/x86/repack.cpp $WCPP/ggml/src/ggml-cpu/arch/x86/cpu-feats.cpp"
    OUT="$B/libsbasr.dll"
    ;;
  webos)
    B="$ROOT/build/ultimate-webos"
    CC="$ZIG cc -target arm-linux-gnueabi.2.17 -mcpu=cortex_a9-neon -mfloat-abi=softfp"
    CXX="$ZIG c++ -target arm-linux-gnueabi.2.17 -mcpu=cortex_a9-neon -mfloat-abi=softfp"
    CFLAGS_EXTRA="-Os -fPIC -ffunction-sections -fdata-sections -idirafter $SDK/usr/include -ffile-prefix-map=$WCPP=/wcpp -ffile-prefix-map=$HOME=/src -ffile-prefix-map=$ROOT=/app"
    ARCH_SRCS="$WCPP/ggml/src/ggml-cpu/arch/arm/quants.c $WCPP/ggml/src/ggml-cpu/arch/arm/repack.cpp $WCPP/ggml/src/ggml-cpu/arch/arm/cpu-feats.cpp"
    OUT="$B/libsbasr.so"
    ;;
  *)
    echo "unknown target $TARGET" >&2
    exit 1
    ;;
esac

OBJ="$B/asr-obj"
mkdir -p "$B" "$OBJ/gen"
cat > "$OBJ/gen/ggml-version.h" <<'EOF'
#pragma once
#define GGML_VERSION "1.2.0"
#define GGML_COMMIT  "c3319ca"
#define GGML_VERSION_MAJOR (1)
#define GGML_VERSION_MINOR (2)
#define GGML_VERSION_PATCH (0)
EOF

DEFS='-DWHISPER_VERSION="1.8.3" -DWHISPER_COMMIT="c3319ca" -DGGML_USE_CPU=1 -DGGML_SCHED_MAX_COPIES=4 -D_USE_MATH_DEFINES -D_GNU_SOURCE -DNDEBUG'
INCS="-I$OBJ/gen -I$ROOT/src -I$WCPP/include -I$WCPP/src -I$WCPP/ggml/include -I$WCPP/ggml/src -I$WCPP/ggml/src/ggml-cpu"

C_SRCS=(
  "$WCPP/ggml/src/ggml.c"
  "$WCPP/ggml/src/ggml-alloc.c"
  "$WCPP/ggml/src/ggml-quants.c"
  "$WCPP/ggml/src/ggml-cpu/ggml-cpu.c"
  "$WCPP/ggml/src/ggml-cpu/quants.c"
)

CXX_SRCS=(
  "$WCPP/ggml/src/ggml.cpp"
  "$WCPP/ggml/src/ggml-backend.cpp"
  "$WCPP/ggml/src/ggml-backend-dl.cpp"
  "$WCPP/ggml/src/ggml-backend-meta.cpp"
  "$WCPP/ggml/src/ggml-backend-reg.cpp"
  "$WCPP/ggml/src/ggml-opt.cpp"
  "$WCPP/ggml/src/ggml-threading.cpp"
  "$WCPP/ggml/src/gguf.cpp"
  "$WCPP/ggml/src/ggml-cpu/ggml-cpu.cpp"
  "$WCPP/ggml/src/ggml-cpu/binary-ops.cpp"
  "$WCPP/ggml/src/ggml-cpu/hbm.cpp"
  "$WCPP/ggml/src/ggml-cpu/ops.cpp"
  "$WCPP/ggml/src/ggml-cpu/repack.cpp"
  "$WCPP/ggml/src/ggml-cpu/traits.cpp"
  "$WCPP/ggml/src/ggml-cpu/unary-ops.cpp"
  "$WCPP/ggml/src/ggml-cpu/vec.cpp"
  "$WCPP/ggml/src/ggml-cpu/tiled/tiled.cpp"
  "$WCPP/ggml/src/ggml-cpu/tiled/tiled-kernel.cpp"
  "$WCPP/src/aneforge/whisper-aneforge.cpp"
  "$WCPP/src/whisper.cpp"
  "$ROOT/tools/asr/sbasr.cpp"
)

for s in $ARCH_SRCS; do
  case "$s" in
    *.c) C_SRCS+=("$s") ;;
    *.cpp) CXX_SRCS+=("$s") ;;
  esac
done

OBJS=()
echo "== libsbasr ($TARGET): compiling C sources"
for f in "${C_SRCS[@]}"; do
  name="$(echo "$f" | sed 's/[^a-zA-Z0-9_]/_/g').o"
  o="$OBJ/$name"
  if [ ! -f "$o" ] || [ "$f" -nt "$o" ]; then
    $CC -std=c11 -w $CFLAGS_EXTRA $DEFS $INCS -c "$f" -o "$o"
  fi
  OBJS+=("$o")
done

echo "== libsbasr ($TARGET): compiling C++ sources"
for f in "${CXX_SRCS[@]}"; do
  name="$(echo "$f" | sed 's/[^a-zA-Z0-9_]/_/g').o"
  o="$OBJ/$name"
  if [ ! -f "$o" ] || [ "$f" -nt "$o" ]; then
    $CXX -std=c++17 -w -fvisibility=hidden -fvisibility-inlines-hidden $CFLAGS_EXTRA $DEFS $INCS -c "$f" -o "$o"
  fi
  OBJS+=("$o")
done

if [ "$TARGET" = host ]; then
  $CXX -shared "${OBJS[@]}" -lm -o "$OUT"
else
  echo '{ global: sba_get; local: *; };' > "$OBJ/exports.map"
  $CXX -shared $CFLAGS_EXTRA "${OBJS[@]}" "$SDK/lib/libgcc_s.so.1" \
    -Wl,--gc-sections -Wl,-T,"$ROOT/tools/webos-relocs.ld" \
    -Wl,--version-script="$OBJ/exports.map" -Wl,--strip-all \
    -Wl,-soname,libsbasr.so -ldl -lpthread -lm -o "$OUT"
  python3 "$ROOT/tools/relocs-check.py" "$OUT" 2>/dev/null || python "$ROOT/tools/relocs-check.py" "$OUT"
fi

mkdir -p "$ROOT/third_party/licenses"
cp "$WCPP/LICENSE" "$ROOT/third_party/licenses/whisper.cpp-LICENSE.txt"
cat > "$ROOT/third_party/licenses/silero-vad-LICENSE.txt" <<'EOF'
MIT License

Copyright (c) 2020-present Silero Team

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
EOF

ls -l "$OUT" | awk '{printf "%s  %.2f MB\n", $NF, $5/1048576}'
