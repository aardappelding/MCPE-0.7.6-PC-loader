#!/bin/sh
# Decompile functions from the Ghidra project to a file.
# Usage: tools/ghidra/decompile.sh out.c android_main 0x0d4ba0 ...
set -eu
cd "$(dirname "$0")/../.."
OUT="$(realpath -m "$1")"; shift
GHIDRA="${GHIDRA_HOME:-$HOME/.local/opt/ghidra_12.2_PUBLIC}"
"$GHIDRA/support/analyzeHeadless" ghidra mcpe076 -process libminecraftpe.so -noanalysis -readOnly \
  -scriptPath tools/ghidra -postScript Decompile.java "$OUT" "$@" > ghidra/decompile.log 2>&1 \
  || { tail -20 ghidra/decompile.log; exit 1; }
echo "wrote $OUT"
