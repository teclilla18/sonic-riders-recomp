#!/usr/bin/env bash
# Sonic Riders for the PlayStation 5 - back up or restore your saves over FTP.
#
#   bash ps5/tools/saves.sh backup  [PS5_IP]            the card and settings into a dated folder here
#   bash ps5/tools/saves.sh restore BACKUP [PS5_IP]     put a backup folder, or one card_a.raw, back on the console
#   bash ps5/tools/saves.sh list                        the backups made so far
#
# The game keeps your memory card in /data/homebrew/PPSA99280/saves/card_a.raw and its options in settings.ini
# next to the game. card_a.raw is the same file the PC, Linux and Switch versions write (their saves/ folder), so
# a card moves between them: restore one from the PC with  saves.sh restore /path/to/saves/card_a.raw
# Backups go to ~/sonicriders-ps5/save-backups/ (SR_PS5_BACKUPS changes it). Restore with the game closed: the game
# writes its card back when it saves. A restore makes a backup of what it replaces first.
# Needs lftp (sudo apt install lftp) and the console's FTP server (ftpsrv, port 2121; PS5_FTP_PORT changes it).
# SPDX-License-Identifier: MIT
set -euo pipefail
ps5=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
root=$(dirname "$ps5")
# shellcheck source=/dev/null
source "$ps5/tools/ps5host.sh"
usage() { sed -n '4,6p' "${BASH_SOURCE[0]}" | sed 's/^#  *//' >&2; exit 2; }
cmd=${1:-}
[[ -n $cmd ]] || usage
shift
backups=${SR_PS5_BACKUPS:-$HOME/sonicriders-ps5/save-backups}
title=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["titleId"])' "$ps5/sce_sys/param.json")
dst=/data/homebrew/$title
port=${PS5_FTP_PORT:-2121}

need_host() {
    host=${1:-$(ps5_host "$root")}
    [[ -n $host ]] || { echo "saves.sh: give the PS5's IP address (or set PS5_HOST)" >&2; exit 2; }
    command -v lftp >/dev/null || { echo "saves.sh: needs lftp (sudo apt install lftp)" >&2; exit 2; }
}

backup() {
    local out
    out=$backups/$(date +%Y-%m-%d_%H%M%S)
    mkdir -p "$out/saves"
    lftp -p "$port" -e "set net:max-retries 2; set net:timeout 20; set cmd:fail-exit no;
        mirror --no-perms --verbose=0 $dst/saves '$out/saves'; get $dst/settings.ini -o '$out/settings.ini'; quit" \
        "$host" >/dev/null 2>&1 || true
    if [[ -f $out/saves/card_a.raw ]]; then
        echo "saves.sh: backed up to $out ($(du -sh "$out" | cut -f1))"
    else
        rmdir "$out/saves" 2>/dev/null || true
        [[ -f $out/settings.ini ]] || rmdir "$out" 2>/dev/null || true
        echo "saves.sh: no card on the console yet ($dst/saves/card_a.raw): nothing saved so far, or the FTP server is off"
        return 1
    fi
}

case $cmd in
backup)
    need_host "${1:-}"
    backup
    ;;
restore)
    from=${1:-}
    [[ -n $from ]] || usage
    need_host "${2:-}"
    if [[ -d $from ]]; then
        card=$from/saves/card_a.raw
        [[ -f $card ]] || card=$from/card_a.raw
        settings=$from/settings.ini
    else
        card=$from settings=
    fi
    [[ -f $card ]] || { echo "saves.sh: no card_a.raw in $from" >&2; exit 2; }
    size=$(stat -c %s "$card")
    (( size >= 65536 )) || { echo "saves.sh: $card is $size bytes: not a memory card image" >&2; exit 2; }
    echo "saves.sh: keeping a copy of what the console has now first"
    backup || true
    commands="set net:max-retries 2; set net:timeout 20; mkdir -p -f $dst/saves; put '$card' -o $dst/saves/card_a.raw;"
    [[ -n $settings && -f $settings ]] && commands+=" put '$settings' -o $dst/settings.ini;"
    lftp -p "$port" -e "$commands quit" "$host"
    echo "saves.sh: restored $card$([[ -n $settings && -f $settings ]] && echo " and settings.ini"). Start the game."
    ;;
list)
    ls -1 "$backups" 2>/dev/null || echo "saves.sh: no backups yet ($backups)"
    ;;
*)
    usage
    ;;
esac
