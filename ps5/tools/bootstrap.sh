#!/usr/bin/env bash
# Sonic Riders for the PlayStation 5 - everything the PS5 build needs, on a fresh Ubuntu 24.04 (WSL or a PC).
#
#   sudo bash ps5/tools/bootstrap.sh       (the Windows setup runs it in WSL as root: wsl -u root)
#
# Each step is skipped when its result is already there at its pin, so it runs before every build:
#  1. Ubuntu packages, and LLVM 22 from apt.llvm.org (the SDK, RADV and the game are all built with it); the
#     Khronos LLVM/SPIR-V translator for it, which apt.llvm.org does not package (built once, 10 to 20 minutes)
#  2. meson, mako and Mesa's other Python build tools, in a virtual environment ($deps/venv)
#  3. Mihawk's PS5 payload SDK fork, PS5_Vulkan and PS5_Mesa at the revisions below, side by side in $deps
#  4. the payload SDK at the kit's pin ($deps/ps5-payload-sdk); in PS5_Vulkan its own SDK, libc.prx (rebuilt to
#     its published hash), its native tool and RADV's release archive (20 to 40 minutes, once)
#  5. $deps/env.sh: the paths for ps5/tools/build-ps5.sh, which reads it
# $deps is SR_PS5_DEPS, default ~/.local/share/SonicRidersSetup/ps5 of the user who ran sudo (Linux's own disk:
# on /mnt/c a build is several times slower). About 8 GB. Nothing here touches the PS5.
# SPDX-License-Identifier: MIT
set -euo pipefail
ps5=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
# with sudo, the tools go to the home of the user who ran it (who builds with them), and become theirs at the end
owner=${SUDO_USER:-$(id -un)}
home=$(getent passwd "$owner" | cut -d: -f6)
deps=${SR_PS5_DEPS:-${home:-$HOME}/.local/share/SonicRidersSetup/ps5}
say() { echo "bootstrap: $*" >&2; }
die() { say "$*"; exit 2; }

# the revisions this kit is built and tested with (ps5/README.md); the SDK pin is ps5/tools/setup-deps.sh's
sdk_url=https://github.com/mihawk-99/PS5_PayloadSDK
sdk_rev=611893fc25ef3e138f5bc2c90d829d8b58174cd2
vulkan_url=https://github.com/mihawk-99/PS5_Vulkan
vulkan_rev=7f492b4c6f67a4e8c8c67a4272cfeef22abea9cc
mesa_url=https://github.com/mihawk-99/PS5_Mesa
mesa_rev=1ba9874f478657ccf6da72ce55f0260164cc0bd0
llvm=22

[[ $(id -u) -eq 0 ]] || die "run it as root (sudo bash ps5/tools/bootstrap.sh); the Windows setup does"
mkdir -p "$deps"
export DEBIAN_FRONTEND=noninteractive

# 1 ------------------------------------------------------------------------------------------- packages
packages=(git ca-certificates curl wget gnupg lsb-release software-properties-common unzip xz-utils zstd tar rsync
          build-essential make cmake ninja-build pkg-config bison flex python3 python3-venv python3-pip
          python3-zstandard glslang-tools spirv-tools zlib1g-dev libzstd-dev libedit-dev libxml2-dev
          libffi-dev libncurses-dev lftp file)
missing=()
for p in "${packages[@]}"; do dpkg -s "$p" >/dev/null 2>&1 || missing+=("$p"); done
if ((${#missing[@]})); then
    say "Ubuntu packages: ${missing[*]}"
    apt-get update -q
    apt-get install -y -q "${missing[@]}"
fi
llvm_packages=(clang-$llvm lld-$llvm llvm-$llvm llvm-$llvm-dev libclang-$llvm-dev libclang-cpp$llvm-dev
               libpolly-$llvm-dev libclc-$llvm-dev libclc-$llvm clang-tools-$llvm)
missing=()
for p in "${llvm_packages[@]}"; do dpkg -s "$p" >/dev/null 2>&1 || missing+=("$p"); done
if ((${#missing[@]})); then
    if [[ ! -f /etc/apt/sources.list.d/llvm-$llvm.list ]] && ! grep -rqs "llvm-toolchain-.*-$llvm" /etc/apt/sources.list.d; then
        say "LLVM $llvm: adding apt.llvm.org"
        codename=$(lsb_release -cs)
        install -d -m 0755 /etc/apt/keyrings
        curl -fsSL https://apt.llvm.org/llvm-snapshot.gpg.key | gpg --dearmor --yes -o /etc/apt/keyrings/llvm.gpg
        echo "deb [signed-by=/etc/apt/keyrings/llvm.gpg] https://apt.llvm.org/$codename/ llvm-toolchain-$codename-$llvm main" \
            > /etc/apt/sources.list.d/llvm-$llvm.list
    fi
    say "LLVM $llvm: ${missing[*]}"
    apt-get update -q
    apt-get install -y -q "${missing[@]}"
fi
export PATH="/usr/lib/llvm-$llvm/bin:$PATH"
clang --version | head -1 | grep -q "version $llvm\." || die "clang on PATH is not LLVM $llvm: $(command -v clang)"
# Mesa's host shader compiler (mesa_clc, built by PS5_Vulkan's build-radv.sh) links the LLVM/SPIR-V translator
translator=$deps/spirv-llvm-translator
translator_tag=v22.1.8
if [[ ! -f $translator/lib/pkgconfig/LLVMSPIRVLib.pc || $(cat "$translator/.tag" 2>/dev/null) != "$translator_tag" ]]; then
    say "the LLVM/SPIR-V translator $translator_tag (10 to 20 minutes, once)"
    src=$deps/src/SPIRV-LLVM-Translator
    rm -rf "$src"
    git -c advice.detachedHead=false clone -q --depth 1 --branch "$translator_tag" https://github.com/KhronosGroup/SPIRV-LLVM-Translator "$src"
    cmake -S "$src" -B "$src/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$translator" \
        -DLLVM_DIR="/usr/lib/llvm-$llvm/lib/cmake/llvm" -DLLVM_SPIRV_INCLUDE_TESTS=OFF \
        -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ > "$deps/translator-cmake.log" 2>&1 ||
        { tail -25 "$deps/translator-cmake.log" >&2; die "the translator's cmake step failed"; }
    cmake --build "$src/build" > "$deps/translator-build.log" 2>&1 ||
        { grep -E "error|FAILED" "$deps/translator-build.log" | head -20 >&2; die "the translator did not build"; }
    cmake --install "$src/build" > /dev/null
    echo "$translator_tag" > "$translator/.tag"
fi
export PKG_CONFIG_PATH="$translator/lib/pkgconfig:/usr/lib/llvm-$llvm/lib/pkgconfig:/usr/lib/llvm-$llvm/share/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"

# 2 ------------------------------------------------------------------------------- Mesa's Python tools
venv=$deps/venv
if [[ ! -x $venv/bin/meson ]] || ! "$venv/bin/python" -c "import mako, yaml, packaging" 2>/dev/null; then
    say "meson, mako and the rest in $venv"
    python3 -m venv "$venv"
    "$venv/bin/pip" install -q --upgrade pip
    "$venv/bin/pip" install -q "meson==1.12.1" "mako==1.3.10" "pyyaml==6.0.2" "packaging==25.0" "ply==3.11"
fi
export PATH="$venv/bin:$PATH"

# 3 ----------------------------------------------------------------------------------- source trees
checkout() {  # name url revision: $deps/name at revision (a shallow fetch of just that commit)
    local dir=$deps/$1 url=$2 rev=$3
    if [[ -d $dir/.git ]] && [[ $(git -C "$dir" rev-parse HEAD 2>/dev/null) == "$rev" ]]; then return; fi
    say "$1 at ${rev:0:12}"
    [[ -d $dir/.git ]] || git init -q "$dir"
    git -C "$dir" remote remove origin 2>/dev/null || true
    git -C "$dir" remote add origin "$url"
    git -C "$dir" fetch -q --depth 1 origin "$rev"
    git -C "$dir" -c advice.detachedHead=false checkout -q --force FETCH_HEAD
}
checkout PS5_PayloadSDK "$sdk_url" "$sdk_rev"
checkout PS5_Vulkan "$vulkan_url" "$vulkan_rev"
checkout PS5_Mesa "$mesa_url" "$mesa_rev"
# PS5_Vulkan builds RADV with its own SDK revision, archived from the same fork clone
vk_sdk_rev=$(sed -n 's/^sdk_revision=//p' "$deps/PS5_Vulkan/tools/setup-native-dependencies.sh")
[[ -n $vk_sdk_rev ]] || die "PS5_Vulkan names no SDK revision (tools/setup-native-dependencies.sh)"
git -C "$deps/PS5_PayloadSDK" cat-file -e "$vk_sdk_rev^{commit}" 2>/dev/null ||
    git -C "$deps/PS5_PayloadSDK" fetch -q --depth 1 origin "$vk_sdk_rev"

# 4 --------------------------------------------------------------------------------------- the builds
sdk=$deps/ps5-payload-sdk
if [[ ! -f $sdk/.ps5-sdk-revision || $(<"$sdk/.ps5-sdk-revision") != "$sdk_rev" ]]; then
    say "PS5 payload SDK at ${sdk_rev:0:12}"
    tree=$(mktemp -d)
    git -C "$deps/PS5_PayloadSDK" archive "$sdk_rev" | tar -x -C "$tree"
    bash "$tree/platform/tools/setup-sdk.sh" "$sdk" "$sdk_rev" "$deps" >&2
    rm -rf -- "$tree"
fi
[[ -x $sdk/bin/prospero-lld && -d $sdk/target/include ]] || die "the PS5 payload SDK at $sdk is incomplete"

vk=$deps/PS5_Vulkan
export PS5_MESA_FORK=$deps/PS5_Mesa PS5_MESA_REVISION=$mesa_rev
(cd "$vk" && bash tools/setup-native-dependencies.sh >/dev/null)
[[ -f $vk/runtime/libc.prx ]] || { say "PS5_Vulkan: libc.prx"; (cd "$vk" && bash tools/rebuild-libc.sh); }
[[ -x $vk/build/host/ps5-native-tool ]] || { say "PS5_Vulkan: its native tool"; (cd "$vk" && bash tools/build.sh Folder >/dev/null); }
radv=$vk/.deps/native/radv-release
[[ -f $radv/lib/libvulkan_radeon.ps5.a ]] || say "RADV (Mesa ${mesa_rev:0:12}, release): the long one, 20 to 40 minutes the first time"
(cd "$vk" && bash tools/build-radv.sh release)  # returns at once when it is built at this revision
for f in "$radv/lib/libvulkan_radeon.ps5.a" "$vk/build/host/ps5-native-tool" "$vk/runtime/libc.prx" \
         "$deps/PS5_Mesa/include/vulkan/vulkan_core.h"; do
    [[ -e $f ]] || die "missing after the setup: $f"
done

# 5 ---------------------------------------------------------------------------------- for build-ps5.sh
cat > "$deps/env.sh" <<EOF
# written by ps5/tools/bootstrap.sh: what ps5/tools/build-ps5.sh needs (it reads this file)
export PATH="/usr/lib/llvm-$llvm/bin:$venv/bin:\$PATH"
export PKG_CONFIG_PATH="$PKG_CONFIG_PATH"
export PS5_VULKAN_DIR="$vk" PS5_MESA_DIR="$deps/PS5_Mesa" PS5_PAYLOAD_SDK_FORK="$deps/PS5_PayloadSDK"
export PS5_PAYLOAD_SDK="$sdk"
EOF
[[ $owner == root ]] || chown -R "$owner": "$deps"
say "ready: $deps (bash ps5/tools/build-ps5.sh <your disc image> builds the game)"
