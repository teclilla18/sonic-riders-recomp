#!/usr/bin/env python3
"""Riders Rebuilt on a Mac or Linux / Steam Deck: add Silver and Blaze, built here from the player's own Sonic Riders:
Zero Gravity disc (the same as setup/add_characters.ps1 on Windows and add_characters_on_phone.py on Android).

    python3 tools/add_characters.py [ZERO GRAVITY IMAGE or unpacked disc folder] [--riders IMAGE] [--tools DIR]

ZERO GRAVITY IMAGE: Wii, North American version (.iso .rvz .wbfs .wia .gcz .ciso ...); asked for when not given.
--riders: your Sonic Riders (USA) image; the one the game was installed from is found by itself.
The disc is read with decomp-toolkit, which the game's setup already downloaded (it is fetched if not). The racers go into
this folder's characters/, gear/ and voices/, and from there to where the game runs: on a Mac "Riders Rebuilt" in the
home folder and, when it was built, the iPhone / iPad app file. Nothing on your discs is changed and nothing leaves this
computer. It can be run as often as you like."""
import argparse
import os
import platform
import re
import shutil
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import setup_linux as S  # noqa: E402
from setup_linux import ROOT, log, fail  # noqa: E402

MAC = platform.system() == "Darwin"
ARCHIVES = ("Image1.cvm", "Image2.cvm", "Image3.cvm")
KINDS = ("iso", "rvz", "wbfs", "wia", "gcz", "ciso", "wbf1", "tgc", "nfs", "gcm")
FOLDERS = ("characters", "gear", "voices")
S.LOG = os.path.join(ROOT, "add-characters.log")
S.FAILED = "IT DID NOT WORK"


def pick(what):
    """a file dialog where there is one, else a typed path"""
    if MAC:
        r = subprocess.run(["osascript", "-e", 'POSIX path of (choose file with prompt "%s")' % what], capture_output=True, text=True)
        if r.returncode == 0 and r.stdout.strip():
            return r.stdout.strip()
    elif os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY"):
        kinds = " ".join("*." + k for k in KINDS)
        for cmd in (["kdialog", "--title", what, "--getopenfilename", os.path.expanduser("~"), kinds + "|Disc image"],
                    ["zenity", "--file-selection", "--title=" + what, "--file-filter=Disc image | " + kinds]):
            if shutil.which(cmd[0]):
                r = subprocess.run(cmd, capture_output=True, text=True)
                return r.stdout.strip() if r.returncode == 0 else ""
    if sys.stdin.isatty():
        return input(what + " (you can drag the file into this window): ").strip().strip("'\"").replace("\\ ", " ")
    return ""


def tools_dir():
    return os.path.join(os.path.expanduser("~"), ".local", "share", "SonicRidersSetup", "tools-mac" if MAC else "tools")


def riders_image(given, tc, tools):
    """the player's own Sonic Riders image: Silver's and Blaze's bodies are fitted onto its racers' skeletons"""
    mac_data = os.path.join(os.path.expanduser("~"), "Riders Rebuilt")
    found = [os.path.abspath(os.path.expanduser(given))] if given else []
    for folder in [os.path.join(ROOT, "baserom")] + ([mac_data] if MAC else []):
        if os.path.isdir(folder):
            found += [os.path.join(folder, n) for n in sorted(os.listdir(folder)) if n.lower().endswith(".iso")]
    note = os.path.join(ROOT, "baserom", "disc-path.txt")  # written by the setups (setup_mac.py)
    if os.path.isfile(note):
        with open(note, encoding="utf-8") as f:
            found.append(f.read().strip())
    for p in found:
        if os.path.isfile(p) and os.path.getsize(p) > 1 << 20:
            with open(p, "rb") as f:
                if f.read(6) == b"GXEE8P":
                    return p
            import rvz2iso
            if rvz2iso.is_compressed_image(p):
                if MAC:
                    import setup_mac
                    return setup_mac.convert_image(p, tools)
                return S.convert_image(p, tc["linux"], tools, arch())
    p = pick("First pick your Sonic Riders (GameCube, USA) disc image")
    if not p or not os.path.isfile(p):
        fail("Your Sonic Riders disc image (the game's own) was not found.", "Install the game first, then try again.")
    return riders_image(p, tc, tools)


def arch():
    return {"amd64": "x86_64", "arm64": "aarch64"}.get(platform.machine().lower(), platform.machine().lower())


def compilers(tc, tools):
    """C++ compilers to try, best first: the system's, then (Linux) the setup's own zig"""
    if MAC:
        yield ["xcrun", "clang++"]
        return
    for cxx in ("clang++", "g++", "c++"):
        if shutil.which(cxx):
            yield [cxx]
    zig = os.path.join(S.ensure_tool(tc["linux"]["zig"][arch()], tools), "zig")
    yield [S.write_zig_wrappers(zig, tools, arch())[1]]


def model_converter(tc, tools):
    """tools/ninja2glb: built once, again when its source changes"""
    src = os.path.join(ROOT, "tools", "ninja2glb")
    out = os.path.join(tools, "build-ninja2glb", "ninja2glb")
    newest = max(os.path.getmtime(os.path.join(src, n)) for n in os.listdir(src))
    if os.path.isfile(out) and os.path.getmtime(out) >= newest:
        return out
    log("Getting the model converter ready...")
    os.makedirs(os.path.dirname(out), exist_ok=True)
    said = ""
    for cxx in compilers(tc, tools):
        r = subprocess.run(cxx + ["-std=c++20", "-O2", "-o", out + ".new", os.path.join(src, "ninja2glb.cpp"),
                                  os.path.join(src, "gear_icon.cpp")], capture_output=True, text=True)
        if r.returncode == 0:
            os.replace(out + ".new", out)
            return out
        said = r.stderr
    for line in said.splitlines()[-15:]:
        log("  " + line)
    fail("The model converter could not be built.", "Install the game with its setup first; it checks the compiler.")


def read_disc(source, dtk, work):
    """the three archives the builder needs, out of a disc image or an unpacked disc folder"""
    if os.path.isdir(source):
        for d, _, names in os.walk(source):
            if all(n in names for n in ARCHIVES):
                return d
        fail("That folder has no Zero Gravity disc files (Image1.cvm, Image2.cvm, Image3.cvm).")
    for n, name in enumerate(ARCHIVES):
        log("Reading your Zero Gravity disc (%d of %d)..." % (n + 1, len(ARCHIVES)))
        r = subprocess.run([dtk, "--no-color", "vfs", "cp", "-q", "%s:files/%s" % (source, name), work + os.sep],
                           capture_output=True, text=True)
        if r.returncode or not os.path.isfile(os.path.join(work, name)):
            for line in (r.stderr or r.stdout).splitlines()[-4:]:
                log("  " + line)
            fail("This is not a Sonic Riders: Zero Gravity disc image.",
                 "It must be the Wii game, North American version, as .iso, .rvz, .wbfs or another usual format.")
    return work


def deliver():
    """from this folder to where the game runs; returns what the player does next"""
    if not MAC:
        return "Start the game: Silver and Blaze are on the third row of Player Entry."
    import setup_mac
    said = []
    data = setup_mac.MAC_DATA
    if os.path.isdir(data):
        for folder in FOLDERS:
            if os.path.isdir(os.path.join(ROOT, folder)):
                shutil.copytree(os.path.join(ROOT, folder), os.path.join(data, folder), dirs_exist_ok=True)
        for name in os.listdir(os.path.join(ROOT, "mods")) if os.path.isdir(os.path.join(ROOT, "mods")) else []:
            if name.startswith("Zero Gravity"):
                shutil.copytree(os.path.join(ROOT, "mods", name), os.path.join(data, "mods", name), dirs_exist_ok=True)
        said.append("On this Mac: start Riders Rebuilt. Silver and Blaze are on the third row of Player Entry.")
    ipa = os.path.join(setup_mac.IPA_DIR, "SonicRiders.ipa")
    if os.path.isfile(ipa):
        setup_mac.add_extras_to_ipa(ipa)
        said.append("On your iPhone / iPad: install %s once more, the way you did before (Sideloadly). Your saves stay." % ipa)
    return "\n".join(said) or "They come with the game when you install it from this folder."


def main():
    import json
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("source", nargs="?", default="", help="your Zero Gravity disc image, or the unpacked disc's folder")
    ap.add_argument("--riders", default="", help="your Sonic Riders (USA) disc image (default: the one the game uses)")
    ap.add_argument("--tools", default=tools_dir(), help="the setup's tools folder")
    a = ap.parse_args()
    with open(S.LOG, "w", encoding="utf-8") as f:
        f.write("Add Silver and Blaze %s\n" % time.strftime("%Y-%m-%d %H:%M:%S"))
    if platform.system() not in ("Darwin", "Linux"):
        fail("On Windows use the launcher's Mods page.")
    with open(os.path.join(ROOT, "setup", "toolchain.json"), encoding="utf-8") as f:
        tc = json.load(f)
    tools = os.path.abspath(os.path.expanduser(a.tools))
    os.makedirs(tools, exist_ok=True)
    riders = riders_image(a.riders, tc, tools)
    log("Your Sonic Riders disc: %s" % riders)
    source = a.source or pick("Pick your Sonic Riders: Zero Gravity disc image (Wii, North American version)")
    source = os.path.abspath(os.path.expanduser(source)) if source else ""
    if not source or not os.path.exists(source):
        fail("No Zero Gravity disc image was picked.", "Run this again when you have it. The game plays without it.")
    if shutil.disk_usage(tools).free < 5 << 30:
        fail("Not enough free disk space: about 5 GB is needed for a few minutes (it is given back).")
    dtk = os.path.join(S.ensure_tool(tc["mac"]["dtk"] if MAC else tc["linux"]["dtk"][arch()], tools), "dtk")
    if MAC:
        subprocess.run(["xattr", "-dr", "com.apple.quarantine", dtk], capture_output=True)
    n2g = model_converter(tc, tools)
    work = tempfile.mkdtemp(prefix="zg-disc-", dir=tools)
    try:
        data = read_disc(source, dtk, work)
        log("Building Silver and Blaze (a minute or two)...")
        p = subprocess.Popen([sys.executable, "-I", os.path.join(ROOT, "tools", "zg_build_characters.py"), data, ROOT,
                              "--ninja2glb", n2g, "--keep-gear", "--riders", riders,
                              "--templates", os.path.join(ROOT, "tools", "zg_templates")],
                             stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
        ok = False
        for line in p.stdout:
            line = line.rstrip()
            m = re.match(r"STEP (\d+)/(\d+) (.+)$", line)
            if m:
                log("[%s/%s] %s" % m.groups())
            elif line == "DONE":
                ok = True
            elif line:
                with open(S.LOG, "a", encoding="utf-8") as f:
                    f.write("  " + line + "\n")
        if p.wait() or not ok:
            fail("Silver and Blaze could not be built from this disc.", "add-characters.log in this folder says why (attach it to a report).")
        log("Building the Gravity Stages (about ten minutes)...")
        p = subprocess.Popen([sys.executable, "-I", os.path.join(ROOT, "tools", "zg_build_stages.py"), data, riders, ROOT],
                             stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
        for line in p.stdout:
            log("  " + line.rstrip())
        if p.wait():
            log("The Gravity Stages could not be built; Silver and Blaze are in.")
    finally:
        shutil.rmtree(work, ignore_errors=True)
    S.keep_characters()
    said = deliver()
    log("Silver and Blaze are in.", "green")
    log(said)
    log("You can delete your Zero Gravity disc image now if you want the space: the game and later updates don't need it.")


if __name__ == "__main__":
    main()
