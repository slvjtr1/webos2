#!/bin/bash
# Builds Ultimate Alpha 10.0.0 (tv.stremioorigin.ultimate) completely isolated in build/ultimate-<target>.
# Original build/webos and pkg/appinfo.json remain untouched.
set -euo pipefail
export HOME="${HOME:-/c/Users/Admin}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
ORIGIN_BUILD="${ORIGIN_BUILD:-$HOME/origin-build}"
TARGET="${1:-webos}"; shift || true
CLEAN_TP=0
for a in "$@"; do case "$a" in --clean-tp) CLEAN_TP=1;; esac; done

PY="python3"; command -v python >/dev/null 2>&1 && python -c "import sys; assert sys.version_info[0]>=3" 2>/dev/null && PY="python"
B="$ROOT/build/ultimate-$TARGET"; TP="$ROOT/third_party"; mkdir -p "$B/tp" "$B/obj"
ZIG="${ZIG:-$ORIGIN_BUILD/zig-x86_64-windows-0.17.0/zig.exe}"
SDK="${SDK:-$ORIGIN_BUILD/sdk/arm-webos-linux-gnueabi_sdk-buildroot/arm-webos-linux-gnueabi/sysroot}"

case "$TARGET" in
  webos)
    CC="$ZIG cc -target arm-linux-gnueabi.2.12 -mcpu=cortex_a9 -mfloat-abi=softfp"
    WEBPCC="$ZIG cc -target arm-linux-gnueabi.2.12 -mcpu=cortex_a9-neon -mfloat-abi=softfp"
    CXX="$ZIG c++ -target arm-linux-gnueabi.2.12 -mcpu=cortex_a9 -mfloat-abi=softfp"
    AR="$ZIG ar"
    TFLAGS="-DSB_WEBOS=1 -DSB_ULTIMATE=1 -D_FILE_OFFSET_BITS=64 -idirafter $SDK/usr/include -ffile-prefix-map=$HOME=/src -ffile-prefix-map=$ROOT=/app"
    LIBS="$SDK/usr/lib/libSDL2.so $SDK/usr/lib/libGLESv2.so $SDK/usr/lib/libz.so -ldl -lpthread -lm"
    PLAT=webos ;;
  *) echo "unknown target $TARGET"; exit 1;;
esac

OPT="-O2 -fno-strict-aliasing -ffunction-sections -fdata-sections"
APPID="tv.stremioorigin.ultimate"
CFLAGS="$OPT -std=c11 -D_GNU_SOURCE -DSB_APP_ID=\"$APPID\" -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers $TFLAGS -I$ROOT/src -I$TP/freetype/include -I$TP/harfbuzz/src -I$TP/fribidi/lib -I$TP/config/fribidi -I$TP/cjson -I$TP/stb -I$TP/qrcodegen -I$TP/webp -I$TP/crypto -I$TP/libass"

KEYS="${KEYS:-$ORIGIN_BUILD/keys.env}"
"$PY" - "$KEYS" "$B/sbkeys.h" "$TARGET" <<'PY'
import os, sys, hashlib, hmac
src, out = sys.argv[1], sys.argv[2]; kv = {}
if os.path.isfile(src):
    for ln in open(src):
        ln = ln.strip()
        if ln and not ln.startswith('#') and '=' in ln:
            k, v = ln.split('=', 1); kv[k.strip()] = v.strip().strip('"\'')
def arr(name):
    v = kv.get(name, '').encode(); pad = hashlib.sha256(b'sb:' + name.encode()).digest()
    return 'static const unsigned char SBK_%s[] = { %s0 }, SBK_%s_PAD[32] = { %s };\n#define SBK_%s_LEN %d\n' % (name, ''.join('%d,' % (c ^ pad[i % 32]) for i, c in enumerate(v)), name, ','.join(str(x) for x in pad), name, len(v))
body = '/* generated for build only */\n' + arr('TRAKT_CLIENT_ID') + arr('TMDB_API_KEY')
crash = os.environ.get('SB_CRASH_URL') or (kv.get('CRASH_URL', '') if sys.argv[3] == 'webos' else '')
if crash and not ((crash.startswith('https://') or crash.startswith('http://127.0.0.1:')) and all(c.isalnum() or c in ':/.-_' for c in crash)): crash = ''
body += '#define SB_CRASH_URL "%s"\n' % crash
body += '#define SB_RELEASE %d\n' % (1 if os.environ.get('SB_RELEASE') else 0)
if not os.path.isfile(out) or open(out).read() != body: open(out, 'w').write(body)
gens = []
g = 1
while kv.get('SBX_G%d' % g): gens.append(bytes.fromhex(kv['SBX_G%d' % g])); g += 1
out2 = os.path.join(os.path.dirname(out), 'sbxk.h')
if gens:
    seed = hashlib.sha256(b''.join(gens)).digest(); ctr = [0]
    def stream(n):
        o = b''
        while len(o) < n: ctr[0] += 1; o += hmac.new(seed, b'L' + ctr[0].to_bytes(4, 'big'), hashlib.sha256).digest()
        return o[:n]
    T = stream(256); rows = []
    for s in gens:
        A = stream(32); B = stream(32); C = bytes(s[i] ^ T[A[i]] ^ T[B[i]] for i in range(32)); rows.append((A, B, C))
    L = lambda b: ','.join(str(x) for x in b)
    body2 = '/* generated for build only */\n#define SBX_GEN %d\nstatic const unsigned char SBX_T[256] = { %s };\n' % (len(gens), L(T))
    body2 += 'static const unsigned char SBX_R[%d][3][32] = { %s };\n' % (len(gens), ', '.join('{ { %s }, { %s }, { %s } }' % (L(a), L(b), L(c)) for a, b, c in rows))
else: body2 = '/* no account secret */\n#define SBX_GEN 0\n'
if not os.path.isfile(out2) or open(out2).read() != body2: open(out2, 'w').write(body2)
PY

CFLAGS="$CFLAGS -I$B ${SB_EXTRA_CFLAGS:-}"

if [ $CLEAN_TP = 1 ]; then rm -rf "$B/tp"; mkdir -p "$B/tp"; fi
if [ ! -f "$B/tp/libtp.a" ]; then
  echo "== third-party (ultimate-$TARGET)"
  TPQ="-w $OPT"
  FT="-DFT2_BUILD_LIBRARY -DFT_CONFIG_MODULES_H=<ftmodule-sb.h> -I$TP/config -I$TP/freetype/include"
  for f in base/ftbase base/ftinit base/ftsystem base/ftdebug base/ftbitmap base/ftglyph base/ftmm base/ftbbox base/ftsynth base/ftstroke \
           gzip/ftgzip truetype/truetype sfnt/sfnt smooth/smooth autofit/autofit psnames/psnames pshinter/pshinter cff/cff psaux/psaux; do
    $CC $TPQ $FT -c "$TP/freetype/src/$f.c" -o "$B/tp/ft_$(basename $f).o"
  done
  $CXX -w $OPT -std=c++11 -fno-exceptions -fno-rtti -DHAVE_FREETYPE=1 -DHAVE_PTHREAD=1 -I$TP/freetype/include -I$TP/harfbuzz/src \
    -c "$TP/harfbuzz/src/harfbuzz.cc" -o "$B/tp/harfbuzz.o"
  for f in "$TP"/fribidi/lib/fribidi*.c; do
    $CC $TPQ -DHAVE_CONFIG_H -I$TP/config/fribidi -I$TP/fribidi/lib -c "$f" -o "$B/tp/fb_$(basename "${f%.c}").o"
  done
  $CC $TPQ -c "$TP/cjson/cJSON.c" -o "$B/tp/cJSON.o"
  $CC $TPQ -c "$TP/qrcodegen/qrcodegen.c" -o "$B/tp/qrcodegen.o"
  for f in "$TP"/webp/src/dec/*.c "$TP"/webp/src/dsp/*.c "$TP"/webp/src/utils/*.c; do
    case "$(basename "$f")" in *enc*|*writer*|*quant_levels_utils*|*_sse*|*_msa*|*_mips*) continue;; esac
    $WEBPCC $TPQ -DWEBP_REDUCE_CSP -I$TP/webp -c "$f" -o "$B/tp/webp_$(basename "${f%.c}").o"
  done
  $AR rcs "$B/tp/libtp.a" "$B"/tp/*.o
fi

if [ ! -f "$B/tp/libass.a" ]; then
  echo "== libass (ultimate-$TARGET)"; mkdir -p "$B/tp/ass"
  for f in "$TP"/libass/libass/*.c "$TP"/libass/libass/c/*.c; do
    $CC -w $OPT -std=gnu11 -DHAVE_CONFIG_H -I$TP/config/libass -I$TP/libass/libass -I$TP/freetype/include -I$TP/harfbuzz/src -I$TP/fribidi/lib -I$TP/config/fribidi \
      -c "$f" -o "$B/tp/ass/$(basename "${f%.c}").o"
  done
  $CC -w $OPT -DFT2_BUILD_LIBRARY -DFT_CONFIG_MODULES_H="<ftmodule-sb.h>" -I$TP/config -I$TP/freetype/include -c "$TP/freetype/src/base/fttype1.c" -o "$B/tp/ass/ft_fttype1.o"
  $AR rcs "$B/tp/libass.a" "$B"/tp/ass/*.o
fi

echo "== app (ultimate-$TARGET)"
OBJS=()
for f in "$TP"/crypto/*.c; do
  o="$B/tp/crypto_$(basename "${f%.c}").o"; if [ ! -f "$o" ] || [ "$f" -nt "$o" ]; then $CC -w $OPT -I$TP/crypto -c "$f" -o "$o"; fi; OBJS+=("$o")
done
for f in "$ROOT"/src/core/*.c "$ROOT"/src/ui/*.c "$ROOT"/src/screens/*.c "$ROOT"/src/platform/$PLAT/*.c "$ROOT"/src/main.c; do
  [ -f "$f" ] || continue
  o="$B/obj/$(echo "${f#$ROOT/src/}" | tr / _).o"
  if [ ! -f "$o" ] || [ "$f" -nt "$o" ] || [ -n "$(find "$ROOT/src" -name '*.h' -newer "$o" | head -1)" ] || [ "$B/sbkeys.h" -nt "$o" ] || [ "$B/sbxk.h" -nt "$o" ]; then
    case "$f" in
      */core/sbx.c) $CC $CFLAGS -fstack-protector-strong -fvisibility=hidden -c "$f" -o "$o" ;;
      */screens/settings.c|*/screens/setup.c|*/screens/detail.c|*/screens/login.c|*/screens/discover.c|*/screens/library.c|*/screens/search.c|*/screens/addons.c|*/screens/board.c)
        $CC $CFLAGS -Os -c "$f" -o "$o" ;;
      *) $CC $CFLAGS -c "$f" -o "$o" ;; esac
  fi
  OBJS+=("$o")
done

$CXX $OPT -Wl,--gc-sections -Wl,-T,"$ROOT/tools/webos-relocs.ld" -o "$B/stremioorigin.dbg" "${OBJS[@]}" "$B/tp/libass.a" "$B/tp/libtp.a" $LIBS
"$PY" "$ROOT/tools/relocs-check.py" "$B/stremioorigin.dbg"
"$PY" "$ROOT/tools/elfstrip.py" "$B/stremioorigin.dbg" "$B/stremioorigin" && chmod +x "$B/stremioorigin"
ls -l "$B/stremioorigin" | awk '{printf "%s  %.2f MB\n", $NF, $5/1048576}'
