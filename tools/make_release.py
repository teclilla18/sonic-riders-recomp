#!/usr/bin/env python3
"""Make the release zip: the committed source plus the setup tool, nothing else.

  python tools/make_release.py --version v0.2.0 [--flavor switch|pc|android|source] [--ref HEAD] [--out build/release]

Flavors (one download per platform, for players):
  switch  SonicRiders-Switch-Setup-<version>.zip: "Install Sonic Riders (Switch).exe" (the launcher in installer
          mode) + "Install Sonic Riders (Switch) - command line.bat" + README-FIRST.txt
  pc      SonicRiders-PC-Setup-<version>.zip: SonicRidersLauncher.exe (built here by tools/build_launcher.py
          from the committed launcher source) + "Install Sonic Riders (PC).bat" + README-FIRST.txt
  android SonicRiders-Android-Setup-<version>.zip: "Install Sonic Riders (Android).exe" (installer mode) +
          "Install Sonic Riders (Android) - command line.bat" + README-FIRST.txt
  ps5     SonicRiders-PS5-Setup-<version>.zip: "Install Sonic Riders (PS5).exe" (installer mode) + "Install Sonic
          Riders (PS5) - command line.bat" + README-FIRST.txt: built in Ubuntu under WSL (ps5/tools), for a
          jailbroken PS5
  linux   SonicRiders-Linux-Setup-<version>.zip: "Install Sonic Riders (Linux).sh" (SonicRidersSetup.sh) +
          README-FIRST.txt, for Linux PCs and the Steam Deck (tools/setup_linux.py)
  ios     SonicRiders-iOS-Setup-<version>.zip: "Sonic Riders Launcher.app" (built here, on a Mac, by
          tools/build_mac_launcher.py from the committed source) + "START HERE (Mac).html" + "Install Sonic
          Riders (iOS).command" (Terminal fallback) + README-FIRST.txt, for iPhone / iPad, built on the player's
          Mac (tools/setup_mac.py; no .ipa can be published)
  mac     SonicRiders-Mac-Setup-<version>.zip: "Install Riders Rebuilt (Mac).command" (tools/setup_mac.py --for mac:
          the game for the Mac itself, "Riders Rebuilt.app" on the Desktop) + README-FIRST.txt + the extras
  source  sonic-riders-recomp-<version>-<commit>.zip: the tree as is (SonicRidersSetup.bat asks)

The zip holds every file tracked in git at REF (default HEAD) under one top folder, plus a VERSION
file (version and commit, logged by the port at startup). Each file goes
through the same check as the pre-commit hook and CI (tools/check_no_game_data.py); if any file is
refused, no zip is written. Windows scripts (.bat, .ps1, .cmd) get CRLF line endings.
Uncommitted changes are not included; the script warns when the working tree differs from REF.
"""
import argparse
import os
import subprocess
import sys
import time
import stat
import zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import check_no_game_data as guard  # noqa: E402

CRLF_EXTS = (".bat", ".cmd", ".ps1")


def git(*args):
    return subprocess.run(("git",) + args, capture_output=True, check=True).stdout


PLAT = {"switch": ("Switch", "switch"), "pc": ("PC", "pc"), "android": ("Android", "android"), "linux": ("Linux", "linux"),
        "ios": ("iOS", "ios"), "mac": ("Mac", "mac"), "switch2": ("Switch2", "switch2"), "ps5": ("PS5", "ps5")}


def launcher(flavor):
    plat, target = PLAT[flavor]
    lines = [
        "@echo off",
        "rem Sonic Riders native port: builds the %s version from your own disc image (see README-FIRST.txt)" % plat,
        'powershell -NoProfile -ExecutionPolicy Bypass -File "%%~dp0setup\\setup.ps1" -Target %s %%*' % target,
        # keep setup's exit code for unattended runs (tools/sandbox_test.py sets SR_NOPAUSE=1)
        "set SR_SETUP_RC=%ERRORLEVEL%",
        "echo.",
        "if not defined SR_NOPAUSE pause",
        "exit /b %SR_SETUP_RC%",
    ]
    return ("\r\n".join(lines) + "\r\n").encode()


IOS_COMMAND = """#!/bin/sh
# Sonic Riders native port: builds the iPhone / iPad app on this Mac from your disc image (README-FIRST.txt)
cd "$(dirname "$0")" || exit 1
if [ ! -d /Applications/Xcode.app ]; then
  echo "Xcode is needed: install it from the App Store (free), open it once, then run this again."
  printf "Press Return to close. "; read -r _; exit 1
fi
DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer /usr/bin/python3 tools/setup_mac.py "$@"
rc=$?
echo
[ -n "$SR_NOPAUSE" ] || { printf "Press Return to close. "; read -r _; }
exit $rc
"""


def readme_first(flavor, version):
    if flavor == "switch2":
        return ("Sonic Riders %s - Nintendo Switch 2 (native homebrew)\r\n"
                "\r\n"
                "No game files are included: the game is built on your PC from your own Sonic Riders (USA) disc image\r\n"
                "(.iso, or Dolphin's .rvz). Windows 10/11, internet, and 8 GB free the first time.\r\n"
                "\r\n"
                "1. Extract this whole ZIP (right-click > Extract All). Don't run it from inside the ZIP.\r\n"
                "2. Put your Switch 2 SD card in this PC.\r\n"
                "3. Double-click \"Install Sonic Riders (Switch2).exe\".\r\n"
                "4. Select your disc image, pick the SD card, tick the shader compiler licence, press BUILD AND INSTALL.\r\n"
                "   Optional: add a texture pack. The first build takes 10-30 minutes.\r\n"
                "5. Put the SD card back. Hold R while starting any game to open the homebrew menu, then pick Sonic Riders.\r\n"
                "\r\n"
                "Updating later: open the same installer and press UPDATE NOW. Saves, settings and texture packs are kept.\r\n"
                "The game lives in /switch/sonicriders-switch2/ (separate from the original Switch version).\r\n"
                "In the game, hold Minus for the settings menu; Quit Game returns to the homebrew menu.\r\n"
                "Command line: Install Sonic Riders (Switch2) - command line.bat -Iso <image> -Sd <SD card> -Yes -AcceptAndroidSdkLicense\r\n"
                "\r\n"
                "Guide with pictures: https://teclilla18.github.io/sonic-riders-recomp/install-switch2.html\r\n"
                "Problems? Attach sonicriders.log from the game folder to an issue. Never share your disc image, saves or keys.\r\n" % version).encode()
    if flavor == "ps5":  # compact, like the Switch 2's: the steps the installer's own page follows
        return ("Sonic Riders %s - PlayStation 5 (jailbroken; homebrew title PPSA99280)\r\n"
                "\r\n"
                "No game files are included: the game is built on your PC from your own Sonic Riders (USA) disc image\r\n"
                "(.iso, or Dolphin's .rvz). Windows 10/11, internet, and 8 GB free the first time. No Linux or WSL needed.\r\n"
                "\r\n"
                "1. Extract this whole ZIP (right-click > Extract All). Don't run it from inside the ZIP.\r\n"
                "2. On the PS5, run your jailbreak (kstuff or etaHEN), ShadowMountPlus and an FTP server (ftpsrv, port 2121).\r\n"
                "3. Double-click \"Install Sonic Riders (PS5).exe\".\r\n"
                "4. Select your disc image and an output folder (or keep the default). To also install it on the PS5, tick\r\n"
                "   sending and pick your PS5 (Find looks for it, or type its IP address). Tick the shader compiler\r\n"
                "   licence and press BUILD AND INSTALL. The first build takes 10-40 minutes; updates take minutes.\r\n"
                "5. Not sent? Copy the PPSA99280 folder from the output folder to /data/homebrew/ on the PS5. Then start\r\n"
                "   Sonic Riders from the PS5's home screen (ShadowMountPlus lists /data/homebrew/PPSA99280).\r\n"
                "\r\n"
                "Updating later: run the new version's installer the same way. Saves and settings on the console are kept.\r\n"
                                "In the game, press the touch pad for the settings menu. Online: Mode Select > Online.\r\n"
                "Command line: Install Sonic Riders (PS5) - command line.bat -Iso <image> [-Out <folder>] [-Ps5Ip <PS5 address>] -Yes -AcceptAndroidSdkLicense\r\n"
                "\r\n"
                "Guide: docs/install-ps5.md in this folder.\r\n"
                "Problems? Attach setup.log, or sonicriders.log from the game folder, to an issue. Never share your disc image or the build.\r\n"
                % version).encode()
    if flavor == "linux":
        return readme_linux(version)
    if flavor == "ios":
        return readme_ios(version)
    if flavor == "mac":
        return readme_mac(version)
    common = [
        "Sonic Riders native port %s - unofficial fan project, not affiliated with SEGA or Nintendo." % version,
        "",
        "This download contains NO game files. You need your own Sonic Riders (USA) disc image:",
        "GXEE8P, revision 0: a clean full .iso (1,459,978,240 bytes), or Dolphin's .rvz (the setup converts it to .iso by itself). The setup checks it.",
        "",
        "The setup runs on a 64-bit Windows 10 (version 1803 or newer) or Windows 11 PC, with about 4 GB",
        "free and internet the first time. Nothing else to install: it downloads its own build tools.",
        "",
    ]
    if flavor == "switch":
        body = [
            "PLAY ON A NINTENDO SWITCH (custom firmware + Homebrew Menu; 30 fps at stock clocks, overclock for 60)",
            "",
            "1. Extract this whole zip to a folder (for example C:\\SonicRiders). Its path must use only",
            "   English letters and digits (not your Downloads folder if your Windows user name has accents).",
            "2. Put your Switch's SD card in the PC.",
            '3. Double-click "Install Sonic Riders (Switch).exe". If Windows warns, click More info > Run anyway.',
            "   In its window pick your disc image and your SD card (and, if you like, your own icon or a",
            "   HOME-screen icon), then press BUILD AND INSTALL. The first run takes 10-30 minutes.",
            '   (The same setup in a command window: "Install Sonic Riders (Switch) - command line.bat".)',
            "4. Eject the SD card, put it in the Switch, hold R while starting any game to open the",
            "   Homebrew Menu, and start Sonic Riders.",
            "",
            "In game: hold Minus for the settings menu (widescreen, FPS counter, controllers, screenshots).",
            "Online play is not available on the Switch in this version (offline play works as before).",
        ]
    elif flavor == "android":
        body = [
            "PLAY ON AN ANDROID PHONE (64-bit, Android 11 or newer, Vulkan; tested on a Galaxy S23 Ultra)",
            "",
            "The game is built on this PC from your disc image and installed on the phone over a USB cable.",
            "",
            "On the phone, once: turn on USB debugging.",
            "  Settings > About phone > Software information > tap Build number 7 times (Developer options),",
            "  then Settings > Developer options > USB debugging: on.",
            "",
            "1. Extract this whole zip to a folder you'll keep (for example C:\\SonicRiders). Its path must use",
            "   only English letters and digits. Install updates from this same PC: it keeps the signing key.",
            "2. Connect the phone with a USB cable, unlock it, and choose File transfer if it asks.",
            '3. Double-click "Install Sonic Riders (Android).exe". If Windows warns, click More info > Run anyway.',
            "   In its window pick your disc image, accept the Android SDK License and press BUILD AND INSTALL.",
            '   (The same setup in a command window: "Install Sonic Riders (Android) - command line.bat".)',
            '   When the phone asks "Allow USB debugging?", tap Allow.',
            "   The first run downloads about 1.1 GB of Android build tools (about 8 GB free needed on the PC)",
            "   and takes 20-40 minutes.",
            "4. The setup installs the game and copies your disc image (1.4 GB) to the phone.",
            "   Start Sonic Riders from the phone's app list.",
            "",
            "Controls: an on-screen stick and the whole GameCube pad (A, B, X, Y, L, R, Z, L+R, START), or any",
            "Bluetooth/USB controller. Top-left button = settings menu.",
            "Online (BETA, up to 8 players; bugs still exist): in the game, Mode Select > Online.",
            "Your saves live inside the app: uninstalling the app deletes them.",
            "",
            "Known issue: the game can crash while you record the screen (and rarely when the phone is very warm).",
        ]
    else:
        body = [
            "PLAY ON WINDOWS (no emulator: the game runs natively)",
            "",
            "Needs: a graphics card with OpenGL 3.3.",
            "",
            "1. Extract this whole zip to a folder you'll keep (for example C:\\Games\\SonicRiders). Its path",
            "   must use only English letters and digits (not under a Windows user name with accents).",
            "   The game, your saves and settings live in that folder.",
            "2. Double-click SonicRidersLauncher.exe. If Windows warns, click More info > Run anyway.",
            '   Click "Select disc...", pick your disc image and press INSTALL AND PLAY. The first run takes',
            "   10-30 minutes; after that the launcher's PLAY button starts the game.",
            "   The launcher also has the settings, mods and button remapping (Controls page).",
            '   (Without the launcher: double-click "Install Sonic Riders (PC).bat", then use the "Sonic Riders"',
            "   shortcut it makes.)",
            "",
            "Controls: a game controller works (Xbox-style; up to 4 players with more controllers).",
            "Keyboard: WASD = move, J = A, K = B, L = X, I = Y, Enter = START, U / O = L / R, P = Z,",
            "arrow keys = C-stick, T F G H = D-pad. Change them on the launcher's Controls page.",
            "Hold F1 (or the controller's Back/View button) = settings menu. F11 or Alt+Enter = fullscreen.",
            "Online (BETA, up to 8 players; bugs still exist): in the game, Mode Select > Online.",
        ]
    tail = [
        "",
        "Updating: open the app you installed with (the PC launcher, the Android installer or the Switch",
        "installer) and press See what's new > UPDATE NOW. Saves, settings and mods stay.",
        "Problems or bugs: https://github.com/teclilla18/sonic-riders-recomp/issues (attach setup.log or",
        "sonicriders.log; never attach game files).",
        "",
        "Never share your disc image or the files the setup builds from it.",
    ]
    return ("\r\n".join(common + body + tail) + "\r\n").encode()


def readme_linux(version):
    lines = [
        "Sonic Riders native port %s - unofficial fan project, not affiliated with SEGA or Nintendo." % version,
        "",
        "This download contains NO game files. You need your own Sonic Riders (USA) disc image:",
        "GXEE8P, revision 0: a clean full .iso (1,459,978,240 bytes), or Dolphin's .rvz (the setup converts it to .iso by itself). The setup checks it.",
        "",
        "PLAY ON LINUX OR THE STEAM DECK (no emulator: the game runs natively)",
        "",
        "Needs: a 64-bit Linux with Python 3, SDL2 and OpenGL 3.3 (SteamOS has all three), about 4 GB",
        "free and internet the first time. Nothing is installed into the system and no root rights are",
        "needed: the setup downloads its own build tools (and a compiler if the system has none).",
        "",
        "1. Extract this whole zip to a folder you'll keep (for example ~/Games/SonicRiders). On the Steam",
        "   Deck do this in Desktop Mode. The game, your saves and settings live in that folder.",
        '2. Double-click "Install Sonic Riders (Linux).sh" (choose Execute / Run if asked), or in a terminal:',
        "     cd ~/Games/SonicRiders && sh 'Install Sonic Riders (Linux).sh'",
        "   Pick your disc image. The first run takes 10-30 minutes.",
        '3. Start the game with "Sonic Riders" in the application menu (Games), or ./"Sonic Riders.sh".',
        "",
        *[l.replace("%s", "Add Silver and Blaze.sh") for l in SILVER_BLAZE[1:]],
        "",
        "Steam Deck Game Mode: in Desktop Mode open Steam > Games > Add a Non-Steam Game to My Library, tick",
        '"Sonic Riders" and click Add. It then starts from Game Mode with the Deck\'s controls.',
        "",
        "Controls: a game controller works (Xbox-style; up to 4 players with more controllers).",
        "Keyboard: WASD = move, J = A, K = B, L = X, I = Y, Enter = START, U / O = L / R, P = Z,",
        "arrow keys = C-stick, T F G H = D-pad.",
        "Hold F1 (or the controller's Back/View button) = settings menu. F11 or Alt+Enter = fullscreen.",
        "Online (BETA, up to 8 players; bugs still exist): in the game, Mode Select > Online.",
        "",
        "Updating: download the new version, extract it to a new folder and run the installer again.",
        "Problems or bugs: https://github.com/teclilla18/sonic-riders-recomp/issues (attach setup.log or",
        "sonicriders.log from the game folder; never attach game files).",
        "",
        "Never share your disc image or the files the setup builds from it.",
    ]
    return ("\n".join(lines) + "\n").encode()


MAC_COMMAND = """#!/bin/sh
# Riders Rebuilt: builds the game for this Mac from your disc image (README-FIRST.txt)
cd "$(dirname "$0")" || exit 1
/usr/bin/python3 tools/setup_mac.py --for mac "$@"
rc=$?
echo
[ -n "$SR_NOPAUSE" ] || { printf "Press Return to close. "; read -r _; }
exit $rc
"""


# Silver and Blaze (tools/add_characters.py), a file of its own to double-click: again and again if they like
ADD_COMMAND = """#!/bin/sh
# Riders Rebuilt: builds Silver and Blaze from your own Sonic Riders: Zero Gravity disc image
cd "$(dirname "$0")" || exit 1
/usr/bin/python3 tools/add_characters.py "$@"
rc=$?
echo
[ -n "$SR_NOPAUSE" ] || { printf "Press Return to close. "; read -r _; }
exit $rc
"""


def add_sh(setup_sh):
    """the Linux one: the setup script's own terminal handling, another program"""
    out = setup_sh.replace(b"python3 -I tools/setup_linux.py", b"python3 tools/add_characters.py")
    out = out.replace(b"# Sonic Riders setup for Linux and the Steam Deck: builds the PC version from your own disc image.",
                      b"# Riders Rebuilt: builds Silver and Blaze from your own Sonic Riders: Zero Gravity disc image.")
    out = out.replace(b"./SonicRidersSetup.sh [--iso IMAGE]", b'"./Add Silver and Blaze.sh" [IMAGE]')
    out = out.replace(b"Details: tools/setup_linux.py.", b"Details: tools/add_characters.py.")
    if out.count(b"tools/add_characters.py") != 2:
        raise SystemExit("make_release: SonicRidersSetup.sh changed: add_sh needs a look")
    return out


SILVER_BLAZE = ["", "SILVER AND BLAZE (if you own Sonic Riders: Zero Gravity, Wii, North American version)",
                'After the install, double-click "%s" and pick your Zero Gravity disc image',
                "(.rvz, .iso, .wbfs ...). They are built here in about a minute. After that you can delete that disc image:",
                "the game and later updates don't need it."]


def readme_mac(version):
    lines = [
        "Riders Rebuilt %s for Mac - unofficial fan project, not affiliated with SEGA or Nintendo." % version,
        "",
        "This download contains NO game files. You need your own Sonic Riders (USA) disc image:",
        "GXEE8P, revision 0: a clean full .iso (1,459,978,240 bytes), or Dolphin's .rvz (the setup converts it).",
        "",
        "PLAY ON THIS MAC (Apple silicon: M1 or newer; no emulator: the game runs natively)",
        "",
        "Needs: Apple's compiler (Xcode from the App Store, or in Terminal: xcode-select --install),",
        "Homebrew (brew.sh; the setup installs SDL2 and ninja with it), a few GB free and internet the",
        "first time.",
        "",
        "1. Double-click the zip and keep the folder it makes (for example in your home folder).",
        '2. Double-click "Install Riders Rebuilt (Mac).command". The first time macOS blocks it:',
        "   System Settings > Privacy & Security, scroll down: Open Anyway, then Open.",
        "   (Or in Terminal: sh, a space, drag the .command file into the window, Return.)",
        "3. Pick your disc image when asked. The first build takes 10-20 minutes.",
        '4. Play: "Riders Rebuilt.app" on your Desktop. Your saves, settings and mods are in the',
        '   "Riders Rebuilt" folder in your home folder.',
        *[l.replace("%s", "Add Silver and Blaze.command") for l in SILVER_BLAZE],
        "",
        "Frame rate on a Mac: Auto, 30 or 60 (settings menu, F1), like on phones, so the Mac stays cool.",
        "Online (BETA, up to 8 players; bugs still exist): in the game, Mode Select > Online. Races PCs,",
        "Linux / Steam Deck, Android phones, iPhone, iPad and other Macs on the same version (not Switch).",
        "",
        "Updating: download the new version, extract it to a new folder and run the .command again",
        "(a few minutes: only what changed is rebuilt). Your saves stay.",
        "",
        "iPhone / iPad: use the iOS download instead (it builds the phone app on this Mac).",
        "Problems or bugs: https://github.com/teclilla18/sonic-riders-recomp/issues (attach setup.log",
        "from this folder or sonicriders.log from ~/Riders Rebuilt; never attach game files).",
        "",
        "Never share your disc image or the files the setup builds from it.",
    ]
    return ("\n".join(lines) + "\n").encode()


def readme_ios(version):
    lines = [
        "Sonic Riders native port %s - unofficial fan project, not affiliated with SEGA or Nintendo." % version,
        "",
        "This download contains NO game files. You need your own Sonic Riders (USA) disc image:",
        "GXEE8P, revision 0: a clean full .iso (1,459,978,240 bytes), or Dolphin's .rvz (the setup converts it to .iso by itself). The setup checks it.",
        "",
        "PLAY ON IPHONE OR IPAD (iOS / iPadOS 16 or newer; no emulator: the game runs natively)",
        "",
        "The app is built on your Mac from your disc image (nobody may share a ready-made app, it would",
        "contain the game). Tested: races at 60 fps on iPhone 17 Pro, iPad Pro 11-inch (M1) and iPad (A16);",
        "iPad 7th generation (2019) plays with small dips on busy tracks.",
        "",
        "Needs: an Apple silicon Mac (M1 or newer) with Xcode (App Store, free, about 10 GB; open it once",
        "and add iOS), Homebrew (brew.sh; the setup installs two small tools with it), about 6 GB free and",
        "internet the first time. A free Apple ID is enough.",
        "",
        "1. Double-click the zip and keep the folder it makes (for example in your home folder).",
        '2. Open "START HERE (Mac).html": the first start of "Sonic Riders Launcher" needs a few clicks in',
        "   macOS, once (the launcher is free and not signed by Apple):",
        '     a. double-click "Sonic Riders Launcher";',
        '     b. a warning appears: click Done, the lower grey button (NOT the blue "Move to Trash" above it);',
        "     c. System Settings > Privacy & Security, scroll down to Security: Open Anyway;",
        '     d. "Open Sonic Riders Launcher.app?": click Open Anyway, the MIDDLE button (not the blue',
        '        "Move to Trash" on top), then Touch ID or Use Password...;',
        "     e. the launcher asks for your Downloads and Desktop folders: Allow both times.",
        "3. The launcher guides you through the rest: Get ready (Xcode, Metal Toolchain, Homebrew tools, each",
        "   with a button), Build (your disc image, optional app icon from any picture; 15-30 minutes the",
        "   first time), Install (Sideloadly step by step) and Renew (every 7 days).",
        '   Without the launcher: double-click "Install Sonic Riders (iOS).command" (same Privacy & Security',
        "   step) or in Terminal: sh, a space, drag the .command file into the window, Return.",
        "4a. With your Apple ID in Xcode: the setup installs the app and copies your disc image to the device.",
        "    First start: Settings > General > VPN & Device Management > your Apple ID > Trust.",
        "4b. Without: the app is in ~/Desktop/Sonic Riders iOS/SonicRiders.ipa. Install it with Sideloadly",
        "    (sideloadly.io) or AltStore and your Apple ID, then copy your disc image into the app: Finder >",
        "    your device > Files tab > drag the .iso (made from an .rvz: the one in the setup folder's baserom/) onto Sonic Riders; wait until the copy has finished",
        "    before opening the game. (Finder says \"The required file cannot be found\"? Click another place",
        "    in Finder's sidebar and then the device again, and drag it again.) Trust the developer as in 4a.",
        "A free Apple ID allows 3 sideloaded apps per device; remove one if the install says the maximum is reached.",
        "",
        *[l.replace("%s", "Add Silver and Blaze.command") for l in SILVER_BLAZE[1:]],
        'Or use "Silver & Blaze" in the launcher. Then install SonicRiders.ipa on the device once more; your saves stay.',
        "",
        "RENEWING EVERY 7 DAYS (free Apple ID): iOS stops opening the app 7 days after it was installed.",
        "The app file is always here on your Mac (the build before it: SonicRiders-prev.ipa, next to it):",
        "    ~/Desktop/Sonic Riders iOS/SonicRiders.ipa",
        "and \"How to renew (every 7 days).txt\" in that folder has the steps with your app's ID. Renew the SAME",
        "way you installed, or the device gets a second, empty Sonic Riders:",
        "  - Installed from the Mac: run the installer again with the device connected (y to installing, n to",
        "    copying the disc image), or in Sideloadly untick Advanced Options > \"Use automatic bundle ID\".",
        "  - Installed with Sideloadly: drag the same .ipa into Sideloadly with the same Apple ID and settings",
        "    (\"Use automatic bundle ID\" left ticked, the default).",
        "Your saves and the disc image stay on the device.",
        "",
        "Controls: touch (an on-screen stick and the whole GameCube pad: A, B, X, Y, L, R, Z, L+R, START),",
        "or a game controller (Xbox, PlayStation, MFi). The round button at the top left opens the settings menu.",
        "Online (BETA, up to 8 players; bugs still exist): in the game, Mode Select > Online.",
        "",
        "Updating: download the new version, extract it to a new folder and run the installer again.",
        "Problems or bugs: https://github.com/teclilla18/sonic-riders-recomp/issues (attach setup.log, or",
        "sonicriders.log from the app's folder (Files app > On My iPhone > Sonic Riders); never attach",
        "game files).",
        "",
        "Never share your disc image, the .ipa or the files the setup builds from it.",
    ]
    return ("\n".join(lines) + "\n").encode()


LAUNCHER_SRC = ["launcher", "tools/build_launcher.py", "tools/launcher_icon.py", "tools/make_icon.py"]


def build_launcher(ref):
    """the launcher exe, built now from the working tree, which must match REF for the launcher's files"""
    if git("diff", "--name-only", ref, "--", *LAUNCHER_SRC).strip():
        print("make_release: the launcher's files differ from %s (commit them first); no zip written." % ref)
        return None
    if subprocess.run([sys.executable, os.path.join("tools", "build_launcher.py")]).returncode:
        print("make_release: the launcher did not build; no zip written.")
        return None
    with open(os.path.join("build", "launcher", "SonicRidersLauncher.exe"), "rb") as f:
        return f.read()


MAC_LAUNCHER_SRC = ["launcher/mac", "launcher/banner.jpg", "launcher/icon_256.png", "launcher/icon_32.png",
                    "tools/build_mac_launcher.py", "tools/launcher_icon.py", "tools/make_icon.py"]
MAC_APP = "Sonic Riders Launcher.app"


def build_mac_launcher(ref):
    """the Mac launcher app, built now (on a Mac) from the working tree, which must match REF for its files;
    returns [(path inside the zip, bytes, mode)]"""
    if git("diff", "--name-only", ref, "--", *MAC_LAUNCHER_SRC).strip():
        print("make_release: the Mac launcher's files differ from %s (commit them first); no zip written." % ref)
        return None
    out = os.path.join("build", "mac-launcher")
    if subprocess.run([sys.executable, os.path.join("tools", "build_mac_launcher.py"), "--out", out]).returncode:
        print("make_release: the Mac launcher did not build (needs a Mac with Xcode); no zip written.")
        return None
    files, app = [], os.path.join(out, MAC_APP)
    for d, _, names in os.walk(app):
        for n in sorted(names):
            p = os.path.join(d, n)
            if os.path.islink(p):
                print("make_release: unexpected link in the launcher app: %s" % p)
                return None
            rel = os.path.relpath(p, out).replace(os.sep, "/")
            with open(p, "rb") as f:
                files.append((rel, f.read(), 0o755 if os.access(p, os.X_OK) else 0o644))
    return files


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--version", default="dev", help="version in the zip name (default: dev)")
    ap.add_argument("--ref", default="HEAD", help="commit to package (default: HEAD)")
    ap.add_argument("--out", default=os.path.join("build", "release"), help="output folder")
    ap.add_argument("--flavor", choices=["switch", "switch2", "pc", "android", "ps5", "linux", "ios", "mac", "source"], default="source")
    ap.add_argument("--ps5-buildkit", help="ps5: include this PS5 build kit (ps5/tools/make_buildkit.py --zip) in the zip, "
                    "as build/<its name>, where the installer finds it: players then make nothing themselves")
    ap.add_argument("--extras", default="",
                    help="folder of the maintainer's optional files that are not in git (animations, effect, models, the "
                         "boost sound, mods/User Shoes/...): every file in it goes into the zip, next to the setup, which "
                         "copies them to the game / SD card / phone. Not for the source or iOS zips.")
    args = ap.parse_args()

    root = git("rev-parse", "--show-toplevel").decode().strip()
    os.chdir(root)
    full_commit = git("rev-parse", args.ref + "^{commit}").decode().strip()
    if args.flavor in ("switch2", "ps5") and (git("status", "--porcelain").strip() or full_commit != git("rev-parse", "HEAD").decode().strip()):
        print("make_release: the %s zip requires clean source at the exact packaged HEAD; no zip written." % PLAT[args.flavor][0])
        return 1
    commit = git("rev-parse", "--short=8", args.ref + "^{commit}").decode().strip()  # a tag: its commit
    if git("status", "--porcelain", "--untracked-files=no").strip():
        print("note: the working tree has uncommitted changes; only %s (%s) is packaged" % (args.ref, commit))

    names = [n for n in git("ls-tree", "-r", "-z", "--name-only", args.ref).decode().split("\0") if n]
    files, bad = [], 0
    for n in names:
        data = git("show", "%s:%s" % (args.ref, n))
        if n != "tools/check_no_game_data.py":
            for p in guard.check(n, data):
                print("refused: %s: %s" % (n, p))
                bad += 1
        if n.lower().endswith(CRLF_EXTS):
            data = data.replace(b"\r\n", b"\n").replace(b"\n", b"\r\n")
        files.append((n, data))
    if bad:
        print("make_release: %d problem(s); no zip written." % bad)
        return 1

    # the build id the port logs at startup (configure.py prefers it to git)
    if args.flavor == "switch2":
        import json
        files.append(("SOURCE_COMMIT", (full_commit + "\n").encode()))
        deps = json.loads(git("show", args.ref + ":setup/toolchain.json"))
        metadata = {"version": args.version, "source_commit": full_commit,
                    "runtime_baseline_commit": "80304cace54ad3c138ddf3af288f27578cd6994c",
                    "accepted_baseline_build": "0d995f3def88", "higher_fps_included": True, "default_fps": 60, "unlimited_experimental": True,
                    "sdk": deps["switch2"]["sdk"], "shader_compiler_ndk": deps["android"]["ndk"],
                    "imgui": deps["imgui"], "devkitpro_packages": [p for p in deps["devkitpro"]["packages"] if "devkita64-" in p["url"] or "switch-tools-" in p["url"]]}
        files.append(("release-metadata.json", (json.dumps(metadata, indent=2)+"\n").encode()))
    if args.flavor == "ps5":  # as the Switch 2's: the source commit and the pins of everything the build uses
        import json
        import re
        files.append(("SOURCE_COMMIT", (full_commit + "\n").encode()))
        boot = git("show", args.ref + ":ps5/tools/bootstrap.sh").decode()

        def pin(name):
            m = re.search(r"^%s=(\S+)$" % name, boot, re.M)
            return m.group(1) if m else None
        metadata = {"version": args.version, "source_commit": full_commit, "title_id": "PPSA99280",
                    "kit_version": git("show", args.ref + ":ps5/KIT_VERSION").decode().strip(),
                    "llvm": pin("llvm"), "spirv_llvm_translator": pin("translator_tag"),
                    "ps5_payload_sdk": {"url": pin("sdk_url"), "revision": pin("sdk_rev")},
                    "ps5_vulkan": {"url": pin("vulkan_url"), "revision": pin("vulkan_rev")},
                    "ps5_mesa": {"url": pin("mesa_url"), "revision": pin("mesa_rev")},
                    "ps5_buildkit": json.loads(git("show", args.ref + ":setup/toolchain.json"))["ps5"]["buildkit"],
                    "llvm_mingw": json.loads(git("show", args.ref + ":setup/toolchain.json"))["llvm_mingw"]["url"],
                    "shader_compiler_ndk": json.loads(git("show", args.ref + ":setup/toolchain.json"))["android"]["ndk"]["url"]}
        if args.ps5_buildkit:  # bundled: the installer finds it in build/ (setup.ps1, launcher ps5_local_kit)
            import hashlib
            kit_path = args.ps5_buildkit
            kit_name = os.path.basename(kit_path)
            if not kit_name.startswith("sonicriders-ps5-buildkit-") or not kit_name.endswith(".zip"):
                print("make_release: --ps5-buildkit takes the zip make_buildkit.py --zip writes (sonicriders-ps5-buildkit-<id>.zip)")
                return 1
            with zipfile.ZipFile(kit_path) as kz:
                manifest = json.loads(kz.read("buildkit.json"))
                if manifest.get("format") != "sonicriders-ps5-buildkit-1" or "link/link.json" not in kz.namelist():
                    print("make_release: %s is not a PS5 build kit" % kit_path)
                    return 1
            kit_bytes = open(kit_path, "rb").read()
            files.append(("build/" + kit_name, kit_bytes))
            metadata["ps5_buildkit_bundled"] = {"name": kit_name, "sha256": hashlib.sha256(kit_bytes).hexdigest(),
                                                "pins": manifest.get("pins", {})}
        files.append(("release-metadata.json", (json.dumps(metadata, indent=2) + "\n").encode()))
    files.append(("VERSION", ("%s (%s)\n" % (args.version, commit)).encode()))
    if args.flavor == "source":
        top = "sonic-riders-recomp-%s" % args.version
        zipname = "%s-%s.zip" % (top, commit)
    else:
        plat = PLAT[args.flavor][0]
        top = "SonicRiders-%s-%s" % (plat, args.version)
        zipname = "SonicRiders-%s-Setup-%s.zip" % (plat, args.version)
        if args.flavor == "switch2":
            import re
            alpha = re.fullmatch(r"v\d+\.\d+\.\d+-switch2-alpha\.(\d+)", args.version)
            label = "Alpha" + alpha.group(1) if alpha else args.version
            top = "SonicRiders-Switch2-" + label
            zipname = "SonicRiders-Switch2-Setup-" + label + ".zip"
        if args.flavor == "ps5":  # an alpha is named like the Switch 2's: SonicRiders-PS5-Setup-AlphaN.zip
            import re
            alpha = re.fullmatch(r"v\d+\.\d+\.\d+-ps5-alpha\.(\d+)", args.version)
            if alpha:
                top = "SonicRiders-PS5-Alpha" + alpha.group(1)
                zipname = "SonicRiders-PS5-Setup-Alpha" + alpha.group(1) + ".zip"
        if args.flavor == "ios":
            app = build_mac_launcher(args.ref)
            if app is None:
                return 1
            start = [d for n, d in files if n == "launcher/mac/START_HERE.html"][0]
            files = [(n, d) for n, d in files if n not in ("SonicRidersSetup.bat", "SonicRidersSetup.sh")]
            files.append(("Install Sonic Riders (iOS).command", IOS_COMMAND.encode()))
            files.append(("START HERE (Mac).html", start))
            files.append(("Add Silver and Blaze.command", ADD_COMMAND.encode()))
            files += app
        elif args.flavor == "mac":
            files = [(n, d) for n, d in files if n not in ("SonicRidersSetup.bat", "SonicRidersSetup.sh")]
            files.append(("Install Riders Rebuilt (Mac).command", MAC_COMMAND.encode()))
            files.append(("Add Silver and Blaze.command", ADD_COMMAND.encode()))
        elif args.flavor == "linux":
            setup_sh = [d for n, d in files if n == "SonicRidersSetup.sh"][0]
            files = [(n, d) for n, d in files if n not in ("SonicRidersSetup.bat", "SonicRidersSetup.sh")]
            files.append(("Install Sonic Riders (Linux).sh", setup_sh))
            files.append(("Add Silver and Blaze.sh", add_sh(setup_sh)))
        elif args.flavor == "pc":
            files = [(n, d) for n, d in files if n not in ("SonicRidersSetup.bat", "SonicRidersSetup.sh")]
            files.append(("Install Sonic Riders (%s).bat" % plat, launcher(args.flavor)))
        else:  # Switch, Android, PS5: the launcher in installer mode (chosen by its name) + the console setup as a fallback
            files = [(n, d) for n, d in files if n not in ("SonicRidersSetup.bat", "SonicRidersSetup.sh")]
            files.append(("Install Sonic Riders (%s) - command line.bat" % plat, launcher(args.flavor)))
        if args.flavor in ("pc", "switch", "switch2", "android", "ps5"):
            exe = build_launcher(args.ref)
            if not exe:
                return 1
            files.append(("SonicRidersLauncher.exe" if args.flavor == "pc" else "Install Sonic Riders (%s).exe" % plat, exe))
        if args.flavor in ("pc", "linux", "mac"):  # RecompLauncher reads its file next to the program it starts
            files.append(("recomplauncher.json", [d for n, d in files if n == "setup/recomplauncher.json"][0]))
        else:
            files = [f for f in files if f[0] != "RidersRebuilt.sh"]
        files.append(("README-FIRST.txt", readme_first(args.flavor, args.version)))
    if args.extras and args.flavor != "source":  # ios: the Mac game copies them too (setup_mac.py --for mac)
        have = {n for n, *_ in files}
        added = 0
        for dirpath, _, names in os.walk(args.extras):
            for name in sorted(names):
                full = os.path.join(dirpath, name)
                rel = os.path.relpath(full, args.extras).replace(os.sep, "/")
                if rel in have:
                    print("make_release: extras file %s is already in the zip; no zip written." % rel)
                    return 1
                with open(full, "rb") as f:
                    files.append((rel, f.read()))
                added += 1
        if not added:
            print("make_release: no files in the extras folder %s; no zip written." % args.extras)
            return 1
        print("make_release: %d extras file(s) from %s" % (added, args.extras))
    os.makedirs(args.out, exist_ok=True)
    path = os.path.join(args.out, zipname)
    tmp = path + ".part"
    ct = int(git("log", "-1", "--format=%ct", args.ref).decode().strip())
    # minus one day: zip times have no time zone and unzip tools read them as local time, so the bare UTC time would
    # lie hours in the future west of UTC (ninja then rebuilds until the clock passes it)
    stamp = time.gmtime(ct - 86400)[:6]
    with zipfile.ZipFile(tmp, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for entry in files:
            n, data = entry[0], entry[1]
            # shell scripts and the launcher app's program executable (unzip, Archive Utility and file managers keep
            # the mode); S_IFREG marks a regular file, as Info-ZIP and macOS's own zip write it
            mode = entry[2] if len(entry) > 2 else 0o755 if n.endswith((".sh", ".command")) else 0o644
            # the commit's time, not a fixed date: the launcher's updater (robocopy) skips files whose size and
            # time match, so with one date for every release a same-size change (VERSION!) was never copied
            info = zipfile.ZipInfo("%s/%s" % (top, n), date_time=stamp)
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = (stat.S_IFREG | mode) << 16
            info.create_system = 3  # Unix, so the mode above is used
            z.writestr(info, data)
    os.replace(tmp, path)
    if args.flavor in ("switch2", "ps5"):
        import hashlib
        with open(path, "rb") as stream:
            checksum = hashlib.file_digest(stream, "sha256").hexdigest()
        with open(path + ".sha256", "w", encoding="ascii") as stream:
            stream.write(checksum + "  " + zipname + "\n")
    if args.extras and args.flavor != "source":  # no device may miss a file (the maintainer, 2026-12-30)
        import check_release_content
        import content_history
        unknown = sorted(content_history.of_folder(args.extras) - content_history.load())
        if unknown:  # the next version could not tell these from a player's own files
            os.remove(path)
            sys.exit("make_release: NOT written, run tools/content_history.py add %s (%d file(s) not in its list)" % (args.extras, len(unknown)))
        want, has = check_release_content.wanted(args.extras), check_release_content.held(path)
        gone = [r for r in want if has.get(r) != want[r]]
        if gone:
            os.remove(path)
            sys.exit("make_release: NOT written, %d content file(s) missing or changed in the zip: %s" % (len(gone), ", ".join(gone[:8])))
    print("make_release: %s (%d files, %d bytes, commit %s)" % (path, len(files), os.path.getsize(path), commit))
    return 0


if __name__ == "__main__":
    sys.exit(main())
