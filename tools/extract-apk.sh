#!/bin/sh
# Extract the game library and assets from your own MCPE 0.7.6 x86 APK.
# Usage: tools/extract-apk.sh [apk] [out_dir]
set -eu
APK="${1:-mcpe-0.7.6-x86.apk}"
OUT="${2:-mcpe076}"

[ -f "$APK" ] || { echo "APK not found: $APK" >&2; exit 1; }
unzip -o -q "$APK" 'lib/x86/*' 'assets/*' -d "$OUT"
echo "extracted to $OUT/"
sha256sum "$APK" "$OUT/lib/x86/libminecraftpe.so"
