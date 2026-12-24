#!/bin/sh
# Riders Rebuilt on Linux and the Mac, for launchers such as RecompLauncher (recomplauncher.json):
#   RidersRebuilt.sh --prepare [--iso=IMAGE]   builds the game (no questions, "progress 0.4 text" lines)
#   RidersRebuilt.sh [--play]                  starts it
# By hand, use the installer beside this file instead (README-FIRST.txt).
cd "$(dirname "$0")" || exit 1
prepare="" iso=""
for a in "$@"; do
    case "$a" in
        --prepare) prepare=1 ;;
        --iso=*) iso=${a#--iso=} ;;
    esac
done
mac=""
[ "$(uname -s)" = Darwin ] && mac=1
if [ -z "$prepare" ]; then
    if [ ! -f "Sonic Riders.sh" ]; then
        echo "The game is not built yet: run the setup first."
        exit 1
    fi
    exec /bin/sh "./Sonic Riders.sh"
fi
py=python3
[ -n "$mac" ] && py=/usr/bin/python3
if ! command -v "$py" >/dev/null 2>&1; then
    echo "Python 3 was not found. Install it with your system's package manager, then set up again."
    exit 1
fi
if [ -n "$mac" ]; then
    exec "$py" tools/setup_mac.py --for mac --yes --prepare --iso="$iso"
fi
exec "$py" -I tools/setup_linux.py --yes --prepare --iso="$iso"
