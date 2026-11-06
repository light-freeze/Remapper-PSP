#!/usr/bin/env bash
# Build Remapper (plugin + app). Run inside WSL, or via build.ps1 from Windows.
#   ./build.sh          -> dist/SEPLUGINS/remapper.prx, dist/PSP/GAME/REMAPPER/EBOOT.PBP
#   ./build.sh clean
set -e
export PSPDEV="${PSPDEV:-$HOME/pspdev}"
export PATH="$HOME/.local/bin:$PSPDEV/bin:$PATH"
# make and libmpc3 were unpacked to ~/.local without sudo.
export LD_LIBRARY_PATH="$HOME/.local/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
cd "$(dirname "$0")"
make "$@"
