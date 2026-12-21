#!/usr/bin/env bash
# Sonic Riders for the PlayStation 5 - build dist/PPSA99280/ from your own disc image.
#
#   bash ps5/tools/build-ps5.sh /path/to/SonicRiders.iso [--jobs N] [--native-tls]
#
# The steps are in ps5/tools/build_ps5.py. LLVM 22 first on PATH, as for the Brawl Recompiled port; on a fresh
# machine run ps5/tools/bootstrap.sh first (as root), which installs everything and is read from here.
# SPDX-License-Identifier: MIT
set -euo pipefail
ps5=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
[[ -d /usr/lib/llvm-22/bin ]] && export PATH="/usr/lib/llvm-22/bin:$PATH"
# what ps5/tools/bootstrap.sh set up (a fresh machine, or the Windows setup's WSL), when it is there
env_sh=${SR_PS5_DEPS:-$HOME/.local/share/SonicRidersSetup/ps5}/env.sh
[[ -f $env_sh ]] && source "$env_sh"
exec python3 "$ps5/tools/build_ps5.py" "$@"
