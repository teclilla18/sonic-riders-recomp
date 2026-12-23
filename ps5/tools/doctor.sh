#!/usr/bin/env bash
# Sonic Riders for the PlayStation 5 - is this machine ready to build? Checks what ps5/tools/build-ps5.sh needs and
# says how to fix what is missing. Changes nothing. A machine that builds the Brawl Recompiled port has it all,
# except perhaps a shader compiler.
#
#   bash ps5/tools/doctor.sh
#
# SPDX-License-Identifier: MIT
set -uo pipefail
ps5=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
root=$(dirname "$ps5")
[[ -d /usr/lib/llvm-22/bin ]] && export PATH="/usr/lib/llvm-22/bin:$PATH"
problems=0
ok() { printf '  ok       %s\n' "$*"; }
bad() { printf '  MISSING  %s\n' "$*"; problems=$((problems + 1)); }
warn() { printf '  warning  %s\n' "$*"; }
installer="sudo apt install"
command -v dnf >/dev/null && installer="sudo dnf install"
command -v pacman >/dev/null && installer="sudo pacman -S"

echo "Tools"
for tool in git ninja python3 make flock unzip sha256sum wget; do
    command -v "$tool" >/dev/null && ok "$tool" || bad "$tool (install it: $installer $tool)"
done
command -v lftp >/dev/null && ok "lftp (ps5/tools/upload.sh)" || warn "no lftp: ps5/tools/upload.sh needs it ($installer lftp), or copy dist/ by FTP yourself"
if command -v glslc >/dev/null; then ok "glslc (shaders)"
elif command -v glslangValidator >/dev/null || command -v glslang >/dev/null; then ok "glslang (shaders, through ps5/tools/glslc-compat.sh)"
else bad "a shader compiler: $installer glslang-tools"; fi
python3 -c 'import sys; sys.exit(sys.version_info < (3, 8))' 2>/dev/null && ok "python3 3.8+" || bad "python3 3.8 or newer"
clang_major=$(clang --version 2>/dev/null | sed -n 's/.*clang version \([0-9]*\).*/\1/p' | head -1)
if [[ -z $clang_major ]]; then
    bad "clang on PATH (LLVM 22: https://apt.llvm.org, then put /usr/lib/llvm-22/bin first on PATH)"
elif [[ $clang_major -lt 22 ]]; then
    bad "clang $clang_major on PATH: RADV needs LLVM 22 to link into a title (put /usr/lib/llvm-22/bin first)"
else
    ok "clang $clang_major"
fi
if command -v clang >/dev/null; then
    builtins=$(clang --print-resource-dir)/lib/linux/libclang_rt.builtins-x86_64.a
    [[ -f $builtins ]] && ok "compiler-rt x86-64 builtins" || bad "compiler-rt builtins at $builtins ($installer libclang-rt-22-dev)"
fi

echo "Mihawk's PS5 stack (beside this repository, as for Brawl Recompiled)"
vulkan=${PS5_VULKAN_DIR:-$root/../PS5_Vulkan}
[[ -d $vulkan ]] && ok "PS5_Vulkan at $vulkan" || bad "PS5_Vulkan: git clone https://github.com/mihawk-99/PS5_Vulkan $vulkan (or set PS5_VULKAN_DIR)"
for file in .deps/native/radv-release/lib/libvulkan_radeon.ps5.a build/host/ps5-native-tool tools/radv-link.sh \
        runtime/libc.prx tooling/native/app_crt.cpp tooling/prospero-clang18; do
    [[ -e $vulkan/$file ]] && ok "PS5_Vulkan/$file" || bad "PS5_Vulkan/$file (PS5_Vulkan's README: its RADV release build)"
done
mesa=${PS5_MESA_DIR:-$root/../PS5_Mesa}
[[ -f $mesa/include/vulkan/vulkan_core.h ]] && ok "PS5_Mesa (Vulkan headers)" || bad "PS5_Mesa: git clone https://github.com/mihawk-99/PS5_Mesa $mesa (or set PS5_MESA_DIR)"
if [[ -n ${PS5_PAYLOAD_SDK:-} ]]; then
    [[ -x $PS5_PAYLOAD_SDK/bin/prospero-clang ]] && ok "PS5_PAYLOAD_SDK=$PS5_PAYLOAD_SDK" || bad "PS5_PAYLOAD_SDK=$PS5_PAYLOAD_SDK has no bin/prospero-clang"
else
    fork=${PS5_PAYLOAD_SDK_FORK:-$root/../PS5_PayloadSDK}
    if [[ -d $fork/.git ]]; then
        git -C "$fork" cat-file -e "611893fc25ef3e138f5bc2c90d829d8b58174cd2^{commit}" 2>/dev/null &&
            ok "PS5_PayloadSDK has the pinned revision 611893f" || warn "PS5_PayloadSDK lacks 611893f: setup-deps.sh will try 'git fetch'"
    else
        bad "PS5_PayloadSDK: git clone https://github.com/mihawk-99/PS5_PayloadSDK $fork (or set PS5_PAYLOAD_SDK to an installed SDK)"
    fi
fi

echo "This repository"
for file in sce_sys/param.json sce_sys/icon0.png tools/build_ps5.py tools/configure_ps5.py; do
    [[ -f $ps5/$file ]] && ok "ps5/$file" || bad "ps5/$file"
done
[[ -f $root/tools/setup_linux.py && -f $root/tools/recomp/gcrecomp.py ]] && ok "the game's own build tools" || bad "tools/setup_linux.py or tools/recomp/: is this a sonic-riders-recomp checkout?"

echo "Machine"
free_gb=$(df -Pk "$HOME" | awk 'NR==2 { printf "%d", $4 / 1048576 }')
[[ ${free_gb:-0} -ge 15 ]] && ok "${free_gb} GB free in $HOME" || warn "${free_gb} GB free in $HOME: the build wants ~15 GB"
mem_gb=$(awk '/MemTotal/ { printf "%d", $2 / 1048576 }' /proc/meminfo 2>/dev/null)
[[ ${mem_gb:-0} -ge 8 ]] && ok "${mem_gb} GB of memory" || warn "${mem_gb} GB of memory: build with --jobs 2"

echo
if [[ $problems -eq 0 ]]; then
    echo "Ready. Next: bash ps5/tools/build-ps5.sh /path/to/SonicRiders.iso"
else
    echo "$problems thing(s) to fix first."
fi
exit $((problems > 0))
