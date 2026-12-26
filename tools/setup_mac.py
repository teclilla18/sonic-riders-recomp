#!/usr/bin/env python3
"""Sonic Riders setup for this Mac, iPhone and iPad (started by "Install Sonic Riders (iOS).command").

    python3 tools/setup_mac.py [--for mac|ios|both] [--iso IMAGE] [--icon PICTURE|default] [--yes] [--tools DIR]
                               [--install yes|no] [--device ID] [--unsigned]

--for mac (2026-12-17): the game for this Mac itself (the PC build, OpenGL): its own kept build folder
(<tools>/build-mac), then ~/Riders Rebuilt (the disc image linked in, saves, settings, mods and the shipped extra files)
and "Riders Rebuilt.app" on the Desktop (tools/make_mac_game_app.py). Needs Homebrew's sdl2 (asked). --for ios, below:
Builds the iOS app on this Mac from your own disc image, like the PC setups:
  1. check your disc image (Sonic Riders USA, GXEE8P revision 0, SHA-1 of the Redump dump)
  2. check Xcode (App Store; its iOS SDK and Metal Toolchain), Homebrew's ninja and shaderc, and your
     Apple ID in Xcode (optional: without one the app is built unsigned, for Sideloadly / AltStore)
  3. download the tools, each checked by SHA-256 (setup/toolchain.json "mac" + "imgui"):
     decomp-toolkit, MoltenVK, SDL2's source, Dear ImGui
  4. extract main.dol and _Main.rel from the image
  5. analyse the game code (decomp-toolkit)
  6. recompile and build (configure.py --target ios, ninja): SonicRiders.ipa, also copied to
     ~/Desktop/Sonic Riders iOS/
  7. with an Apple ID in Xcode and a device on the cable: install the app and copy the disc image to it
Nothing from the game leaves this Mac except to your own device. Apple silicon Macs (M1 or newer).
Docs: docs/notes/ios.md, INSTALL.md.
"""
import argparse
import os
import platform
import shutil
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import setup_linux as S  # noqa: E402  (log, step, fail, ask, run, check_iso, ensure_tool: the same steps)
from setup_linux import ROOT, log, step, fail, ask, run  # noqa: E402

S.STEPS = 7
XCODE = "/Applications/Xcode.app/Contents/Developer"
IPA_DIR = os.path.join(os.path.expanduser("~"), "Desktop", "Sonic Riders iOS")


def out(cmd, env=None):
    try:
        return subprocess.run(cmd, capture_output=True, text=True, env=env).stdout.strip()
    except OSError:
        return ""


def pick_iso():
    """macOS's own file dialog (AppleScript), else a typed path."""
    r = subprocess.run(["osascript", "-e", 'POSIX path of (choose file with prompt "Select your Sonic Riders (USA) '
                        'disc image (GXEE8P, revision 0, .iso or .rvz)")'], capture_output=True, text=True)
    if r.returncode == 0 and r.stdout.strip():
        return r.stdout.strip()
    if sys.stdin.isatty():
        return input("Path of your disc image (.iso or .rvz; you can drag the file into this window): ").strip().strip("'\"")
    return ""


def pick_icon():
    """your own app icon (any picture; centre square, transparent parts filled) or "" for the default"""
    r = subprocess.run(["osascript", "-e", 'POSIX path of (choose file with prompt "Pick a picture for the app icon '
                        '(PNG, JPG, HEIC, WEBP, GIF, BMP or TIFF; the centre square is used)")'],
                       capture_output=True, text=True)
    return r.stdout.strip() if r.returncode == 0 else ""


def prepare_icon(src):
    """copy your picture into build/ (never into git; a fixed path without spaces for ninja) and check that it
    converts; returns the copy's path"""
    import ios_build
    ext = os.path.splitext(src)[1].lower()
    if ext not in ios_build.ICON_EXTS:
        fail("The icon must be a picture (%s): %s" % (" ".join(ios_build.ICON_EXTS), src))
    d = os.path.join(ROOT, "build", "ios")
    os.makedirs(d, exist_ok=True)
    for old in os.listdir(d):
        if old.startswith("custom_icon"):
            os.remove(os.path.join(d, old))
    dst = os.path.join(d, "custom_icon" + ext)
    shutil.copyfile(src, dst)
    if subprocess.run([sys.executable, os.path.join(ROOT, "tools", "ios_build.py"), "icon", dst,
                       os.path.join(d, "custom_icon_preview.png")], capture_output=True).returncode:
        fail("macOS could not read the icon picture: %s" % src, "Pick another picture, or none for the default icon.")
    return dst


def check_xcode():
    """Xcode itself (not only the Command Line Tools); our commands use it through DEVELOPER_DIR, so no sudo
    xcode-select is needed"""
    dev = out(["xcode-select", "-p"])
    if not dev.endswith("Xcode.app/Contents/Developer") and not dev.endswith(".app/Contents/Developer"):
        if os.path.isdir(XCODE):
            os.environ["DEVELOPER_DIR"] = XCODE
            dev = XCODE
        else:
            fail("Xcode is not installed (only the Command Line Tools are).",
                 "Install Xcode from the App Store (free, about 10 GB), open it once and let it finish setting up "
                 "(choose iOS when it asks which platforms), then run this setup again.")
    log("Xcode: %s" % (out(["xcodebuild", "-version"]).replace("\n", ", ") or dev))
    if subprocess.run(["xcodebuild", "-checkFirstLaunchStatus"], capture_output=True).returncode != 0:
        fail("Xcode has not finished its first start.",
             "Open Xcode once, accept the license and let it install its components, then run this setup again.")
    if not out(["xcrun", "--sdk", "iphoneos", "--show-sdk-path"]):
        fail("Xcode has no iOS SDK.", "Open Xcode > Settings > Components and install iOS, then run this setup again.")
    if subprocess.run(["xcrun", "-sdk", "iphoneos", "metal", "--version"], capture_output=True).returncode != 0:
        run("download Xcode's Metal Toolchain (once)", ["xcodebuild", "-downloadComponent", "MetalToolchain"])


def check_brew_tools(assume_yes, ios=True, mac=False):
    """ninja, glslc (shaderc, iOS) and SDL2 (the Mac game) from Homebrew; offers to install them"""
    for d in ("/opt/homebrew/bin", "/usr/local/bin"):  # a Terminal started from Finder may lack them
        if os.path.isdir(d) and d not in os.environ["PATH"].split(":"):
            os.environ["PATH"] = d + ":" + os.environ["PATH"]
    want = [("ninja", "ninja")] + ([("glslc", "shaderc")] if ios else []) + ([("sdl2-config", "sdl2")] if mac else [])
    missing = [pkg for exe, pkg in want if not shutil.which(exe)]
    if not missing:
        log("%s (Homebrew): found." % ", ".join(exe for exe, _ in want))
        return
    brew = shutil.which("brew")
    if not brew:
        fail("Homebrew is needed for two small build tools (%s)." % " and ".join(missing),
             "Install Homebrew (https://brew.sh: paste its one-line command into Terminal), then run this setup again.")
    if S.PREPARE:  # a launcher's setup step installs nothing into the system
        fail("Two small build tools from Homebrew are missing: %s." % " and ".join(missing),
             "Paste this into Terminal, then set up again: brew install %s" % " ".join(missing))
    if not ask("Install %s with Homebrew now? (y/n)" % " and ".join(missing), "y", assume_yes).lower().startswith("y"):
        fail("%s are needed." % " and ".join(missing), "Run: brew install %s, then this setup again." % " ".join(missing))
    run("brew install " + " ".join(missing), [brew, "install"] + missing)


def find_team():
    import ios_build
    return ios_build.find_team()


def devices():
    import ios_run
    try:
        return [d for d in ios_run.devices() if "paired" in d["state"]]
    except Exception:  # devicectl missing or failing: no install step, the .ipa still works
        return []


def pick_device(team, a):
    """the connected device to install on (signed builds only), asked before building: its app ID decides the build's"""
    devs = devices() if team else []
    if team and not devs:
        log("No iPhone/iPad found on the cable (connect it, unlock it, tap Trust; Developer Mode must be on).", "yellow")
    if a.device:
        devs = [x for x in devs if a.device in (x["id"], x["name"])]
    if len(devs) > 1:
        log("Connected: " + ", ".join(x["name"] for x in devs))
        want = ask("Which one? (name)", devs[0]["name"], a.yes)
        devs = [x for x in devs if x["name"] == want] or devs[:1]
    return devs[0] if devs else None


def write_renew_notes(ipa_dir, ipa, bundle, team):
    """'How to renew (every 7 days).txt' next to the .ipa: plain steps (Sideloadly, or the Mac launcher)"""
    import ios_build
    default_ok = not team or ios_build.ipa_bundle_id(bundle, team) != bundle  # Sideloadly's default appends .<team>
    lines = [
        "Sonic Riders on iPhone / iPad: how to renew it (every 7 days)",
        "",
        "With a free Apple account, the app stops opening about 7 days after it was put on the device.",
        "Renewing gives it 7 more days. Your saves and the game file stay on the device.",
        "",
        "Do this for ONE device at a time:",
        "",
        "  1. Plug the iPhone or iPad into the Mac with a cable and unlock it.",
        "  2. Open Sideloadly (it's in Applications).",
        "  3. Make sure your device's name is picked in the device box at the top.",
        "  4. Drag this file into the Sideloadly window:",
        "         " + ipa,
        "  5. Type your Apple ID email if it asks.",
    ]
    if default_ok:
        lines += ["  6. Don't change any settings. \"Use automatic bundle ID\" should stay ticked, as it is by default."]
    else:
        lines += ["  6. Open Advanced Options and UNTICK \"Use automatic bundle ID\" (this app's ID is " + bundle + ")."]
    lines += [
        "  7. Click Start. Type your Apple ID password if it asks, and wait for \"Done\".",
        "",
        "Then unplug and do the next device.",
        "",
        "Or from the Mac: open the Sonic Riders launcher, go to Install, pick the device and click",
        "\"Install only (renewing)\". It gets a fresh 7 days first (about a minute).",
        "",
        "Good to know",
        "  - Renewing updates the same app; it doesn't make a second one.",
        "  - If you ever see TWO Sonic Riders apps on a device, a setting was changed. Delete the empty one",
        "    (the one that asks for the disc image).",
        "  - If the newest file doesn't work, try SonicRiders-prev.ipa (the version before it, same folder).",
        "",
        "Never share the .ipa file: it contains the game.",
    ]
    os.makedirs(ipa_dir, exist_ok=True)
    path = os.path.join(ipa_dir, "How to renew (every 7 days).txt")
    with open(path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    return path


# the shipped extra files (Running Shoes models and animations, boost effects, Super Shadow's card pose): the game
# reads them from its own folder (setup/setup.ps1 has the same list); loose names are what older zips shipped
from extra_files import EXTRAS, EXTRA_DIRS, extra_files  # noqa: E402  (tools/)
MAC_DATA = os.path.join(os.path.expanduser("~"), "Riders Rebuilt")


def mac_game(tools, iso, dtk, imgui, iso_size=0):
    """the game for this Mac: build in <tools>/build-mac (kept, so updates rebuild only what changed), then the data
    folder and the Desktop app. Returns the app's path."""
    work = os.path.join(tools, "build-mac")
    log("Mac build folder (kept for updates): %s" % work)
    run("copy this version's changed files to the Mac build folder",
        [sys.executable, "-I", os.path.join(ROOT, "tools", "build_workdir.py"), "sync", ROOT, work])
    os.makedirs(os.path.join(work, "baserom"), exist_ok=True)
    run("extract main.dol and _Main.rel", [sys.executable, "-I", "tools/extract_iso.py", iso, "baserom", "--no-verify-iso"],
        cwd=work)
    run("decomp-toolkit analysis", [sys.executable, "-I", "tools/build_workdir.py", "dtk", work, dtk], cwd=work)
    if " " in tools:  # as on Linux: the build's commands are split at spaces
        imgui = os.path.relpath(imgui, work)
    run("configure (Mac)", [sys.executable, "configure.py", "--target", "host", "--toolchain", "mac", "--content", ROOT, "--imgui", imgui],
        cwd=work)
    run("build the Mac game", ["ninja"], cwd=work)
    exe = os.path.join(work, "build", "host-mac", "sonicriders")
    if not os.path.isfile(exe):
        fail("The Mac build finished but %s is missing." % exe)
    if S.PREPARE:  # RidersRebuilt.sh: everything stays in this folder, which already holds the extra files
        here = os.path.join(ROOT, "build", "host-mac", "sonicriders")
        S.install_exe(exe, here)
        S.keep_iso(iso, iso_size)
        S.write_launcher(here)
        S.prepare_done()
        S.progress(1, "Ready to play")
        return here
    os.makedirs(MAC_DATA, exist_ok=True)
    if any(n.lower().endswith(".iso") for n in os.listdir(MAC_DATA)):
        log("Your disc image is already in %s." % MAC_DATA)
    else:
        dst = os.path.join(MAC_DATA, os.path.basename(iso) if iso.lower().endswith(".iso") else "Sonic Riders.iso")
        try:
            os.link(iso, dst)  # the same file, no second 1.4 GB (the game only reads it)
            log("Disc image linked into %s (no extra space)." % MAC_DATA)
        except OSError:
            shutil.copy2(iso, dst)
            log("Disc image copied into %s." % MAC_DATA)
    n = 0
    for rel in extra_files(ROOT):
        os.makedirs(os.path.join(MAC_DATA, os.path.dirname(rel)), exist_ok=True)
        shutil.copy2(os.path.join(ROOT, rel), os.path.join(MAC_DATA, rel))
        n += 1
    skies = os.path.join(ROOT, "Graphics", "Skies")  # optional picture extras (sky panoramas), when the zip carries them
    if os.path.isdir(skies):
        os.makedirs(os.path.join(MAC_DATA, "Graphics", "Skies"), exist_ok=True)
        for name in os.listdir(skies):
            if name.lower().endswith(".hdr"):
                shutil.copy2(os.path.join(skies, name), os.path.join(MAC_DATA, "Graphics", "Skies", name))
                n += 1
    log("%d extra file(s) (Running Shoes, effects) copied into %s." % (n, MAC_DATA) if n else
        "No extra files in this zip (Running Shoes models and animations): the game runs without them.")
    run("make Riders Rebuilt.app", [sys.executable, "-I", os.path.join(ROOT, "tools", "make_mac_game_app.py"), "--exe", exe,
                                     "--out", "~/Desktop", "--data", "~/Riders Rebuilt"], cwd=ROOT)
    return os.path.join(os.path.expanduser("~"), "Desktop", "Riders Rebuilt.app")


def add_extras_to_ipa(ipa):
    """the shipped extra files into the .ipa as Payload/SonicRiders.app/extras/ (the game copies them into its
    Documents at start: platform_host.c ios_bundle_extras), so an install with Sideloadly, AltStore or SideStore
    brings them too; those tools re-sign the whole app. Returns the number added."""
    import zipfile
    files = extra_files(ROOT)
    # the day sky panorama, when present (render_vk.c sky_draw; the night skies are not used on phones yet)
    if os.path.isfile(os.path.join(ROOT, "Graphics", "Skies", "sunflowers_puresky_4k.hdr")):
        files.append("Graphics/Skies/sunflowers_puresky_4k.hdr")
    if not files or not os.path.isfile(ipa):
        return 0
    # files that changed since (Silver and Blaze built again): the archive is written anew without the old ones
    stale = set()
    with zipfile.ZipFile(ipa) as z:
        for rel in files:
            name = "Payload/SonicRiders.app/extras/" + rel
            if name in z.NameToInfo and z.getinfo(name).file_size != os.path.getsize(os.path.join(ROOT, rel)):
                stale.add(name)
            elif name in z.NameToInfo:
                with open(os.path.join(ROOT, rel), "rb") as f:
                    if zipfile.crc32(f.read()) & 0xFFFFFFFF != z.getinfo(name).CRC:
                        stale.add(name)
        if stale:
            with zipfile.ZipFile(ipa + ".new", "w", zipfile.ZIP_DEFLATED) as w:
                for info in z.infolist():
                    if info.filename not in stale:
                        w.writestr(info, z.read(info), zipfile.ZIP_DEFLATED if not info.is_dir() else zipfile.ZIP_STORED)
    if stale:
        os.replace(ipa + ".new", ipa)
    added = 0
    with zipfile.ZipFile(ipa, "a", zipfile.ZIP_DEFLATED) as z:
        have = set(z.namelist())
        for rel in files:
            name = "Payload/SonicRiders.app/extras/" + rel
            if name not in have:
                z.write(os.path.join(ROOT, rel), name)
                added += 1
    return added


def check_clang():
    """the Mac game needs only Apple's compiler (Xcode or the Command Line Tools)"""
    if subprocess.run(["xcrun", "clang", "--version"], capture_output=True).returncode != 0:
        fail("Apple's compiler is missing.", "Install Xcode from the App Store, or run: xcode-select --install, "
             "then this setup again.")
    log("Apple's compiler: found.")


def convert_image(iso, tools_arg):
    """an RVZ/WIA image -> an ISO in baserom/ (setup_linux.convert_if_compressed). For zstd RVZ (Dolphin's default)
    Apple's Python 3.9 needs the 'zstandard' wheel: downloaded (pinned, setup/toolchain.json "mac") only when a
    compressed image is picked, so ISO users get nothing extra. Another Python (not 3.9 arm64): the wheel can't
    load there; a zstd image then gets the plain-words message below."""
    import json
    sys.path.insert(0, os.path.join(ROOT, "tools"))
    import rvz2iso
    if not os.path.isfile(iso) or not rvz2iso.is_compressed_image(iso):
        return iso
    zstd_dir = None
    if sys.version_info[:2] == (3, 9) and platform.machine() == "arm64":
        tc = json.load(open(os.path.join(ROOT, "setup", "toolchain.json"), encoding="utf-8"))
        tools = os.path.abspath(os.path.expanduser(tools_arg))
        os.makedirs(tools, exist_ok=True)
        zstd_dir = S.ensure_tool(tc["mac"]["zstandard"], tools)
    help_ = ("This Mac can't unpack this kind of RVZ file.",
             "Convert it to an ISO in Dolphin (right-click the game > Convert File > Format: ISO), "
             "then run the setup again and pick the .iso.")
    return S.convert_if_compressed(iso, zstd_dir, help_)


def main():
    ap = argparse.ArgumentParser(description="Sonic Riders setup for iPhone / iPad (on a Mac)")
    ap.add_argument("--for", dest="target", choices=["", "mac", "ios", "both"], default="",
                    help="mac: the game for this Mac; ios: the iPhone/iPad app; both (default with --yes; else asked)")
    ap.add_argument("--iso", default="", help="your Sonic Riders (USA) disc image (GXEE8P revision 0, 1.4 GB .iso)")
    ap.add_argument("--icon", default="", help="your own app icon: any picture (PNG, JPG, HEIC, WEBP, GIF, BMP, TIFF; the "
                    "centre square is used), or 'default' for the default icon (setup/icon.png) (default: ask)")
    ap.add_argument("--yes", action="store_true", help="no questions (needs --iso)")
    ap.add_argument("--tools", default=os.path.join(os.path.expanduser("~"), ".local", "share", "SonicRidersSetup", "tools-mac"),
                    help="where the downloaded tools go (default ~/.local/share/SonicRidersSetup/tools-mac)")
    ap.add_argument("--install", choices=["", "yes", "no"], default="",
                    help="install on a connected iPhone/iPad (needs your Apple ID in Xcode; default: ask)")
    ap.add_argument("--device", default="", help="which connected device (name or id) when there are several")
    ap.add_argument("--unsigned", action="store_true", help="build an unsigned .ipa even with an Apple ID in Xcode")
    ap.add_argument("--ipa-dir", default=IPA_DIR, help="where SonicRiders.ipa is copied (default ~/Desktop/Sonic Riders iOS)")
    ap.add_argument("--prepare", action="store_true", help="for launchers: see RidersRebuilt.sh (--for mac)")
    a = ap.parse_args()
    ipa_dir = os.path.abspath(os.path.expanduser(a.ipa_dir))

    with open(S.LOG, "w", encoding="utf-8") as f:
        f.write("Sonic Riders setup (iOS, on a Mac) %s\n" % time.strftime("%Y-%m-%d %H:%M:%S"))
    if a.prepare:
        a.target = "mac"
        a.iso = S.prepare_begin(os.path.join(ROOT, "build", "host-mac", "sonicriders"), a.iso)
        S.BUILD_AT = (0.10, 0.97)  # the Mac game builds inside step 3
        S.STEP_AT = (0, 0.01, 0.02, 0.03, 0.97, 0.98, 0.99, 1)
        if os.environ.get("RECOMPLAUNCHER_DATA"):
            a.tools = os.path.join(os.environ["RECOMPLAUNCHER_DATA"], "tools")
    log("Sonic Riders setup for this Mac, iPhone and iPad")
    log("System: macOS %s %s, Python %s" % (platform.mac_ver()[0], platform.machine(), platform.python_version()))
    if platform.system() != "Darwin":
        fail("This setup is for a Mac. On Windows use the PC / Android setups, on Linux SonicRidersSetup.sh.")
    if platform.machine() != "arm64":
        fail("This setup needs an Apple silicon Mac (M1 or newer).")
    if not os.path.isfile(os.path.join(ROOT, "configure.py")):
        fail("This does not look like the complete release folder (configure.py is missing).",
             "Extract the whole zip first, then run the installer from inside it.")
    if (" " in ROOT and not S.PREPARE) or not ROOT.isascii():
        fail("This folder's path has spaces or non-English letters: %s" % ROOT,
             "Move the folder to e.g. ~/SonicRiders (Finder: drag it into your home folder) and run it again.")
    import json
    tc = json.load(open(os.path.join(ROOT, "setup", "toolchain.json"), encoding="utf-8"))
    mac = tc["mac"]

    # 1 -------------------------------------------------------------
    step(1, "Your disc image")
    iso = a.iso
    if not iso:
        if a.yes:
            fail("--iso is required with --yes.")
        iso = pick_iso()
        if not iso:
            fail("No disc image selected.", "Run it again and pick the image.")
    iso = convert_image(os.path.abspath(os.path.expanduser(iso)), a.tools)
    iso_size = S.check_iso(iso)
    os.makedirs(os.path.join(ROOT, "baserom"), exist_ok=True)  # where it is, for tools/add_characters.py
    with open(os.path.join(ROOT, "baserom", "disc-path.txt"), "w", encoding="utf-8") as f:
        f.write(iso + "\n")
    target = a.target
    if not target:
        target = "both" if a.yes else {"1": "mac", "2": "ios", "3": "both"}.get(
            ask("Build for: 1 = this Mac, 2 = iPhone / iPad, 3 = both?", "3", False).strip()[:1], "both")
    want_mac, want_ios = target in ("mac", "both"), target in ("ios", "both")
    log("Building for: %s" % {"mac": "this Mac", "ios": "iPhone / iPad", "both": "this Mac and iPhone / iPad"}[target])
    icon = a.icon
    if want_ios and not icon and not a.yes and sys.stdin.isatty():
        if ask("App icon: the default icon (d) or your own picture (p)?", "d", False).lower().startswith("p"):
            icon = pick_icon()
    icon = prepare_icon(os.path.abspath(os.path.expanduser(icon))) if icon and icon != "default" else ""
    log("App icon: %s" % ("your picture" if icon else "the default icon"))

    # 2 -------------------------------------------------------------
    step(2, "Xcode, build tools and your Apple ID" if want_ios else "Compiler and build tools")
    if want_ios:
        check_xcode()
    else:
        check_clang()
    check_brew_tools(a.yes, ios=want_ios, mac=want_mac)
    team = "" if a.unsigned or not want_ios else find_team()
    if not want_ios:
        pass
    elif team:
        log("Apple ID in Xcode: team %s. The app is signed for your devices (a free Apple ID: for 7 days)." % team, "green")
    else:
        log("No Apple ID in Xcode: the app is built unsigned; Sideloadly or AltStore sign it with your Apple ID.", "yellow")
        log("(To install straight from this Mac instead: Xcode > Settings > Accounts > + > Apple ID, then run again.)")

    # 3 -------------------------------------------------------------
    step(3, "Tools (downloaded once, checked by SHA-256)")
    tools = os.path.abspath(os.path.expanduser(a.tools))
    if " " in tools and not S.PREPARE:
        fail("The tools folder must not contain spaces: %s" % tools, "Pass another one with --tools DIR.")
    os.makedirs(tools, exist_ok=True)
    log("Tools folder: %s" % tools)
    dtk = os.path.join(S.ensure_tool(mac["dtk"], tools), "dtk")
    mvk = S.ensure_tool(mac["moltenvk"], tools) if want_ios else ""
    sdl = S.ensure_tool(mac["sdl2_src"], tools) if want_ios else ""
    imgui = S.ensure_tool(tc["imgui"], tools)
    subprocess.run(["xattr", "-dr", "com.apple.quarantine", dtk], capture_output=True)
    log("decomp-toolkit%s and Dear ImGui ready." % (", MoltenVK, SDL2" if want_ios else ""), "green")
    mac_app = ""
    if want_mac:
        log()
        log("Building the game for this Mac (10-20 minutes the first time; updates only rebuild what changed)", "cyan")
        mac_app = mac_game(tools, iso, dtk, imgui, iso_size)
        if S.PREPARE:
            return
        log("Built %s" % mac_app, "green")
        if not want_ios:
            log()
            log("Done. Double-click Riders Rebuilt on your Desktop to play.", "green")
            log("Your saves, settings, mods and texture packs go in %s." % MAC_DATA)
            log("Keep this folder: a new version is built from it again. Never share the app or your disc image.")
            S.offer_characters(a.yes)
            return

    # 4 -------------------------------------------------------------
    step(4, "Extracting the game code from your disc image")
    # the build happens in one folder kept in the tools folder for every version (tools/build_workdir.py): an
    # update copies in only the changed files and rebuilds only what they touch, not the whole game again
    work = os.path.join(tools, "build")
    log("Build folder (kept for updates): %s" % work)
    run("copy this version's changed files to the build folder",
        [sys.executable, "-I", os.path.join(ROOT, "tools", "build_workdir.py"), "sync", ROOT, work])
    os.makedirs(os.path.join(work, "baserom"), exist_ok=True)
    run("extract main.dol and _Main.rel", [sys.executable, "-I", "tools/extract_iso.py", iso, "baserom", "--no-verify-iso"],
        cwd=work)

    # 5 -------------------------------------------------------------
    step(5, "Analysing the game code")
    run("decomp-toolkit analysis", [sys.executable, "-I", "tools/build_workdir.py", "dtk", work, dtk], cwd=work)

    # 6 -------------------------------------------------------------
    step(6, "Recompiling and building the app (10-20 minutes the first time; updates only rebuild what changed)")
    d = pick_device(team, a)
    # always the standard ID (net.srnative.sonicriders.<team>, what Sideloadly's default makes too); an app under an
    # older ID is moved onto it at the install step (ios_run.py install)
    conf = [sys.executable, "configure.py", "--target", "ios", "--sdl-src", sdl, "--moltenvk", mvk, "--imgui", imgui,
            "--ipa-dir", ipa_dir, "--team", team or "none"] + (["--icon", icon] if icon else [])
    run("configure", conf, cwd=work)
    run("build the app", ["ninja"], cwd=work)
    # the finished app (and build/ios/SonicRiders.ipa) go back to this folder, where tools/ios_run.py install and the
    # Mac launcher look for them
    for rel in (os.path.join("build", "ios", "xcode", "build", "Release-iphoneos", "SonicRiders.app"),
                os.path.join("build", "ios", "SonicRiders.ipa")):
        src, dst = os.path.join(work, rel), os.path.join(ROOT, rel)
        if not os.path.exists(src):
            continue
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        if os.path.isdir(dst) and not os.path.islink(dst):
            shutil.rmtree(dst)
        elif os.path.lexists(dst):
            os.remove(dst)
        if os.path.isdir(src):
            shutil.copytree(src, dst, symlinks=True)
        else:
            shutil.copy2(src, dst)
    ipa = os.path.join(ipa_dir, "SonicRiders.ipa")
    if not os.path.isfile(ipa):
        fail("The build finished but %s is missing." % ipa)
    log("Built %s" % ipa, "green")
    # Silver and Blaze built with an earlier version (tools/add_characters.py) come along
    kept = os.path.join(MAC_DATA, "characters")
    if os.path.isfile(os.path.join(kept, "Silver", "body.pack")) and not os.path.isfile(os.path.join(ROOT, "characters", "Silver", "body.pack")):
        for d, _, names in os.walk(kept):
            for name in names:
                dst = os.path.join(ROOT, "characters", os.path.relpath(os.path.join(d, name), kept))
                if not os.path.exists(dst):
                    os.makedirs(os.path.dirname(dst), exist_ok=True)
                    shutil.copy2(os.path.join(d, name), dst)
    n = add_extras_to_ipa(ipa)
    if n:
        log("%d extra file(s) (Running Shoes, effects) packed into the .ipa: Sideloadly / AltStore installs bring them." % n)

    # 7 -------------------------------------------------------------
    step(7, "Installing")
    app = os.path.join(ROOT, "build", "ios", "xcode", "build", "Release-iphoneos", "SonicRiders.app")
    bundle = out(["plutil", "-extract", "CFBundleIdentifier", "raw", os.path.join(app, "Info.plist")])
    installed = False
    if d and (a.install or ("yes" if ask("Install on %s? (y/n)" % d["name"], "y", a.yes).lower().startswith("y")
                            else "no")) == "yes":
        import ios_run
        what, old = ios_run.plan(d["id"], bundle)
        if what == "move":
            log("%s has Sonic Riders under an older app ID (%s)." % (d["name"], old), "yellow")
            log("Installing moves it to %s: saves, settings and the disc image come along, then the old" % bundle)
            log("app is removed. From then on Sideloadly's default settings renew the same app.")
            if not ask("Move it now? (y/n)", "y", a.yes).lower().startswith("y"):
                fail("Not installed: the old app is still there.", "Run the installer again to move it.")
        run("install the app on %s" % d["name"],
            [sys.executable, "tools/ios_run.py", "--device", d["id"], "install", "--move"])
        installed = True
        has_disc = any(r.lower().endswith(".iso") for r, _ in (ios_run.documents(d["id"], bundle) or []))
        if has_disc:
            log("The disc image is already on %s." % d["name"], "green")
        elif ask("Copy your disc image to %s (1.4 GB, a few minutes; not needed again when you only renew)? (y/n)"
               % d["name"], "y", a.yes).lower().startswith("y"):
            run("copy the disc image to %s" % d["name"],
                [sys.executable, "tools/ios_run.py", "--device", d["id"], "push-iso", iso])
        run("copy the extra files (Running Shoes, effects) to %s" % d["name"],
            [sys.executable, "tools/ios_run.py", "--device", d["id"], "push-extras"])
    renew = write_renew_notes(ipa_dir, ipa, bundle, team)
    log()
    if installed:
        log("Done. Sonic Riders is on your %s." % ("iPad" if "iPad" in d["model"] else "iPhone"), "green")
        log("First start: if iOS says 'Untrusted Developer', open Settings > General > VPN & Device Management,")
        log("tap your Apple ID under Developer App and tap Trust.")
    else:
        log("Done. The app: %s" % ipa, "green")
        log("Install it with Sideloadly (sideloadly.io) or AltStore with your Apple ID:")
        log("  1. Connect the iPhone/iPad, open Sideloadly, drag SonicRiders.ipa into it, enter your Apple ID, Start.")
        log("  2. On the device: Settings > General > VPN & Device Management > your Apple ID > Trust.")
        log("     (iOS 16 or newer also needs Settings > Privacy & Security > Developer Mode: on.)")
        log("  3. Copy your disc image to the app: in Finder click the device, Files tab, drag the .iso onto")
        log("     Sonic Riders, and wait until Finder has finished before opening the game.")
    log()
    log("Alpha testers needed: the Sonic Heroes native port has its first alpha build.", "yellow")
    log("  https://github.com/teclilla18/sonic-heroes-recomp", "cyan")
    log()
    log("Every 7 days (free Apple ID) the app must be renewed. How, for the way you installed it:", "yellow")
    log("  %s" % renew, "cyan")
    if mac_app:
        log("On this Mac: double-click Riders Rebuilt on your Desktop (saves and mods in %s)." % MAC_DATA, "green")
    log("Keep this folder: a new version is built from it again. Never share the .ipa or your disc image.")
    S.offer_characters(a.yes)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        fail("Stopped.")
