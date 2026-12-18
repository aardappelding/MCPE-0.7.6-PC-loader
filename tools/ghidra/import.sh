#!/bin/sh
# (Re)create the Ghidra project ghidra/mcpe076 from the extracted library.
set -eu
cd "$(dirname "$0")/../.."
GHIDRA="${GHIDRA_HOME:-$HOME/.local/opt/ghidra_12.2_PUBLIC}"
mkdir -p ghidra
"$GHIDRA/support/analyzeHeadless" ghidra mcpe076 -import mcpe076/lib/x86/libminecraftpe.so \
  -overwrite -loader ElfLoader -loader-imagebase 0 \
  -scriptPath tools/ghidra -preScript FixPcThunks.java > ghidra/headless-import.log 2>&1
grep -E 'FixPcThunks|Import succeeded|ERROR' ghidra/headless-import.log
