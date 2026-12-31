#!/usr/bin/env python3
"""Sonic Riders setup for Linux and the Steam Deck (started by SonicRidersSetup.sh).

    python3 tools/setup_linux.py [--iso IMAGE] [--yes] [--tools DIR] [--compiler auto|system|zig]
                                 [--desktop-shortcut yes|no]

The same steps as the Windows setup (setup/setup.ps1), for the PC version only:
  1. check your disc image (Sonic Riders USA, GXEE8P revision 0, SHA-1 of the Redump dump)
  2. download the tools, each checked by SHA-256 (setup/toolchain.json "linux" + "imgui"):
     decomp-toolkit, ninja, Dear ImGui, and only when the system lacks them: SDL2's headers and
     the zig C/C++ compiler (SteamOS has no compiler and a read-only system, so nothing is installed
     into the system and no root rights are needed)
  3. extract main.dol and _Main.rel from the image
  4. analyse the game code (decomp-toolkit)
  5. recompile and build (configure.py --toolchain linux, ninja)
  6. a launcher ("Sonic Riders.sh"), a menu entry, and how to add it to Steam
Everything stays in this folder and the tools folder (default ~/.local/share/SonicRidersSetup/tools).
Standard library only. Nothing from the game leaves this machine.
"""
import argparse
import hashlib
import json
import os
import platform
import re
import shlex
import shutil
import stat
import subprocess
import sys
import tarfile
import time
import urllib.request
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ISO_SHA1 = "ce0cecf57034bef8bab7d6f588ce92c85a849613"
LOG = os.path.join(ROOT, "setup.log")
STEPS = 6
FAILED = "SETUP FAILED"  # the first words of a failure (tools/add_characters.py has its own)
# --prepare (RecompLauncher's setup step, RidersRebuilt.sh): "progress 0.4 text" lines, the reason of a failure last,
# and nothing written outside the game's folder
PREPARE = False
STEP_AT = (0, 0.01, 0.03, 0.25, 0.28, 0.32, 0.97, 1)  # where each step starts, 0-1
BUILD_AT = (0.32, 0.97)
_step = 0


def log(msg="", color=""):
    codes = {"green": "32", "yellow": "33", "red": "31", "cyan": "36"}
    if color and sys.stdout.isatty():
        print("\033[%sm%s\033[0m" % (codes[color], msg), flush=True)
    else:
        print(msg, flush=True)
    with open(LOG, "a", encoding="utf-8") as f:
        f.write(msg + "\n")


def progress(part, msg):
    if PREPARE:
        print("progress %.3f %s" % (part, msg), flush=True)


def step(n, msg):
    global _step
    _step = n
    progress(STEP_AT[n], msg)
    log()
    log("== %d/%d  %s" % (n, STEPS, msg), "cyan")


def fail(msg, hint=""):
    if PREPARE:
        with open(LOG, "a", encoding="utf-8") as f:
            f.write("SETUP FAILED: %s\n%s\n" % (msg, hint))
        if _step == 1:  # the disc image: the launcher asks for another one
            print("wrong-input game " + msg, flush=True)
        print(msg, flush=True)
        if hint:
            print(hint, flush=True)
        sys.exit(1)
    log()
    log(FAILED + ": " + msg, "red")
    if hint:
        log(hint, "yellow")
    log("The whole log is in %s in this folder; attach it if you report a problem." % os.path.basename(LOG))
    sys.exit(1)


def ask(question, default, assume_yes):
    if assume_yes or not sys.stdin.isatty():
        return default
    try:
        a = input("%s [%s] " % (question, default)).strip()
    except EOFError:
        return default
    return a or default


# Silver and Blaze as built once from the player's Zero Gravity disc (tools/add_characters.py), kept outside the release
# folders: a later version unpacked into a new folder takes them from here, so the disc is never needed again
KEPT = os.path.join(os.path.expanduser("~"), ".local", "share", "SonicRidersSetup", "silver-blaze")
KEPT_FOLDERS = ("characters", "gear", "voices")


def copy_missing(src, dst):
    """the files under src that dst does not have yet; returns how many"""
    n = 0
    for d, _, names in os.walk(src):
        for name in names:
            to = os.path.join(dst, os.path.relpath(os.path.join(d, name), src))
            if not os.path.exists(to):
                os.makedirs(os.path.dirname(to), exist_ok=True)
                shutil.copy2(os.path.join(d, name), to)
                n += 1
    return n


def keep_characters():
    if os.path.isdir(KEPT):
        shutil.rmtree(KEPT)
    for folder in KEPT_FOLDERS:
        if os.path.isdir(os.path.join(ROOT, folder)):
            copy_missing(os.path.join(ROOT, folder), os.path.join(KEPT, folder))


def restore_characters(*more):
    """before a build: racers built with an earlier version come along (this version's own files stay as they are)"""
    if os.path.isfile(os.path.join(ROOT, "characters", "Silver", "body.pack")):
        return
    for place in (KEPT,) + more:
        if os.path.isfile(os.path.join(place, "characters", "Silver", "body.pack")):
            for folder in KEPT_FOLDERS:
                if os.path.isdir(os.path.join(place, folder)):
                    copy_missing(os.path.join(place, folder), os.path.join(ROOT, folder))
            log("Silver and Blaze from your earlier version are in (no disc needed).", "green")
            return


def offer_characters(assume_yes):
    """at the end of a setup: Silver and Blaze, for players who own Zero Gravity (tools/add_characters.py)"""
    if PREPARE or os.path.isfile(os.path.join(ROOT, "characters", "Silver", "body.pack")):
        return
    again = '"Add Silver and Blaze" in this folder'
    if assume_yes or not sys.stdin.isatty():
        log("Silver and Blaze: do you own Sonic Riders: Zero Gravity (Wii)? Run %s." % again)
        return
    log()
    log("NEW: Silver the Hedgehog and Blaze the Cat can race, built here from your own Sonic Riders: Zero Gravity disc", "cyan")
    log("image (Wii, North American version). It takes about a minute, and you need that image only this once.")
    if ask("Do you have it and want to add them now? (y/n)", "n", False).lower().startswith("y"):
        subprocess.run([sys.executable, os.path.join(ROOT, "tools", "add_characters.py")])
    log("You can add them, or try again, any time: %s." % again)


def run(what, cmd, cwd=ROOT, env=None):
    """Run a command; its output goes to the screen and setup.log."""
    log("> " + what)
    with open(LOG, "a", encoding="utf-8") as f:
        f.write("  $ %s\n" % " ".join(cmd))
    e = dict(os.environ, **(env or {}))
    p = subprocess.Popen(cmd, cwd=cwd, env=e, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
    tail = []
    with open(LOG, "a", encoding="utf-8") as f:
        for line in p.stdout:
            f.write("  " + line)
            tail = (tail + [line.rstrip()])[-30:]
            m = re.match(r"\[(\d+)/(\d+)\]", line) if PREPARE else None
            if m:  # ninja's counter
                n, of = int(m.group(1)), int(m.group(2))
                progress(BUILD_AT[0] + (BUILD_AT[1] - BUILD_AT[0]) * min(n, of) / max(of, 1), "Building the game: %d of %d" % (n, of))
                continue
            if line.startswith("[") or "error" in line.lower() or "RECOMP" in line:
                print("  " + line.rstrip()[:160], flush=True)
    if p.wait() != 0:
        log("\n".join("  " + t for t in tail[-12:]))
        fail("%s failed (exit code %d)." % (what, p.returncode))


# ---------------------------------------------------------------- RecompLauncher's setup step
def release_version():
    try:
        with open(os.path.join(ROOT, "VERSION"), encoding="utf-8") as f:
            return f.readline().strip()
    except OSError:
        return ""


def prepared_file():
    return os.path.join(os.environ.get("RECOMPLAUNCHER_DATA") or os.path.join(ROOT, "build"), "prepared.txt")


def kept_iso():
    """the disc image an earlier setup kept in baserom/ ("" when there is none)"""
    d = os.path.join(ROOT, "baserom")
    names = sorted(n for n in os.listdir(d) if n.lower().endswith(".iso")) if os.path.isdir(d) else []
    return next((os.path.join(d, n) for n in names if os.path.isfile(os.path.join(d, n))), "")


def prepare_begin(exe, iso):
    """--prepare runs again after every new version: a game that is already this version is left alone. Returns the
    disc image to use; without a picked one, the kept one. prepared.txt goes away until the build has finished, so a
    cancelled one never looks finished."""
    global PREPARE, _step
    PREPARE, _step = True, 1
    version, mark = release_version(), prepared_file()
    if version and os.path.isfile(exe) and os.path.isfile(os.path.join(ROOT, "Sonic Riders.sh")) and kept_iso():
        with open(exe, "rb") as f:
            if version.encode() in f.read():
                prepare_done()
                print("progress 1 Already built", flush=True)
                sys.exit(0)
    if os.path.isfile(mark):
        os.remove(mark)
    iso = iso or kept_iso()
    if not iso:
        fail("Pick your Sonic Riders (USA) disc image.")
    return iso


def prepare_done():
    os.makedirs(os.path.dirname(prepared_file()), exist_ok=True)
    with open(prepared_file(), "w", encoding="utf-8") as f:
        f.write(release_version() + "\n")


def keep_iso(iso, iso_size):
    """the disc image into this folder's baserom/, where the game reads it"""
    baserom = os.path.join(ROOT, "baserom")
    os.makedirs(baserom, exist_ok=True)
    if any(n.endswith(".iso") and os.path.getsize(os.path.join(baserom, n)) == iso_size
           for n in os.listdir(baserom) if os.path.exists(os.path.join(baserom, n))):
        return
    dest = os.path.join(baserom, os.path.basename(iso) if iso.endswith(".iso") else "SonicRiders.iso")
    if os.path.lexists(dest):
        os.remove(dest)
    try:
        os.link(iso, dest)
        log("Linked the disc image into baserom/.")
    except OSError:
        if PREPARE and not os.environ.get("RIDERS_UPDATE"):  # a real copy: the game plays, and updates build, without the player's file
            log("Copying the disc image into baserom/ ...")
            shutil.copyfile(iso, dest + ".part")
            os.replace(dest + ".part", dest)
        else:
            os.symlink(iso, dest)
            log("Linked the disc image into baserom/ (a symbolic link: keep the image where it is).")


def install_exe(built, exe):
    """under another name first, so a setup stopped in the middle never leaves half a program"""
    os.makedirs(os.path.dirname(exe), exist_ok=True)
    shutil.copy2(built, exe + ".new")
    os.replace(exe + ".new", exe)


# ---------------------------------------------------------------- disc image
def pick_iso():
    """A file dialog where there is one (KDE on the Steam Deck: kdialog; GNOME: zenity), else a typed path."""
    title = "Select your Sonic Riders (USA) disc image (GXEE8P, revision 0)"
    home = os.path.expanduser("~")
    gui = os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY")
    for cmd in (["kdialog", "--title", title, "--getopenfilename", home, "*.iso *.gcm *.rvz *.wia|GameCube disc image"],
                ["zenity", "--file-selection", "--title=" + title, "--file-filter=GameCube disc image | *.iso *.gcm *.rvz *.wia"]):
        if gui and shutil.which(cmd[0]):
            r = subprocess.run(cmd, capture_output=True, text=True)
            if r.returncode == 0 and r.stdout.strip():
                return r.stdout.strip()
    if sys.stdin.isatty():
        p = input("Path of your disc image (.iso or .rvz; you can drag the file into this window): ").strip()
        return p.strip("'\"")
    return ""


def convert_if_compressed(iso, zstd_dir=None, zstd_help=""):
    """Dolphin's RVZ / WIA image -> a plain ISO in this folder's baserom/ (tools/rvz2iso.py); else unchanged.
    zstd_dir: an unpacked 'zstandard' wheel for zstd RVZ (the Mac setup); zstd_help: the plain-words message when
    zstd still can't be read."""
    if not os.path.isfile(iso):
        return iso
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import rvz2iso
    if not rvz2iso.is_compressed_image(iso):
        return iso
    out_dir = os.path.join(ROOT, "baserom")
    os.makedirs(out_dir, exist_ok=True)
    dst = os.path.join(out_dir, os.path.splitext(os.path.basename(iso))[0] + ".iso")
    log("This is a compressed RVZ/WIA image; converting it to an ISO (about a minute): %s" % dst)
    try:
        rvz2iso.convert(iso, dst, ISO_SHA1, zstd_dir)
    except Exception as e:
        try:
            os.remove(dst + ".part")
        except OSError:
            pass
        if zstd_help and isinstance(e, rvz2iso.NeedZstd):
            fail(*zstd_help)
        if isinstance(e, rvz2iso.NotExact):
            fail(str(e), e.hint)
        fail("Could not convert the image: %s" % e)
    return dst


def convert_image(iso, lx, tools_arg, arch):
    """An RVZ/WIA image -> an ISO (convert_if_compressed). zstd RVZ (Dolphin's default) needs zstd in Python:
    3.14+ may have it built in; otherwise the pinned 'zstandard' wheel for this python3's version and CPU
    (toolchain.json "linux"."zstandard") is downloaded, only when a compressed image is picked."""
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import rvz2iso
    if not os.path.isfile(iso) or not rvz2iso.is_compressed_image(iso):
        return iso
    zstd_dir = None
    try:
        from compression import zstd  # noqa: F401  (Python 3.14+ built with zstd)
    except ImportError:
        spec = lx.get("zstandard", {}).get("cp%d%d" % sys.version_info[:2], {}).get(arch)
        if spec:
            tools = os.path.abspath(os.path.expanduser(tools_arg))
            os.makedirs(tools, exist_ok=True)
            zstd_dir = ensure_tool(spec, tools)
    help_ = ("This computer can't unpack this kind of RVZ file.",
             "Convert it to an ISO in Dolphin (right-click the game > Convert File > Format: ISO), "
             "then run the setup again and pick the .iso.")
    return convert_if_compressed(iso, zstd_dir, help_)


def check_iso(iso):
    if not os.path.isfile(iso):
        fail("Disc image not found: %s" % iso)
    size = os.path.getsize(iso)
    log("Image: %s (%s bytes)" % (iso, format(size, ",")))
    with open(iso, "rb") as f:
        hdr = f.read(8)
    disc_id = hdr[:6].decode("ascii", "replace")
    if disc_id != "GXEE8P":
        fail("This image's game ID is '%s'; Sonic Riders (USA) is GXEE8P." % disc_id,
             "Only the USA release is supported (PAL GXEP8P and Japanese GXEJ8P are not).")
    if hdr[7] != 0:
        fail("This is revision %d of the disc; revision 0 is supported." % hdr[7])
    log("Checking the image's SHA-1 (about 10-30 seconds)...")
    h = hashlib.sha1()
    with open(iso, "rb") as f:
        for chunk in iter(lambda: f.read(8 << 20), b""):
            h.update(chunk)
    log("SHA-1: " + h.hexdigest())
    if h.hexdigest() != ISO_SHA1:
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        import rvz2iso
        fail(rvz2iso.NOT_EXACT, rvz2iso.not_exact_hint(ISO_SHA1))
    log("Disc image OK: Sonic Riders (USA), GXEE8P revision 0.", "green")
    return size


# ---------------------------------------------------------------- tools
def download(url, sha256, dl_dir):
    os.makedirs(dl_dir, exist_ok=True)
    dest = os.path.join(dl_dir, url.rsplit("/", 1)[1])
    if os.path.isfile(dest) and sha_file(dest) == sha256:
        return dest
    log("Downloading %s" % url)
    tmp = dest + ".part"
    req = urllib.request.Request(url, headers={"User-Agent": "SonicRidersSetup/1.0"})
    for attempt in range(3):
        try:
            with urllib.request.urlopen(req, timeout=60) as r, open(tmp, "wb") as f:
                total = int(r.headers.get("Content-Length") or 0)
                got, last = 0, 0.0
                while True:
                    b = r.read(1 << 20)
                    if not b:
                        break
                    f.write(b)
                    got += len(b)
                    if total and sys.stdout.isatty() and time.time() - last > 0.5:
                        last = time.time()
                        print("\r  %d of %d MB" % (got >> 20, total >> 20), end="", flush=True)
            if sys.stdout.isatty():
                print()
            break
        except OSError as e:
            if attempt == 2:
                fail("Download failed: %s (%s)" % (url, e), "Check the internet connection and run the setup again.")
            log("  retrying (%s)" % e, "yellow")
            time.sleep(3)
    got = sha_file(tmp)
    if got != sha256:
        os.remove(tmp)
        fail("The download of %s does not match its SHA-256 (got %s, expected %s)." % (url, got, sha256),
             "Run the setup again; if it keeps failing, report it.")
    os.replace(tmp, dest)
    return dest


def sha_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(8 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def ensure_tool(spec, tools):
    """Download + unpack one toolchain.json entry into tools/<dir>, once (a marker holds its hash)."""
    d = os.path.join(tools, spec["dir"])
    mark = os.path.join(d, ".setup-ok")
    if os.path.isfile(mark) and open(mark).read().strip() == spec["sha256"]:
        return d
    f = download(spec["url"], spec["sha256"], os.path.join(tools, "downloads"))
    if os.path.isdir(d):
        shutil.rmtree(d)
    stage = d + ".extract"
    if os.path.isdir(stage):
        shutil.rmtree(stage)
    os.makedirs(stage)
    log("Extracting %s" % os.path.basename(f))
    if spec["kind"] == "file":
        shutil.copyfile(f, os.path.join(stage, spec["name"]))
    elif spec["kind"] == "zip":
        with zipfile.ZipFile(f) as z:
            for info in z.infolist():
                out = os.path.realpath(os.path.join(stage, info.filename))
                if not out.startswith(os.path.realpath(stage) + os.sep):
                    fail("Unsafe path in %s: %s" % (f, info.filename))
                z.extract(info, stage)
                mode = info.external_attr >> 16
                if mode & 0o111:
                    os.chmod(out, 0o755)
    else:
        with tarfile.open(f) as t:
            if hasattr(tarfile, "data_filter"):
                t.extractall(stage, filter="data")
            else:
                for m in t.getmembers():
                    out = os.path.realpath(os.path.join(stage, m.name))
                    if not out.startswith(os.path.realpath(stage) + os.sep) or m.isdev():
                        fail("Unsafe path in %s: %s" % (f, m.name))
                t.extractall(stage)
    src = os.path.join(stage, spec["strip"]) if spec.get("strip") else stage
    os.rename(src, d)
    if os.path.isdir(stage):
        shutil.rmtree(stage)
    for name in os.listdir(d):  # single programs (dtk, ninja) must be executable
        p = os.path.join(d, name)
        if os.path.isfile(p) and spec["kind"] in ("file", "zip") and name in ("dtk", "ninja"):
            os.chmod(p, os.stat(p).st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)
    with open(mark, "w") as m:
        m.write(spec["sha256"])
    return d


def system_sdl_headers():
    """True when configure.py will find SDL.h itself (same search: sdl2-config, then /usr/include/SDL2)."""
    if os.path.isfile("/usr/include/SDL2/SDL.h"):
        return True
    if shutil.which("sdl2-config"):
        try:
            r = subprocess.run(["sdl2-config", "--cflags"], capture_output=True, text=True, timeout=20)
        except OSError:
            return False
        return any(f.startswith("-I") and os.path.isfile(os.path.join(f[2:], "SDL.h")) for f in r.stdout.split())
    return False


def system_compiler():
    """Pick a system pair that can compile the generated C and link C++."""
    for cc, cxx in (("clang", "clang++"), ("gcc", "g++"), ("cc", "c++")):
        if shutil.which(cc) and shutil.which(cxx):
            if musttail_works(cc) and compiler_works([cxx]):
                return cc, cxx
    return None


def musttail_works(cc):
    """Generated guest calls require a guaranteed tail call, even without optimization."""
    probe = """\
extern void target(void *ctx);
void caller(void *ctx) { __attribute__((musttail)) return target(ctx); }
"""
    try:
        result = subprocess.run([cc, "-std=gnu11", "-Werror", "-x", "c", "-c", "-o", os.devnull, "-"],
                                input=probe, capture_output=True, text=True, timeout=20)
    except (OSError, subprocess.TimeoutExpired):
        return False
    return result.returncode == 0


def zig_target(arch):
    """Use Zig's bundled libc headers/startup files, with this machine's glibc ABI.

    Native mode probes a system C compiler for libc development files. On SteamOS
    that can fail with LibCStdLibHeaderNotFound even though runtime glibc is present.
    An explicit GNU target avoids that probe; musl would not match system SDL2/GL.
    """
    if arch not in ("x86_64", "aarch64"):
        fail("Unsupported Linux compiler architecture: %s" % arch)
    try:
        libc = os.confstr("CS_GNU_LIBC_VERSION") or ""
    except (OSError, ValueError):
        libc = ""
    parts = libc.split()
    version = parts[1].split(".") if len(parts) == 2 and parts[0] == "glibc" else []
    if len(version) != 2 or not all(p.isdecimal() for p in version):
        fail("Could not determine this system's glibc version.",
             "The downloaded compiler needs a glibc-based Linux system (such as SteamOS). Attach setup.log to a report.")
    return "%s-linux-gnu.%s" % (arch, parts[1])


def write_zig_wrappers(zig, tools, arch):
    target = zig_target(arch)
    log("Zig target: %s (bundled development files, system glibc/SDL2/OpenGL)." % target)
    # Ninja runs $cc/$cxx through the shell; keep the existing no-spaces tools rule.
    wrap = os.path.join(tools, "zig-bin")
    if " " in wrap and not PREPARE:
        fail("The tools folder must not contain spaces: %s" % tools, "Pass another one with --tools DIR.")
    os.makedirs(wrap, exist_ok=True)
    commands = []
    for name, sub in (("zig-cc", "cc"), ("zig-c++", "c++")):
        p = os.path.join(wrap, name)
        with open(p, "w", newline="\n") as f:
            f.write('#!/bin/sh\nexport ZIG_GLOBAL_CACHE_DIR=%s\nexec %s %s -target %s "$@"\n'
                    % (shlex.quote(os.path.join(tools, "zig-cache")), shlex.quote(zig), sub, target))
        os.chmod(p, 0o755)
        commands.append(p)
    return commands


def static_cxx_runtime_works(cxx, tmp_dir=None):
    """configure.py links libstdc++ statically; Fedora-family systems (Nobara, Bazzite) need the separate
    libstdc++-static package for that. False when that link fails (the build then uses the shared one)."""
    return compiler_works(cxx, tmp_dir, ["-static-libstdc++", "-static-libgcc"])


def compiler_works(cxx, tmp_dir=None, extra=()):
    tmp_dir = tmp_dir or os.path.join(ROOT, "build")
    os.makedirs(tmp_dir, exist_ok=True)
    src = os.path.join(tmp_dir, "cc_test.cpp")
    with open(src, "w") as f:
        f.write("#include <threads.h>\n#include <cstdio>\nint main(){std::printf(\"ok\\n\");return 0;}\n")
    try:
        r = subprocess.run(cxx + ["-std=c++20", src, "-o", os.path.join(tmp_dir, "cc_test")] + list(extra),
                           capture_output=True, text=True)
    except OSError as e:  # the compiler (or its wrapper) can't be started at all
        compiler_works.last_error = str(e)
        return False
    compiler_works.last_error = (r.stdout + r.stderr).strip()
    return r.returncode == 0


compiler_works.last_error = ""


# ---------------------------------------------------------------- install
def write_launcher(exe):
    path = os.path.join(ROOT, "Sonic Riders.sh")
    with open(path, "w", newline="\n") as f:
        f.write('#!/bin/sh\n'
                '# Starts the Sonic Riders PC port from this folder (its disc image link, saves/ and settings live here).\n'
                'cd "$(dirname "$0")" || exit 1\n'
                '# from a terminal the log shows there; otherwise (menu, Steam) it goes to sonicriders.log here,\n'
                '# the four runs before it kept as sonicriders.prev.log (the last) .. sonicriders.prev4.log\n'
                '[ -t 2 ] && exec ./{exe} "$@"\n'
                '[ -f sonicriders.prev3.log ] && mv -f sonicriders.prev3.log sonicriders.prev4.log\n'
                '[ -f sonicriders.prev2.log ] && mv -f sonicriders.prev2.log sonicriders.prev3.log\n'
                '[ -f sonicriders.prev.log ] && mv -f sonicriders.prev.log sonicriders.prev2.log\n'
                '[ -f sonicriders.log ] && mv -f sonicriders.log sonicriders.prev.log\n'
                'exec ./{exe} "$@" 2>sonicriders.log\n'.format(exe=os.path.relpath(exe, ROOT)))
    os.chmod(path, 0o755)
    return path


def desktop_entry(launcher, icon, name="Sonic Riders", comment="Sonic Riders (native PC port; your own disc image)"):
    def q(p):  # the Exec key quotes arguments with spaces (Desktop Entry spec)
        return '"%s"' % p.replace("\\", "\\\\").replace('"', '\\"').replace("$", "\\$").replace("`", "\\`")
    lines = ["[Desktop Entry]", "Type=Application", "Name=%s" % name,
             "Comment=%s" % comment,
             "Exec=%s" % q(launcher), "Path=%s" % ROOT, "Terminal=false", "Categories=Game;"]
    if icon:
        lines.append("Icon=%s" % icon)
    return "\n".join(lines) + "\n"


def main():
    ap = argparse.ArgumentParser(description="Sonic Riders setup for Linux / Steam Deck")
    ap.add_argument("--iso", default="", help="your Sonic Riders (USA) disc image (GXEE8P revision 0, 1.4 GB .iso)")
    ap.add_argument("--yes", action="store_true", help="no questions (needs --iso)")
    ap.add_argument("--tools", default=os.path.join(os.path.expanduser("~"), ".local", "share", "SonicRidersSetup", "tools"),
                    help="where the downloaded tools go (default ~/.local/share/SonicRidersSetup/tools)")
    ap.add_argument("--compiler", choices=["auto", "system", "zig"], default="auto",
                    help="auto: a system compiler with musttail support, else download Zig (default)")
    ap.add_argument("--desktop-shortcut", choices=["", "yes", "no"], default="", help="also put a shortcut on the desktop")
    ap.add_argument("--prepare", action="store_true", help="for launchers: see RidersRebuilt.sh")
    a = ap.parse_args()

    with open(LOG, "w", encoding="utf-8") as f:
        f.write("Sonic Riders setup (Linux) %s\n" % time.strftime("%Y-%m-%d %H:%M:%S"))
    if a.prepare:
        a.iso = prepare_begin(os.path.join(ROOT, "build", "host-linux", "sonicriders"), a.iso)
        if os.environ.get("RECOMPLAUNCHER_DATA"):
            a.tools = os.path.join(os.environ["RECOMPLAUNCHER_DATA"], "tools")
    log("Sonic Riders setup for Linux / Steam Deck")
    log("System: %s %s, Python %s" % (platform.system(), platform.machine(), platform.python_version()))
    try:
        with open("/etc/os-release") as f:
            name = [l.split("=", 1)[1].strip().strip('"') for l in f if l.startswith("PRETTY_NAME=")]
        if name:
            log("Distribution: %s" % name[0])
    except OSError:
        pass
    if platform.system() != "Linux":
        fail("This setup is for Linux. On Windows use SonicRidersSetup.bat.")
    if not os.path.isfile(os.path.join(ROOT, "configure.py")) or not os.path.isfile(os.path.join(ROOT, "tools", "recomp", "gcrecomp.py")):
        fail("This does not look like the complete release folder (configure.py / tools are missing).",
             "Extract the whole zip first, then run SonicRidersSetup.sh from inside it.")
    if " " in ROOT or not ROOT.isascii():
        log("Note: this folder's path has spaces or non-English letters; if the build fails, move it to e.g. ~/SonicRiders.", "yellow")
    arch = {"amd64": "x86_64", "arm64": "aarch64"}.get(platform.machine().lower(), platform.machine().lower())
    tc = json.load(open(os.path.join(ROOT, "setup", "toolchain.json"), encoding="utf-8"))
    lx = tc["linux"]
    if arch not in lx["dtk"]:
        fail("This CPU (%s) is not supported; x86_64 (Steam Deck, PCs) and aarch64 are." % arch)

    # 1 -------------------------------------------------------------
    step(1, "Your disc image")
    iso = a.iso
    if not iso:
        if a.yes:
            fail("--iso is required with --yes.")
        iso = pick_iso()
        if not iso:
            fail("No disc image selected.", "Run it again and pick the image, or pass it: ./SonicRidersSetup.sh --iso /path/to/image.iso")
    iso = convert_image(os.path.abspath(os.path.expanduser(iso)), lx, a.tools, arch)
    iso_size = check_iso(iso)

    restore_characters()

    # 2 -------------------------------------------------------------
    step(2, "Tools (downloaded once, checked by SHA-256)")
    tools = os.path.abspath(os.path.expanduser(a.tools))
    os.makedirs(tools, exist_ok=True)
    log("Tools folder: %s" % tools)
    dtk = os.path.join(ensure_tool(lx["dtk"][arch], tools), "dtk")
    ninja = os.path.join(ensure_tool(lx["ninja"][arch], tools), "ninja")
    imgui = ensure_tool(tc["imgui"], tools)
    conf_args = ["--imgui", imgui]
    cc = None if a.compiler == "zig" else system_compiler()
    if a.compiler == "system" and not cc:
        fail("No system compiler can build the game (C musttail support and a working C++ linker are required).",
             "Run with --compiler auto to download Zig, or install a compatible Clang or GCC toolchain.")
    # Explicit-target Zig uses bundled libc headers and does not search the host's
    # multiarch include directories. Debian/Ubuntu SDL_config.h redirects there;
    # use our pinned portable SDL headers with Zig, even if system SDL.h exists.
    # Only the headers are downloaded: configure.py still links system SDL2/GL.
    if not cc or not system_sdl_headers():
        conf_args += ["--sdl", ensure_tool(lx["sdl2_headers"], tools)]
        log("SDL2 headers: downloaded (the game uses the system's SDL2 library).")
    if cc:
        log("Compiler: the system's %s / %s." % cc)
        conf_args += ["--cc", cc[0], "--cxx", cc[1]]
        if not static_cxx_runtime_works([cc[1]]):
            log("No static libstdc++ (libstdc++-static not installed): linking the system's shared one.")
            conf_args.append("--shared-cxx-runtime")
    else:
        if a.compiler == "auto":
            log("No compatible system C/C++ compiler found. Using the bundled Zig toolchain.")
        zig = os.path.join(ensure_tool(lx["zig"][arch], tools), "zig")
        log("Compiler: zig (%s), no system compiler needed." % os.path.basename(os.path.dirname(zig)))
        zig_cc, zig_cxx = write_zig_wrappers(zig, tools, arch)
        if not musttail_works(zig_cc):
            fail("The downloaded Zig C compiler failed the musttail check.", "Report it with setup.log attached.")
        conf_args += ["--cc", zig_cc, "--cxx", zig_cxx]
        if not compiler_works([zig_cxx]):
            for line in compiler_works.last_error.splitlines()[-25:]:  # zig's own words, for the bug report
                log("  zig: " + line)
            fail("The downloaded zig compiler does not work on this system.", "Report it with setup.log attached.")
    log("decomp-toolkit, ninja, Dear ImGui and a compiler ready.", "green")

    # 3 -------------------------------------------------------------
    step(3, "Extracting the game code from your disc image")
    # the build happens in one folder kept in the tools folder for every version (tools/build_workdir.py): an
    # update copies in only the changed files and rebuilds only what they touch, not the whole game again
    work = os.path.join(tools, "build")
    log("Build folder (kept for updates): %s" % work)
    run("copy this version's changed files to the build folder",
        [sys.executable, "-I", os.path.join(ROOT, "tools", "build_workdir.py"), "sync", ROOT, work])
    os.makedirs(os.path.join(work, "baserom"), exist_ok=True)
    run("extract main.dol and _Main.rel", [sys.executable, "-I", "tools/extract_iso.py", iso, "baserom", "--no-verify-iso"], cwd=work)
    keep_iso(iso, iso_size)
    os.makedirs(os.path.join(ROOT, "build"), exist_ok=True)
    icon = os.path.join(ROOT, "setup", "icon.png")  # the fan-made icon by cedry2kio (README credits)
    if not os.path.isfile(icon):
        log("No program icon (setup/icon.png is missing); the game works without it.", "yellow")
        icon = ""

    # 4 -------------------------------------------------------------
    step(4, "Analysing the game code")
    run("decomp-toolkit analysis", [sys.executable, "-I", "tools/build_workdir.py", "dtk", work, dtk], cwd=work)

    # 5 -------------------------------------------------------------
    step(5, "Recompiling and building (the first time takes a while; updates only rebuild what changed)")
    if " " in tools:  # the build's commands are split at spaces: name the tools from the build folder (<tools>/build)
        conf_args = [os.path.relpath(x, work) if x.startswith(tools + os.sep) else x for x in conf_args]
    run("configure", [sys.executable, "configure.py", "--target", "host", "--toolchain", "linux", "--content", ROOT] + conf_args, cwd=work)
    run("build the Linux version", [ninja], cwd=work)
    built = os.path.join(work, "build", "host-linux", "sonicriders")
    if not os.path.isfile(built):
        fail("The build finished but %s is missing." % built)
    exe = os.path.join(ROOT, "build", "host-linux", "sonicriders")
    install_exe(built, exe)
    log("Built %s" % os.path.relpath(exe, ROOT), "green")

    # 6 -------------------------------------------------------------
    step(6, "Installing")
    launcher = write_launcher(exe)
    log("Created the launcher 'Sonic Riders.sh' in this folder.")
    if PREPARE:  # no menu entry, no desktop shortcut: the launcher that asked starts the game
        prepare_done()
        progress(1, "Ready to play")
        return
    # a test build (VERSION says "-test") gets its own menu entry and shortcut name, so an official install's
    # 'Sonic Riders' entry keeps starting the official game (testers keep both, user 2026-12-19)
    try:
        test = "-test" in open(os.path.join(ROOT, "VERSION")).read()
    except OSError:
        test = False
    title, file = ("Sonic Riders TEST", "sonicriders-test.desktop") if test else ("Sonic Riders", "sonicriders.desktop")
    entry = desktop_entry(launcher, icon, name=title)
    apps = os.path.join(os.environ.get("XDG_DATA_HOME") or os.path.expanduser("~/.local/share"), "applications")
    try:
        os.makedirs(apps, exist_ok=True)
        with open(os.path.join(apps, file), "w") as f:
            f.write(entry)
        log("Added '%s' to the application menu (Games)." % title)
        # online play is in the game (Mode Select > Online): the old separate "Sonic Riders Online" entry goes
        for old in ((os.path.join(apps, "sonicriders-online.desktop"),) if not test else ()) + (os.path.join(ROOT, "Sonic Riders Online.sh"),):
            if os.path.isfile(old):
                os.remove(old)
    except OSError as e:
        log("Could not add the menu entry (%s)." % e, "yellow")
    ds = a.desktop_shortcut or ("yes" if ask("Put a 'Sonic Riders' shortcut on your desktop? (y/n)", "y", a.yes).lower().startswith("y") else "no")
    if ds == "yes":
        desk = subprocess.run(["xdg-user-dir", "DESKTOP"], capture_output=True, text=True).stdout.strip() if shutil.which("xdg-user-dir") else ""
        desk = desk or os.path.expanduser("~/Desktop")
        if os.path.isdir(desk):
            p = os.path.join(desk, file)
            with open(p, "w") as f:
                f.write(entry)
            os.chmod(p, 0o755)
            log("Created the desktop shortcut.")
    log()
    log("Done. Start the game with 'Sonic Riders' in the application menu, or ./'Sonic Riders.sh' here.", "green")
    log("Keep this folder: the game, your disc image link and your saves (saves/) live here.", "green")
    offer_characters(a.yes)
    log()
    log("Alpha testers needed: the Sonic Heroes native port has its first alpha build.", "yellow")
    log("  https://github.com/teclilla18/sonic-heroes-recomp", "cyan")
    log()
    log("Steam Deck / Steam (Game Mode, controller):")
    log("  1. In Desktop Mode open Steam > Games > Add a Non-Steam Game to My Library.")
    log("  2. Tick 'Sonic Riders' in the list (or Browse to 'Sonic Riders.sh' in this folder) and click Add.")
    log("  3. Back in Game Mode it is in your library under Non-Steam. The Deck's controls work as a game")
    log("     controller (Steam Input); hold the View button (or F1) for the settings menu.")
    log("Keyboard: WASD = move, J = A, K = B, L = X, I = Y, Enter = START, U/O = L/R, P = Z; F11 = fullscreen.")


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        fail("Stopped.")
