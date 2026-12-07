#!/bin/bash
set -euo pipefail

# Create and configure a 32-bit Wine prefix for headless GTA:SA
# This only needs to run once per prefix.

WINEPREFIX="${WINEPREFIX:-/opt/wine-gtasa}"
export WINEPREFIX
export WINEARCH=win32
export WINEDEBUG=-all

echo "=== Setting up Wine prefix at ${WINEPREFIX} ==="

if [ -d "${WINEPREFIX}" ]; then
    echo "Prefix already exists, skipping creation."
else
    echo "Creating 32-bit Wine prefix..."
    wineboot --init
    wineserver --wait
    echo "Wine prefix created."
fi

# Disable audio — DirectSoundCreate needs to succeed but we don't need real audio
echo "Configuring null audio driver..."
wine reg add "HKCU\Software\Wine\Drivers" /v Audio /d "" /f 2>/dev/null

# Set DLL overrides: use native DLLs instead of Wine's built-in stubs
echo "Setting DLL overrides..."
wine reg add "HKCU\Software\Wine\DllOverrides" /v d3d9 /d native /f 2>/dev/null
# ASI loader. Ultimate ASI Loader ships as dinput8.dll and proxies
# DirectInput8Create. Without this override Wine loads its OWN builtin
# dinput8 and the .asi is never loaded -- no hooks installed, so a
# differential test compares the original against itself and passes
# vacuously. "native,builtin" so a missing file falls back rather than
# failing the launch, matching the MSVC runtime entries below.
wine reg add "HKCU\Software\Wine\DllOverrides" /v dinput8 /d "native,builtin" /f 2>/dev/null
# The ASI loader must impersonate a DLL the EXE actually imports. Ultimate ASI
# Loader is a universal proxy -- one binary, 1334 exports, and it detects which
# DLL it is standing in for from its own filename.
#
# gta_sa_compact.exe imports only:
#     ADVAPI32 EAX GDI32 KERNEL32 USER32 WINMM WS2_32 ole32 vorbisfile
# dinput8 is NOT among them (this is a stripped build; retail imports it). Wine
# only loads what something asks for, so a dinput8-named loader is never loaded
# no matter what the overrides say -- verified with WINEDEBUG=+loaddll on
# 2026-08-12: zero dinput8 lines, zero .asi lines.
#
# Renamed to winmm.dll it loads, and pulls in gta_reversed.asi with it.
wine reg add "HKCU\Software\Wine\DllOverrides" /v winmm /d "native,builtin" /f 2>/dev/null
# MSVC C++ runtime — Wine's stubs are missing C++23 functions.
# Use "native,builtin" so Wine tries native first, falls back to builtin.
wine reg add "HKCU\Software\Wine\DllOverrides" /v msvcp140 /d "native,builtin" /f 2>/dev/null
wine reg add "HKCU\Software\Wine\DllOverrides" /v msvcp140_1 /d "native,builtin" /f 2>/dev/null
wine reg add "HKCU\Software\Wine\DllOverrides" /v msvcp140_2 /d "native,builtin" /f 2>/dev/null
wine reg add "HKCU\Software\Wine\DllOverrides" /v vcruntime140 /d "native,builtin" /f 2>/dev/null
wine reg add "HKCU\Software\Wine\DllOverrides" /v concrt140 /d "native,builtin" /f 2>/dev/null
wine reg add "HKCU\Software\Wine\DllOverrides" /v ucrtbase /d "native,builtin" /f 2>/dev/null

wineserver --wait
echo "=== Wine prefix setup complete ==="
