#!/usr/bin/env python3
"""Wrap the macOS game build into a double-click app: "Riders Rebuilt.app".

    python3 tools/make_mac_game_app.py [--exe build/host-mac/sonicriders] [--out ~/Desktop] [--data "~/Riders Rebuilt"]

The app holds the program built on this Mac from the player's own disc, so it is game-derived: never publish it.
Opening it runs the game in the data folder (saves, settings, mods, texture packs and the disc image live there; the
home folder is used because Documents/Desktop would make macOS ask for permission). With no .iso there it says so and
opens the folder. SDL2 comes from Homebrew (brew install sdl2). Signed ad hoc. Docs: docs/notes/ios.md "macOS game".
"""
import argparse
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
APP_NAME = "Riders Rebuilt.app"

INFO_PLIST = """<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>CFBundleExecutable</key><string>RidersRebuilt</string>
	<key>CFBundleIdentifier</key><string>net.srnative.sonicriders.mac</string>
	<key>CFBundleName</key><string>Riders Rebuilt</string>
	<key>CFBundleDisplayName</key><string>Riders Rebuilt</string>
	<key>CFBundleIconFile</key><string>AppIcon</string>
	<key>CFBundlePackageType</key><string>APPL</string>
	<key>CFBundleShortVersionString</key><string>%(version)s</string>
	<key>CFBundleVersion</key><string>%(version)s</string>
	<key>LSMinimumSystemVersion</key><string>13.0</string>
	<key>LSApplicationCategoryType</key><string>public.app-category.racing-games</string>
	<key>NSHighResolutionCapable</key><true/>
	<key>GCSupportsControllerUserInteraction</key><true/>
</dict>
</plist>
"""

LAUNCH = r"""#!/bin/zsh
# Riders Rebuilt (macOS): run the game in its data folder (tools/make_mac_game_app.py)
DATA=%(data)s
mkdir -p "$DATA" && cd "$DATA" || exit 1
setopt null_glob
discs=( *.iso )
if (( ${#discs} == 0 )); then
  /usr/bin/osascript -e 'display dialog "Copy your own Sonic Riders (USA) disc image (.iso) into the Riders Rebuilt folder, then open the game again." buttons {"OK"} default button 1 with title "Riders Rebuilt"' >/dev/null
  /usr/bin/open "$DATA"
  exit 0
fi
exec "${0:A:h}/sonicriders" "$DATA/${discs[1]}"
"""


def version():
    try:
        return subprocess.run(["git", "describe", "--tags", "--match", "v*", "--abbrev=0"], cwd=ROOT, capture_output=True,
                              text=True).stdout.strip().lstrip("v") or "0.0.0"
    except OSError:
        return "0.0.0"


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--exe", default=os.path.join(ROOT, "build/host-mac/sonicriders"))
    ap.add_argument("--out", default="~/Desktop", help="folder the app goes into (default the Desktop)")
    ap.add_argument("--data", default="~/Riders Rebuilt", help="the game's data folder (default ~/Riders Rebuilt)")
    a = ap.parse_args()
    exe = os.path.abspath(os.path.expanduser(a.exe))
    if not os.path.isfile(exe):
        sys.exit("make_mac_game_app: %s not found (build first: configure.py --toolchain mac, ninja)" % exe)
    out = os.path.abspath(os.path.expanduser(a.out))
    app = os.path.join(out, APP_NAME)
    work = os.path.join(ROOT, "build", "mac-game-app")
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    tmp = os.path.join(work, APP_NAME)
    macos, res = os.path.join(tmp, "Contents", "MacOS"), os.path.join(tmp, "Contents", "Resources")
    os.makedirs(macos)
    os.makedirs(res)
    with open(os.path.join(tmp, "Contents", "Info.plist"), "w") as f:
        f.write(INFO_PLIST % {"version": version()})
    shutil.copy2(exe, os.path.join(macos, "sonicriders"))
    data = a.data if a.data.startswith("~/") else os.path.abspath(a.data)
    data_sh = '"$HOME/%s"' % data[2:] if data.startswith("~/") else "'%s'" % data
    launch = os.path.join(macos, "RidersRebuilt")
    with open(launch, "w") as f:
        f.write(LAUNCH % {"data": data_sh})
    os.chmod(launch, 0o755)
    shutil.copy2(os.path.join(ROOT, "tools", "auto_update.py"), os.path.join(res, "auto_update.py"))  # updates that install themselves (update_check.c)
    import build_mac_launcher
    build_mac_launcher.icns(res, work)
    subprocess.check_call(["codesign", "--force", "--deep", "--sign", "-", tmp])
    if os.path.exists(app):
        shutil.rmtree(app)
    shutil.move(tmp, app)
    print("made %s (data folder %s)" % (app, os.path.expanduser(data)))


if __name__ == "__main__":
    main()
