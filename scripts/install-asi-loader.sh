#!/bin/bash
# install-asi-loader.sh -- put Ultimate ASI Loader where this exe will actually load it.
#
# WHY winmm AND NOT dinput8
#
# UAL works by impersonating a DLL the executable imports; Wine (and Windows)
# only load what something asks for. gta_sa_compact.exe is a stripped build and
# imports just nine DLLs:
#
#     ADVAPI32  EAX  GDI32  KERNEL32  USER32  WINMM  WS2_32  ole32  vorbisfile
#
# dinput8 is NOT among them -- retail gta_sa.exe imports it, this one does not.
# A dinput8-named loader is therefore never loaded, whatever WINEDLLOVERRIDES
# says. Verified 2026-08-12 with WINEDEBUG=+loaddll: zero dinput8 lines, zero
# .asi lines, while d3d9 (which IS requested) loaded native from the same dir.
#
# UAL is a universal proxy: one binary with 1334 exports covering WINMM, DSOUND,
# DDRAW, VERSION, d3d9 and vorbisfile, picking its role from its own filename.
# So the install is a copy under a different name -- not a patch, not a rebuild.
#
# Usage:  install-asi-loader.sh [game-data-dir]      (default: ./GTASA)
set -euo pipefail

GAMEDATA="${1:-$(cd "$(dirname "$0")/.." && pwd)/GTASA}"
UAL_VERSION="v9.7.2"
UAL_URL="https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases/download/${UAL_VERSION}/Ultimate-ASI-Loader.zip"
# sha256 of Ultimate-ASI-Loader.zip v9.7.2, as downloaded 2026-08-12
UAL_SHA256="0f34758b30eaa0efb59f7ae04100db789914e1a08891b89878b8fdb189c2a7c5"
CACHE="${TMPDIR:-/tmp}/ual"

[ -d "$GAMEDATA" ] || { echo "FATAL: game data dir not found: $GAMEDATA" >&2; exit 1; }

mkdir -p "$CACHE"
if [ ! -f "$CACHE/Ultimate-ASI-Loader.zip" ]; then
    echo "Downloading Ultimate ASI Loader ${UAL_VERSION}..."
    curl -sSL -o "$CACHE/Ultimate-ASI-Loader.zip" "$UAL_URL"
fi

echo "$UAL_SHA256  $CACHE/Ultimate-ASI-Loader.zip" | sha256sum -c - || {
    echo "FATAL: checksum mismatch -- refusing to install" >&2; exit 1; }

# The release ships only dinput8.dll. Same binary, we just name it winmm.
python3 - "$CACHE/Ultimate-ASI-Loader.zip" "$GAMEDATA/winmm.dll" <<'PY'
import sys, zipfile
src, dst = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(src) as z:
    data = z.read("dinput8.dll")
open(dst, "wb").write(data)
print(f"installed {len(data)} bytes -> {dst}")
PY

# One ASI only. UAL scans the game root AND scripts/; two copies load at
# different bases and one is freed while still referenced -- seen as
# "Unhandled page fault on read access to 7404A3D6" (the scripts/ copy at
# 0x74000000) on 2026-08-12.
if [ -f "$GAMEDATA/scripts/gta_reversed.asi" ]; then
    echo "removing duplicate ASI in scripts/ (crashes the loader)"
    rm -f "$GAMEDATA/scripts/gta_reversed.asi"
fi

echo
echo "Installed. The loader is loaded via WINEDLLOVERRIDES winmm=n,b"
echo "(run-differential-test.sh) and the winmm registry override"
echo "(setup-wine-prefix.sh). Both are required."
ls -la "$GAMEDATA/winmm.dll"
