#!/usr/bin/env bash
# Sonic Riders for the PlayStation 5 - put dist/PPSA99280/ (and your disc image) on the console over FTP.
#
#   bash ps5/tools/upload.sh [PS5_IP] [--iso /path/to/SonicRiders.iso]
#
# Needs lftp (sudo apt install lftp) and the console's FTP server (ftpsrv, port 2121; PS5_FTP_PORT changes it).
# Uploads what changed into /data/homebrew/PPSA99280/ and never deletes anything there (saves, settings, the
# disc image and the logs stay). eboot.bin and sce_module/libc.prx are set to 777: without it the console shows
# CE-107750-0. The disc image goes once (1.4 GB): a later run with --iso skips it when the size matches.
# SPDX-License-Identifier: MIT
set -euo pipefail
ps5=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
root=$(dirname "$ps5")
# shellcheck source=/dev/null
source "$ps5/tools/ps5host.sh"
host= iso=
while [[ $# -gt 0 ]]; do
    case $1 in
    --iso) iso=$2; shift ;;
    *) host=$1 ;;
    esac
    shift
done
host=${host:-$(ps5_host "$root")}
[[ -n $host ]] || { echo "upload.sh: give the PS5's IP address (or set PS5_HOST)" >&2; exit 2; }
command -v lftp >/dev/null || { echo "upload.sh: needs lftp (sudo apt install lftp)" >&2; exit 2; }
port=${PS5_FTP_PORT:-2121}
title=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["titleId"])' "$ps5/sce_sys/param.json")
src=$root/dist/$title
[[ -f $src/eboot.bin ]] || { echo "upload.sh: no $src/eboot.bin: build it first (bash ps5/tools/build-ps5.sh)" >&2; exit 2; }
dst=/data/homebrew/$title
commands="set net:max-retries 2; set net:timeout 20; mkdir -p -f $dst; mirror -R --only-newer --no-perms --verbose=1 '$src' '$dst';"
commands+=" chmod 777 $dst/eboot.bin; chmod 777 $dst/sce_module/libc.prx;"
# the optional files (Running Shoes models and animations, effects, achievement pictures), when this folder has them
while IFS= read -r extra; do
    [[ $extra == */* ]] && commands+=" mkdir -p -f \"$dst/${extra%/*}\";"
    commands+=" put \"$root/$extra\" -o \"$dst/$extra\";"  # a picture's name may hold a '
done < <(python3 "$root/tools/extra_files.py" "$root" | tr -d '\r')
if [[ -n $iso ]]; then
    [[ -f $iso ]] || { echo "upload.sh: no disc image at $iso" >&2; exit 2; }
    size=$(stat -c %s "$iso")
    remote=$(lftp -p "$port" -e "set net:max-retries 2; cls -l --size $dst/SonicRiders.iso; quit" "$host" 2>/dev/null | awk '{print $1}' | head -1 || true)
    if [[ $remote == "$size" ]]; then
        echo "upload.sh: SonicRiders.iso is already on the console"
    else
        echo "upload.sh: uploading the disc image ($(( size / 1048576 )) MB): a few minutes"
        commands+=" put '$iso' -o $dst/SonicRiders.iso;"
    fi
fi
echo "upload.sh: $src -> ftp://$host:$port$dst"
lftp -p "$port" -e "$commands quit" "$host"
echo "upload.sh: done. Start Sonic Riders from the home screen (ShadowMountPlus lists /data/homebrew)."
