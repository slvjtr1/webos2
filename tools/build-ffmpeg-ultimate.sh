#!/bin/bash
# Builds Ultimate Alpha libsbdts.so (adds LGPL audio decoders AAC/AC3/EAC3/Opus/Vorbis/FLAC/MP3 + sbd_aud_get)
# Isolated into $FFMPEG_WORK/{build,prefix}-webos-ult and build/ultimate-webos/libsbdts.so; Beta 4 prefix-webos-prev is untouched.
set -euo pipefail
export HOME="${HOME:-/c/Users/Admin}"
export PATH="$PATH:$HOME/AppData/Local/Microsoft/WinGet/Links"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
ORIGIN_BUILD="${ORIGIN_BUILD:-$HOME/origin-build}"
TARGET="${1:-webos}"
W="${FFMPEG_WORK:-$ORIGIN_BUILD/ffmpeg}"; mkdir -p "$W"
ZIG="${ZIG:-$ORIGIN_BUILD/zig-x86_64-windows-0.17.0/zig.exe}"
SDK="${SDK:-$ORIGIN_BUILD/sdk/arm-webos-linux-gnueabi_sdk-buildroot/arm-webos-linux-gnueabi/sysroot}"
if command -v cygpath >/dev/null 2>&1; then
  ROOT="$(cygpath -m "$ROOT")"
  ORIGIN_BUILD="$(cygpath -m "$ORIGIN_BUILD")"
  W="$(cygpath -m "$W")"
  ZIG="$(cygpath -m "$ZIG")"
  SDK="$(cygpath -m "$SDK")"
fi
VERSION=7.1.1
SHA256=733984395e0dbbe5c046abda2dc49a5544e7e0e1e2366bba849222ae9e3a03b1
TARBALL="$ORIGIN_BUILD/src/ffmpeg-$VERSION.tar.xz"
[ -f "$TARBALL" ] || { echo "missing $TARBALL" >&2; exit 1; }
SRC="$W/ffmpeg-$VERSION"
[ -f "$SRC/configure" ] || tar -xJf "$TARBALL" -C "$W"

COMPONENTS="--disable-everything --enable-decoder=dca,truehd,mlp,aac,ac3,eac3,opus,vorbis,flac,mp3float,mp2float,pcm_s16le,h264,hevc,pgssub,dvdsub,dvbsub \
  --enable-encoder=ac3 --enable-demuxer=matroska,mov --enable-muxer=mpegts,adts \
  --enable-parser=dca,h264,hevc,ac3,aac,mlp,opus,vorbis,flac,mpegaudio --enable-bsf=h264_mp4toannexb,hevc_mp4toannexb,dca_core"
COMMON="--disable-autodetect --enable-zlib --disable-shared --enable-static --enable-pic --disable-programs --disable-doc --disable-debug \
  --disable-network --disable-avdevice --disable-avfilter --disable-swscale --disable-postproc --enable-avcodec --enable-avformat \
  --enable-avutil --enable-swresample --disable-iconv"

case "$TARGET" in
  webos)
    ZT="-target arm-linux-gnueabi.${GLIBC:-2.17} -mcpu=cortex_a9-neon -mfloat-abi=softfp"
    SDK_WIN="$SDK"
    TC="$W/tc-webos-ult"; mkdir -p "$TC"
    printf '#!/bin/sh\nfor a in "$@"; do shift; [ "$a" = -lz ] && a="%s/usr/lib/libz.so"; set -- "$@" "$a"; done\nexec "%s" cc %s "$@"\n' "$SDK_WIN" "$ZIG" "$ZT" > "$TC/cc"
    printf '#!/bin/sh\nexec "%s" cc "$@"\n' "$ZIG" > "$TC/hostcc"
    printf '#!/bin/sh\nexec "%s" ar "$@"\n' "$ZIG" > "$TC/ar"
    printf '#!/bin/sh\nexec "%s" ranlib "$@"\n' "$ZIG" > "$TC/ranlib"
    chmod 755 "$TC/cc" "$TC/hostcc" "$TC/ar" "$TC/ranlib"
    ARCH="--enable-cross-compile --arch=arm --target-os=linux --cc=$TC/cc --host-cc=$TC/hostcc --ar=$TC/ar --ranlib=$TC/ranlib --nm=nm"
    XC="-O2 -ffunction-sections -fdata-sections -idirafter $SDK_WIN/usr/include -ffile-prefix-map=$W=/ffmpeg -ffile-prefix-map=$HOME=/src"
    XL="-L$SDK_WIN/usr/lib"
    OUT="$ROOT/build/ultimate-webos/libsbdts.so"
    ;;
  *)
    echo "unknown target $TARGET" >&2
    exit 1
    ;;
esac

CONF="$COMMON $COMPONENTS $ARCH"
B="$W/build-$TARGET-ult"; P="$W/prefix-$TARGET-ult"; mkdir -p "$B"
PSUM="$(sha256sum "$ROOT/tools/dts/ffmpeg-hevc-ps-order.patch" | cut -c1-12)"
if [ ! -f "$P/lib/libavformat.a" ] || [ "$(cat "$B/.conf" 2>/dev/null || true)" != "$CONF $XC $PSUM" ]; then
  echo "== FFmpeg $VERSION ($TARGET-ult)"
  if [ ! -f "$B/Makefile" ]; then
    (cd "$B" && "$SRC/configure" --prefix="$P" $CONF --extra-cflags="$XC" --extra-ldflags="$XL" >/dev/null \
      && sed -i 's/#define HAVE_SYSCTL 1/#define HAVE_SYSCTL 0/' config.h \
      && sed -i 's#/c/\([A-Za-z]\)/#\U\1:/#g' Makefile ffbuild/config.mak)
  fi
  (cd "$B" && make -j"${FFMPEG_JOBS:-4}" >/dev/null)
  mkdir -p "$P/lib"
  cp "$B/libavformat/libavformat.a" "$B/libavcodec/libavcodec.a" "$B/libswresample/libswresample.a" "$B/libavutil/libavutil.a" "$P/lib/"
  echo "$CONF $XC $PSUM" > "$B/.conf"
fi

L="$ROOT/third_party/licenses"; mkdir -p "$L"
cp "$SRC/COPYING.LGPLv2.1" "$L/ffmpeg-LGPL-2.1.txt"

RT=armv7-unknown-linux-gnueabi
DV="$ORIGIN_BUILD/dovi"
DOVI="$DV/target/$RT/release/libsbdovi.a"
if [ ! -f "$DOVI" ]; then
  RUSTFLAGS="--remap-path-prefix=$HOME=/src --remap-path-prefix=$ROOT=/app" \
    cargo build --manifest-path "$ROOT/tools/dovi/Cargo.toml" --locked --release --target "$RT" --target-dir "$DV/target"
fi

mkdir -p "$(dirname "$OUT")"
LIBS="$P/lib/libavformat.a $P/lib/libavcodec.a $P/lib/libswresample.a $P/lib/libavutil.a $DOVI"
echo "{ global: sbd_get; sbd_prev_get; sbd_sub_get; sbd_aud_get; local: *; };" > "$TC/exports.map"
"$TC/cc" -std=c11 -O2 -fPIC -shared -fvisibility=hidden -D_GNU_SOURCE \
  -DSBD_PREVIEW -DSBD_SUBS -DSBD_AUD \
  -I"$B" -I"$SRC" -I"$ROOT/src" \
  -ffile-prefix-map="$W"=/ffmpeg -ffile-prefix-map="$HOME"=/src -ffile-prefix-map="$ROOT"=/app \
  "$ROOT/tools/dts/sbdts.c" $LIBS "$SDK/usr/lib/libz.so" "$SDK/lib/libgcc_s.so.1" \
  -Wl,--gc-sections -Wl,-T,"$ROOT/tools/webos-relocs.ld" \
  -Wl,--version-script="$TC/exports.map" -Wl,--strip-all \
  -Wl,-soname,libsbdts.so -lpthread -lm -o "$OUT"
PY="python3"; command -v python >/dev/null 2>&1 && python -c "import sys" 2>/dev/null && PY="python"
"$PY" "$ROOT/tools/relocs-check.py" "$OUT"
ls -l "$OUT" | awk '{printf "%s  %.2f MB\n", $NF, $5/1048576}'
