#!/bin/bash
# Packages Ultimate Alpha 10.0.0 (tv.stremioorigin.ultimate) into dist/tv.stremioorigin.ultimate_10.0.0_arm.ipk
set -euo pipefail
export HOME="${HOME:-/c/Users/Admin}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
ORIGIN_BUILD="${ORIGIN_BUILD:-$HOME/origin-build}"
PY="python3"; command -v python >/dev/null 2>&1 && python -c "import sys; assert sys.version_info[0]>=3" 2>/dev/null && PY="python"

B="$ROOT/build/ultimate-webos"
BIN="$B/stremioorigin"
SB_RELEASE=1 "$ROOT/tools/build-ultimate.sh" webos

for req in "$BIN" "$B/libsbasr.so" "$B/libsbdts.so"; do
  [ -f "$req" ] || { echo "missing required binary: $req" >&2; exit 1; }
done
grep -q sba_get "$B/libsbasr.so" || { echo "libsbasr.so missing sba_get" >&2; exit 1; }
grep -q sbd_prev_get "$B/libsbdts.so" || { echo "libsbdts.so missing sbd_prev_get" >&2; exit 1; }
grep -q sbd_sub_get "$B/libsbdts.so" || { echo "libsbdts.so missing sbd_sub_get" >&2; exit 1; }
grep -q sbd_aud_get "$B/libsbdts.so" || { echo "libsbdts.so missing sbd_aud_get" >&2; exit 1; }

MODELS_DIR="${MODELS_DIR:-$ORIGIN_BUILD/asr/models}"
for m in ggml-silero-v6.2.0.bin ggml-tiny-q5_1.bin; do
  [ -f "$MODELS_DIR/$m" ] || { echo "missing model $MODELS_DIR/$m" >&2; exit 1; }
done

STAGE="$(mktemp -d)"; trap 'rm -rf "$STAGE"' EXIT
APP="$STAGE/app"
mkdir -p "$APP/assets/ultimate/models"

cp "$ROOT/pkg/ultimate/appinfo.json" "$APP/appinfo.json"
cp "$ROOT/pkg/ultimate/icon.png" "$ROOT/pkg/ultimate/largeIcon.png" "$ROOT/pkg/ultimate/bgImage.png" "$ROOT/pkg/ultimate/imageForRecents.png" "$APP/"
cp "$BIN" "$APP/stremioorigin"; chmod 755 "$APP/stremioorigin"
cp "$B/libsbdts.so" "$B/libsbasr.so" "$APP/"
chmod 755 "$APP/libsbdts.so" "$APP/libsbasr.so"

if [ -f "$B/libsbengine.so" ]; then
  cp "$B/libsbengine.so" "$APP/"; chmod 755 "$APP/libsbengine.so"
elif [ -f "$ROOT/build/webos/libsbengine.so" ]; then
  cp "$ROOT/build/webos/libsbengine.so" "$APP/"; chmod 755 "$APP/libsbengine.so"
else
  echo "note: libsbengine.so absent (torrent engine will fall back to HTTP if unbuilt)"
fi

cp "$ROOT"/assets/{icon.png,logo.png,splashicon.png,splashbg.jpg,cacert.pem,whatsnew.json,awards.json} "$ROOT"/assets/icons*.json "$APP/assets/"
cp "$ROOT"/assets/ultimate/{icon.png,logo.png,splashicon.png} "$APP/assets/ultimate/"
cp "$MODELS_DIR/ggml-silero-v6.2.0.bin" "$MODELS_DIR/ggml-tiny-q5_1.bin" "$APP/assets/ultimate/models/"
cp -R "$ROOT/assets/fonts" "$ROOT/assets/i18n" "$ROOT/assets/sounds" "$ROOT/assets/guide" "$ROOT/assets/flags" "$APP/assets/"
[ -d "$ROOT/third_party/licenses" ] && cp -R "$ROOT/third_party/licenses" "$APP/licenses" || true

# Generate accurate install_manifest.json for the 500 MB dynamic storage budget manager
"$PY" - "$APP" "$APP/assets/install_manifest.json" <<'PY'
import json, os, sys
root, out = sys.argv[1], sys.argv[2]
models = 0
install = 0
for base, _, files in os.walk(root):
    for f in files:
        p = os.path.join(base, f)
        sz = os.path.getsize(p)
        rel = os.path.relpath(p, root).replace('\\', '/')
        if rel.startswith('assets/ultimate/models/'):
            models += sz
        else:
            install += sz
# include small manifest self-size estimate
man = {'id': 'tv.stremioorigin.ultimate', 'version': '10.0.0', 'install_bytes': install + 256, 'models_bytes': models, 'total_bytes': install + models + 256}
open(out, 'w', encoding='utf-8').write(json.dumps(man, indent=2) + '\n')
print('== manifest:', man)
PY

# Strict check: never leak local build host paths or keys into staged IPK
if grep -rl -e "C:\\\\Users" -e "/c/Users/" -e "/Users/" -e "keys\.env" "$APP" >/dev/null 2>&1; then
  echo "ERROR: personal path leaked in staged package:" >&2
  grep -rl -e "C:\\\\Users" -e "/c/Users/" -e "/Users/" -e "keys\.env" "$APP" >&2
  exit 1
fi

mkdir -p "$ROOT/dist"
rm -f "$ROOT/dist/tv.stremioorigin.ultimate_"*_arm.ipk
ares-package -n -o "$ROOT/dist" "$APP"
IPK="$ROOT/dist/tv.stremioorigin.ultimate_10.0.0_arm.ipk"
"$PY" "$ROOT/tools/scrub_ipk.py" "$IPK"
sha256sum "$IPK" | awk '{print $1}' > "$IPK.sha256"
ls -lh "$IPK" "$IPK.sha256"
