#!/usr/bin/env bash
# Sonic Riders for the PlayStation 5 (from the Brawl Recompiled port) - name the functions in the last abort() backtrace of a klog recording.
#
#   bash ps5/tools/symbolize.sh [klog.txt] [eboot ELF]
#
# The game prints "abort() called; backtrace (main is at 0x...)" and one address per frame (src/shims.c). The
# console loads eboot.bin where it likes, so main's address there, against main's address in the linked ELF
# (build/ps5-last-game.elf, which the link step keeps), gives the offset to take off before looking each one up.
# SPDX-License-Identifier: MIT
set -euo pipefail
ps5=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
root=$(dirname "$ps5")
klog=${1:-$root/klog/latest.txt}
elf=${2:-$root/build/ps5-last-game.elf}
[[ -f $klog ]] || { echo "symbolize.sh: no $klog" >&2; exit 2; }
[[ -f $elf ]] || { echo "symbolize.sh: no $elf (build the game first)" >&2; exit 2; }
nm=$(command -v llvm-nm || command -v nm)
symbolizer=$(command -v llvm-symbolizer || true)

# The last report in the recording: a backtrace (abort() through eboot.bin) or a stack scan (any stop).
block=$(awk '/abort\(\) called; backtrace|stack scan after/ { buf = $0 "\n"; on = 1; next } on && /end of backtrace|end of stack scan/ { last = buf; on = 0; next } on { buf = buf $0 "\n" } END { printf "%s", (on ? buf : last) }' "$klog")
[[ -n $block ]] || { echo "symbolize.sh: no backtrace or stack scan in $klog" >&2; exit 1; }
scan=0
grep -q "stack scan after" <<<"$block" && scan=1
# "main is at 0x514880", or (builds before 2026-11-11) "main is at 514880": the console's %p prints no 0x.
runtime_main=$(sed -n 's/.*main is at \(0x\)\{0,1\}\([0-9a-fA-F][0-9a-fA-F]*\).*/0x\2/p' <<<"$block" | head -1)
echo "Reading $(basename "$elf") ($(( $(stat -c %s "$elf") / 1048576 )) MB): this can take a minute..."
# Whole outputs are read (no early exit, no head): with pipefail, a lookup tool cut off mid-output by SIGPIPE made the
# script stop without a word on the game's large ELF.
link_main=0x$("$nm" "$elf" | awk '!found && $3 == "main" && ($2 == "T" || $2 == "t") { print $1; found = 1 }')
[[ -n $runtime_main && $link_main != 0x ]] || { echo "symbolize.sh: cannot find main's address" >&2; exit 1; }
delta=$(( runtime_main - link_main ))
echo "main: $runtime_main on the console, $link_main in $(basename "$elf") (offset $(printf '0x%x' "$delta"))"
mapfile -t frames < <(grep -o '#[0-9]* 0x[0-9a-fA-F]*' <<<"$block" || true)
(( ${#frames[@]} )) || { echo "symbolize.sh: the report lists no addresses" >&2; exit 1; }
addresses=()
for entry in "${frames[@]}"; do
    frame=${entry%% *}
    address=${entry##* }
    # A return address points after its call (past the end of the function, when the call never returns, as an
    # abort() does): one byte back is inside the call, as debuggers look it up.
    back=$([[ $frame == "#00" ]] && echo 0 || echo 1)
    local=$(( address - delta - back ))
    (( local > 0 )) || local=0  # below the ELF: not one of its addresses (looked up as nothing)
    addresses+=("$(printf '0x%x' "$local")")
done
# All the addresses in one run of the lookup tool (loading the game's debug information once).
if [[ -n $symbolizer ]]; then
    mapfile -t names < <("$symbolizer" --obj="$elf" --demangle --functions=linkage --no-inlines "${addresses[@]}" | awk 'NR % 3 == 1')
else
    mapfile -t names < <(addr2line -f -C -e "$elf" "${addresses[@]}" | awk 'NR % 2 == 1')
fi
previous=
shown=0
for i in "${!frames[@]}"; do
    name=${names[$i]:-??}
    # A stack scan also finds words that only look like addresses: keep what names a function, once in a row.
    if (( scan )); then
        [[ $name == "??" || -z $name ]] && continue
        [[ $name == "$previous" ]] && continue
        previous=$name
    fi
    printf '%s %s  %s\n' "${frames[$i]%% *}" "${addresses[$i]}" "$name"
    shown=$(( shown + 1 ))
done
(( shown )) || echo "symbolize.sh: none of the ${#frames[@]} addresses is in $(basename "$elf"): is it the build that crashed?"
