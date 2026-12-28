#!/usr/bin/env bash
# Sonic Riders for the PlayStation 5 - link the title and package its folder.
#
#   link-title.sh TARGET_FILE BUILD_DIR PS5_VULKAN_DIR SDK REPO OBJECT... (or @FILE: one object per line)
#
# build/ps5/build.ninja (ps5/tools/configure_ps5.py) calls this for the link. It is the Brawl Recompiled
# port's, which is PS5_Dusklight's (MIT, Mihawk / griches), and that is PS5_Vulkan's recipe: its RADV release
# archive, tools/radv-link.sh (the SDK's platform layer, the heap and thread wraps, the libc names bound to ps5_*),
# its CRT, its native tool (ELF -> the console's fake SELF) and its libc.prx. The title folder goes to
# REPO/dist/<TITLE_ID>/.
#
# SPDX-License-Identifier: MIT
set -euo pipefail
[[ -n ${LINK_TRACE:-} ]] && set -x

target=$1 work=$2 vulkan=$3 sdk=$4 repo=$5
shift 5
objects=()
for argument in "$@"; do
    if [[ $argument == @* ]]; then
        mapfile -t listed < "${argument#@}"
        for o in "${listed[@]}"; do [[ -n $o ]] && objects+=("$o"); done
    else
        objects+=("$argument")
    fi
done
ps5=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
param=$ps5/sce_sys/param.json
archive=${RADV_ARCHIVE:-$vulkan/.deps/native/radv-release/lib/libvulkan_radeon.ps5.a}
tool="$vulkan/build/host/ps5-native-tool"
native="$vulkan/tooling/native"
for file in "$archive" "$tool" "$param" "$sdk/bin/prospero-lld" "$vulkan/tools/radv-link.sh" "$vulkan/runtime/libc.prx"; do
    [[ -e $file ]] || { echo "link-title.sh: missing $file" >&2; exit 2; }
done
mkdir -p "$work/link/obj" "$work/link/stubs"
cc() { PS5_PAYLOAD_SDK="$sdk" sh "$vulkan/tooling/prospero-clang18" "$@"; }

# PS5_Vulkan's CRT, as its CTS title links it.
cc -std=c++20 -O2 -fno-exceptions -fno-rtti -c "$native/app_crt.cpp" -o "$work/link/obj/app_crt.o"
# RADV calls AGC, which the SDK has no stubs for: these name its imports.
stub() {
    local library=$1 source=$2
    cc -std=c11 -O2 -fPIC -c "$vulkan/$source" -o "$work/link/obj/${library}_stub.o"
    "$sdk/bin/prospero-lld" --shared -soname "${library}.prx" -o "$work/link/stubs/${library}.so" "$work/link/obj/${library}_stub.o"
}
stub libSceAgc vendor/ps5/sdk/stubs/agc_canary_link_stub.c
stub libSceAgcDriver vendor/ps5/sdk/stubs/agc_driver_canary_link_stub.c
# system libraries the payload SDK has no stub for (ps5/src/stubs: libSceCommonDialog, for keyboard_ps5.c)
own_stubs=() own_stub_args=()
for source in "$ps5"/src/stubs/*.c; do
    [[ -f $source ]] || continue
    library=$(basename "$source" .c)
    cc -std=c11 -O2 -fPIC -c "$source" -o "$work/link/obj/${library}_stub.o"
    "$sdk/bin/prospero-lld" --shared -soname "${library}.sprx" -o "$work/link/stubs/${library}.so" "$work/link/obj/${library}_stub.o"
    own_stubs+=("$work/link/stubs/${library}.so")
    own_stub_args+=(--stub "$work/link/stubs/${library}.so")
done

# shellcheck source=/dev/null
source "$vulkan/tools/radv-link.sh"
radv_link_recipe "$vulkan" "$sdk" "$archive" || exit 2
# localeconv in the C locale ('.' the decimal point; the console's gives none, and settings.ini's numbers would
# read wrong): the platform layer's ps5_localeconv.
platform_has_localeconv=false
grep -q " T ps5_localeconv$" <<<"$("$sdk/bin/llvm-nm" --defined-only "$sdk/target/lib/libps5platform.a" 2>/dev/null)" &&
    platform_has_localeconv=true
if $platform_has_localeconv && [[ " ${radv_link_flags[*]} " != *" --defsym=localeconv=ps5_localeconv "* ]]; then
    printf '{\n    local:\n        localeconv;\n};\n' > "$work/link/localeconv-local.map"
    radv_link_flags+=(--defsym=localeconv=ps5_localeconv --version-script "$work/link/localeconv-local.map")
fi
# Name lookup: the platform layer's getaddrinfo is a stub that always fails (its libc.c), and the online server
# could not be found. src/net_ps5.c has the title's own: the console's resolver, then DNS queries of its own.
kept=()
for flag in "${radv_link_flags[@]}"; do
    case $flag in --defsym=getaddrinfo=*|--defsym=freeaddrinfo=*|--defsym=opendir=*) ;; *) kept+=("$flag") ;; esac
done
radv_link_flags=("${kept[@]}" --defsym=getaddrinfo=ps5net_getaddrinfo --defsym=freeaddrinfo=ps5net_freeaddrinfo
    --defsym=opendir=ps5_title_opendir)  # relative folders from the title's folder (src/paths.c)
experimental=()
[[ -f $sdk/target/lib/libc++experimental.a ]] && experimental=("$sdk/target/lib/libc++experimental.a")
# libc names no module a title loads exports: ps5/src/shims.c answers each as ps5dl_<name>.
shims=(isatty getresuid getresgid dl_iterate_phdr fchown fork vfork setsid pathconf getnameinfo gai_strerror lstat realpath)
{ printf '{\n    local:\n'; printf '        %s;\n' "${shims[@]}"; printf '};\n'; } > "$work/link/shims-local.map"
for name in "${shims[@]}"; do
    radv_link_flags+=("--defsym=$name=ps5dl_$name")
done
radv_link_flags+=(--version-script "$work/link/shims-local.map")
# exit() and _Exit() close the title through the shell (src/shims.c): the system call itself is refused.
radv_link_flags+=(--wrap=exit --wrap=_Exit)
# stat() and the calls below take a relative path from the title's folder (src/shims.c, src/paths.c): a title
# has no working directory, and the console refuses a relative path.
radv_link_flags+=(--wrap=stat)
for name in fopen mkdir remove rename; do   # the ones the runtime calls (src/paths.c)
    radv_link_flags+=("--wrap=$name")
done
# abort() prints a backtrace first (src/shims.c).
radv_link_flags+=(--wrap=abort)
# The build's stamp, which the console layer logs as the title starts: which build the console is really running.
patch_id=$( (sha256sum "$ps5/patches/runtime.patch" 2>/dev/null || echo none) | cut -c1-12)
stamp="built $(date -u '+%Y-%m-%d %H:%M UTC'), runtime.patch $patch_id, kit $(cat "$ps5/KIT_VERSION" 2>/dev/null || echo dev)"
printf 'const char ps5_build_stamp[] = "%s";\n' "$stamp" > "$work/link/build_stamp.c"
cc -std=c11 -O2 -c "$work/link/build_stamp.c" -o "$work/link/obj/build_stamp.o"
echo "link-title.sh: $stamp"
link_elf() {
    "$sdk/bin/prospero-lld" "${radv_linker_script[@]}" --eh-frame-hdr "${radv_link_flags[@]}" \
        --version-script "$native/app-symbols.map" --exclude-libs=ALL \
        -e _start -o "$work/link/llvm-pie.elf" \
        "$work/link/obj/app_crt.o" "$work/link/obj/build_stamp.o" "$@" --start-group "${objects[@]}" "${experimental[@]}" --end-group \
        "$work/link/stubs/libSceAgc.so" "$work/link/stubs/libSceAgcDriver.so" "${own_stubs[@]}" \
        "${radv_link_inputs[@]}" \
        --as-needed "$sdk"/target/lib/*.so
}
link_elf
# clang references a TLS init hook (_ZTH<variable>) weakly for every `extern thread_local`; answered with no-ops.
mapfile -t tls_hooks < <("$sdk/bin/llvm-nm" -D --undefined-only "$work/link/llvm-pie.elf" |
    awk '{ sub(/@.*/, "", $NF); print $NF }' | grep '^_ZTH' | sort -u || true)
if [[ ${#tls_hooks[@]} -gt 0 ]]; then
    printf 'void %s(void) {}\n' "${tls_hooks[@]}" > "$work/link/tls_hooks.c"
    cc -std=c11 -O2 -c "$work/link/tls_hooks.c" -o "$work/link/obj/tls_hooks.o"
    link_elf "$work/link/obj/tls_hooks.o"
fi
if $platform_has_localeconv && grep -q " U localeconv$" <<<"$("$sdk/bin/llvm-nm" "$work/link/llvm-pie.elf" 2>/dev/null)"; then
    echo "link-title.sh: localeconv is not bound to the platform layer's ps5_localeconv" >&2
    exit 1
fi
# A title loads neither libkernel_sys's exports nor libScePosixForWebKit's: an import only their stubs define
# links, and is null at run time (its first call jumps to address 0). Refused here, not on the console.
null_imports=$(comm -23 \
    <("$sdk/bin/llvm-nm" -D --undefined-only "$work/link/llvm-pie.elf" | awk '$1 == "U" || $1 == "w" { sub(/@.*/, "", $2); print $2 }' | sort -u) \
    <(for library in "$sdk"/target/lib/*.so "$work/link/stubs/libSceAgc.so" "$work/link/stubs/libSceAgcDriver.so" "${own_stubs[@]}"; do
        case ${library##*/} in libkernel_sys.so | libScePosixForWebKit.so) continue ;; esac
        "$sdk/bin/llvm-nm" -D --defined-only "$library" 2>/dev/null | awk '{ print $NF }'
    done | sort -u))
if [[ -n $null_imports ]]; then
    echo "link-title.sh: imports that no module a title loads exports (null at run time): ${null_imports//$'\n'/ }" >&2
    echo "link-title.sh: guard them for SR_PS5 in the runtime, or add a ps5dl_ shim (ps5/src/shims.c)" >&2
    exit 1
fi
"$tool" link --in "$work/link/llvm-pie.elf" --out "$work/eboot.elf.new" \
    --stub-dir "$sdk/target/lib" --stub "$work/link/stubs/libSceAgc.so" \
    --stub "$work/link/stubs/libSceAgcDriver.so" "${own_stub_args[@]}" --module-sdk 0x02000009 \
    --companion-sdk 0x08050001 --file-name eboot.elf

# The title folder
title_id=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["titleId"])' "$param")
app="$repo/dist/$title_id"
mkdir -p "$app/sce_sys" "$app/sce_module" "$app/licenses"
"$tool" self --sign --in "$work/eboot.elf.new" --out "$app/eboot.bin" --magic 0x1D3D154F
"$tool" self --inspect --file "$app/eboot.bin" > /dev/null
cp "$param" "$app/sce_sys/param.json"
for asset in icon0.png pic0.dds pic1.dds snd0.at9; do
    [[ -f $ps5/sce_sys/$asset ]] && cp "$ps5/sce_sys/$asset" "$app/sce_sys/$asset"
done
# no icon0.png of its own: the fan-made icon the other versions use (setup/icon.png, 512 x 512 PNG, credited
# in the README), which is what the PS5 wants for icon0.png
[[ -f $app/sce_sys/icon0.png || ! -f $repo/setup/icon.png ]] || cp "$repo/setup/icon.png" "$app/sce_sys/icon0.png"
(cd "$vulkan/runtime" && sha256sum --check --strict --quiet libc.prx.sha256)
cp "$vulkan/runtime/libc.prx" "$app/sce_module/libc.prx"
mv "$work/eboot.elf.new" "$work/eboot.elf"
mkdir -p "$repo/build"
cp "$work/link/llvm-pie.elf" "$repo/build/ps5-last-game.elf"   # for ps5/tools/symbolize.sh
cp "$vulkan/LICENSE" "$app/licenses/PS5_Vulkan-LICENSE.txt"
cp "$ps5/VENDORED.md" "$app/licenses/PS5-port-VENDORED.md"
[[ -f $repo/LICENSE ]] && cp "$repo/LICENSE" "$app/licenses/sonic-riders-recomp-LICENSE.txt"
cp "$ps5/PLAYERS.md" "$app/README.txt"
# This folder is yours: eboot.bin holds game code translated from your disc. It must not carry a disc image or
# saves either if it ever leaves your console (it should not: see ps5/README.md).
if compgen -G "$app/*.[iI][sS][oO]" >/dev/null; then
    echo "link-title.sh: note: dist/$title_id has a disc image in it" >&2
fi
# The console starts only an executable eboot.bin (and libc.prx): without the bits it shows CE-107750-0.
chmod -R 777 "$app"
touch "$target"   # what ninja expects the link to have produced
size=$(stat -c %s "$app/eboot.bin")
printf '==> %s: %s (eboot.bin %s bytes)\n' "$title_id" "$app" "$size"
