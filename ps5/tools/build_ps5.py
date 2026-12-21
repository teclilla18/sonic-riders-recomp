#!/usr/bin/env python3
"""Sonic Riders for the PlayStation 5 - build the title folder from your own disc image.

    python3 ps5/tools/build_ps5.py /path/to/SonicRiders.iso [--jobs N] [--native-tls] [--work DIR]

(ps5/tools/build-ps5.sh runs this.) The steps, on Linux or WSL, next to the Brawl Recompiled port's setup
(PS5_Vulkan, PS5_Mesa and PS5_PayloadSDK beside this repository, LLVM 22 on PATH):

  1. check the machine (ps5/tools/doctor.sh has the long version) and install the SDK pin (setup-deps.sh);
  2. copy the build's inputs into a work folder (default ~/sonicriders-ps5), only what changed, with
     tools/build_workdir.py as the Linux setup does (this repository is never modified);
  3. check your disc image (Sonic Riders USA, GXEE8P revision 0, the Redump dump's SHA-1), and with the Linux
     setup's own steps: extract main.dol and _Main.rel, analyse them (decomp-toolkit), translate the game to C
     (tools/recomp/gcrecomp.py) - all of it stays in the work folder, on this machine;
  4. compile it all for the PS5 (ps5/tools/configure_ps5.py, ninja), link it with RADV, sign it, and put the title
     folder in dist/PPSA99280/.

The work folder and dist/ hold game code translated from your disc: never share them.
SPDX-License-Identifier: MIT
"""
import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

PS5 = Path(__file__).resolve().parent.parent
REPO = PS5.parent


def say(text):
    print("build-ps5: " + text, flush=True)


def stop(text, hint=""):
    print("\nbuild-ps5: STOPPED: " + text, file=sys.stderr)
    if hint:
        print("build-ps5: " + hint, file=sys.stderr)
    sys.exit(1)


def run(cmd, cwd, env=None):
    say("$ " + " ".join(str(c) for c in cmd))
    r = subprocess.run([str(c) for c in cmd], cwd=str(cwd), env=env)
    if r.returncode:
        stop("this step failed (exit %d): %s" % (r.returncode, " ".join(str(c) for c in cmd[:3])))


def digest(paths):
    h = hashlib.sha256()
    for p in paths:
        p = Path(p)
        h.update(str(p.name).encode())
        if p.is_file():
            h.update(p.read_bytes())
    return h.hexdigest()


def png_size(path):
    """(width, height, colour type) of a PNG, or None"""
    with open(path, "rb") as f:
        head = f.read(26)
    if head[:8] != b"\x89PNG\r\n\x1a\n" or head[12:16] != b"IHDR":
        return None
    return int.from_bytes(head[16:20], "big"), int.from_bytes(head[20:24], "big"), head[25]


def place_icon(chosen, dst):
    """icon0.png, every build (a link that did not run again must not keep an old one): the picture asked for, else
    setup/ps5-icon.png (yours, kept out of git by .gitignore), else the kit's or the fan-made setup/icon.png"""
    for src in [chosen, REPO / "setup/ps5-icon.png", PS5 / "sce_sys/icon0.png", REPO / "setup/icon.png"]:
        if src and Path(src).is_file():
            break
    else:
        return
    src = Path(src)
    info = png_size(src)
    if not info or info[:2] != (512, 512) or info[2] != 2:  # the PS5 shows a 512 x 512 RGB PNG: Pillow makes one
        try:
            from PIL import Image
        except ImportError:
            if info and info[:2] == (512, 512):  # an RGBA one is close enough when there is nothing to convert it
                Image = None
            else:
                stop("the icon %s is not a 512 x 512 PNG" % src, "Save it as one (setup.ps1 converts it for you on Windows).")
    if not info or info[:2] != (512, 512) or (info[2] != 2 and Image):
        img = Image.open(src).convert("RGB")
        side = min(img.size)
        img = img.crop(((img.width - side) // 2, (img.height - side) // 2, (img.width + side) // 2, (img.height + side) // 2))
        dst.parent.mkdir(parents=True, exist_ok=True)
        img.resize((512, 512), Image.LANCZOS).save(dst)
    else:
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(src, dst)
    say("icon: %s" % src)


def sibling(env, name):
    p = Path(os.environ.get(env) or REPO.parent / name).resolve()
    return p


def main():
    ap = argparse.ArgumentParser(description="Sonic Riders for the PS5: your disc image -> dist/PPSA99280/")
    ap.add_argument("iso", nargs="?", help="your Sonic Riders (USA) disc image, .iso (GXEE8P revision 0)")
    ap.add_argument("--jobs", type=int, default=max(1, min(os.cpu_count() or 2, 8)))
    ap.add_argument("--native-tls", action="store_true", help="thread-locals without emulation (see README)")
    ap.add_argument("--work", default=os.environ.get("SR_PS5_WORK", str(Path.home() / "sonicriders-ps5")))
    ap.add_argument("--tools", default=str(Path.home() / ".local/share/SonicRidersSetup/tools"),
                    help="where decomp-toolkit and ImGui are kept (shared with the Linux setup)")
    ap.add_argument("--no-disc", action="store_true", help="developers: reuse the translation already in the work folder")
    ap.add_argument("--kit", help="a PS5 build kit (ps5/tools/make_buildkit.py): build without Linux, as setup.ps1 "
                    "-Target ps5 does on Windows (with --llvm, --dtk, --imgui, --glslc, --ninja)")
    ap.add_argument("--llvm", help="with --kit: the folder with clang, clang++, ld.lld and llvm-nm (llvm-mingw's bin)")
    ap.add_argument("--dtk", help="decomp-toolkit's program (default: the Linux setup's download)")
    ap.add_argument("--imgui", help="Dear ImGui's source folder (default: the Linux setup's download)")
    ap.add_argument("--glslc", help="a glslc (default: glslc on PATH, or glslangValidator through glslc-compat.sh)")
    ap.add_argument("--ninja", default="ninja")
    ap.add_argument("--icon", help="the title's icon: a 512 x 512 PNG (default: setup/ps5-icon.png if you put one there, "
                    "else the fan-made setup/icon.png)")
    a = ap.parse_args()
    if not a.iso and not a.no_disc:
        ap.error("give the path of your disc image")
    work = Path(a.work).expanduser().resolve()

    # 1 ---------------------------------------------------------------------------------- the machine
    kit = Path(a.kit).resolve() if a.kit else None
    if kit:  # everything from Linux is in the build kit; the compiler is llvm-mingw's (Windows) or any clang
        if not (a.llvm and a.dtk and a.imgui and a.glslc):
            stop("--kit needs --llvm, --dtk, --imgui and --glslc")
        exe = ".exe" if os.name == "nt" else ""
        for f in (kit / "buildkit.json", kit / "link/link.json", Path(a.llvm) / ("clang" + exe), Path(a.dtk), Path(a.glslc)):
            if not f.exists():
                stop("missing %s" % f, "The PS5 build kit or a tool is incomplete: run the setup again.")
        sdk = vulkan = mesa = None
        glslc = a.glslc
    else:
        vulkan, mesa, fork = sibling("PS5_VULKAN_DIR", "PS5_Vulkan"), sibling("PS5_MESA_DIR", "PS5_Mesa"), sibling("PS5_PAYLOAD_SDK_FORK", "PS5_PayloadSDK")
        for f, what in ((vulkan / ".deps/native/radv-release/lib/libvulkan_radeon.ps5.a", "PS5_Vulkan's RADV release build"),
                        (vulkan / "build/host/ps5-native-tool", "PS5_Vulkan's native tool"),
                        (vulkan / "runtime/libc.prx", "PS5_Vulkan's libc.prx"),
                        (mesa / "include/vulkan/vulkan_core.h", "PS5_Mesa (its Vulkan headers)")):
            if not f.exists():
                stop("missing %s: %s" % (what, f), "Run bash ps5/tools/doctor.sh: it says what to set up (as for Brawl Recompiled).")
        for tool in ("ninja", "clang", "git"):
            if not shutil.which(tool):
                stop("%s is not on PATH" % tool, "Run bash ps5/tools/doctor.sh.")
        glslc = shutil.which("glslc") or str(PS5 / "tools/glslc-compat.sh")
        if not shutil.which("glslc") and not (shutil.which("glslangValidator") or shutil.which("glslang")):
            stop("no shader compiler (glslc or glslang)", "sudo apt install glslang-tools")
        sdk = Path(os.environ.get("PS5_PAYLOAD_SDK") or REPO / ".deps/native/ps5-payload-sdk")
        if not os.environ.get("PS5_PAYLOAD_SDK"):
            run(["bash", PS5 / "tools/setup-deps.sh"], REPO)
        if not (sdk / "bin/prospero-clang").is_file():
            stop("no PS5 payload SDK at %s" % sdk)

    # 2 ------------------------------------------------------------------------- the work folder
    run([sys.executable, "-I", REPO / "tools/build_workdir.py", "sync", REPO, work], REPO)
    run([sys.executable, PS5 / "tools/mirror.py", PS5, work / "ps5", "--skip", "klog"], REPO)
    # The console's changes to the shared runtime are in the runtime itself, behind SR_PS5 (they were
    # ps5/patches/runtime.patch, applied here to copies). Copies an earlier build left would be compiled instead of
    # the real files (configure_ps5.py --overlay), so they go.
    overlay = work / "build/ps5/patched"
    shutil.rmtree(overlay, ignore_errors=True)

    # 3 ------------------------------------------------------------------- your disc -> translated game
    lx = None
    if a.dtk and a.imgui:  # given (the Windows setup's downloads, which it has checked, as it has the disc image)
        dtk, imgui = Path(a.dtk), Path(a.imgui)
    else:
        sys.path.insert(0, str(work / "tools"))
        import setup_linux as lx  # the Linux setup's own disc check and verified downloads
        tc = json.loads((work / "setup/toolchain.json").read_text())
        arch = "x86_64"
        dtk = Path(lx.ensure_tool(tc["linux"]["dtk"][arch], a.tools)) / "dtk"
        os.chmod(dtk, 0o755)
        imgui = Path(lx.ensure_tool(tc["imgui"], a.tools))
    if not (imgui / "imgui.h").is_file():
        found = list(imgui.glob("*/imgui.h"))
        imgui = found[0].parent if found else imgui
    if not a.no_disc:
        iso = Path(a.iso).expanduser().resolve()
        if not iso.is_file():
            stop("no disc image at %s" % iso)
        if iso.suffix.lower() != ".iso":
            stop("%s is not an .iso" % iso.name, "Convert it in Dolphin first: right-click the game > Convert File... > ISO.")
        stamp = work / "build/ps5/disc.ok"
        key = "%s %d %d" % (iso, iso.stat().st_size, int(iso.stat().st_mtime))
        if not stamp.is_file() or stamp.read_text() != key:
            if lx:
                lx.check_iso(str(iso))  # game ID, revision and the Redump dump's SHA-1 (10-30 s)
            stamp.parent.mkdir(parents=True, exist_ok=True)
            stamp.write_text(key)
        if not (work / "baserom/main.dol").is_file() or not (work / "baserom/_Main.rel").is_file() or stamp.stat().st_mtime > (work / "baserom/main.dol").stat().st_mtime:
            (work / "baserom").mkdir(exist_ok=True)
            run([sys.executable, "-I", "tools/extract_iso.py", iso, "baserom", "--no-verify-iso"], work)
        run([sys.executable, "-I", "tools/build_workdir.py", "dtk", work, dtk], work)
        inputs = sorted((work / "tools/recomp").glob("*.py")) + [work / "tools/gcbin.py"] + \
            sorted((work / "config/GXEE8P").rglob("*.txt")) + [work / "baserom/main.dol", work / "baserom/_Main.rel"]
        gstamp = work / "build/ps5/translation.stamp"
        key = digest(inputs)
        if not (work / "build/gen/table.c").is_file() or not gstamp.is_file() or gstamp.read_text() != key:
            say("translating the game's code to C (tools/recomp/gcrecomp.py): a few minutes")
            run([sys.executable, "tools/recomp/gcrecomp.py", "config/GXEE8P", "baserom", "build/gen"], work)
            gstamp.write_text(key)
    if not (work / "build/gen/table.c").is_file():
        stop("no translated game code in %s/build/gen" % work)

    # 4 -------------------------------------------------------------------------- compile, link, sign
    if kit:
        configure = [sys.executable, "ps5/tools/configure_ps5.py", "--kit", kit, "--llvm", Path(a.llvm).resolve()]
    else:
        configure = [sys.executable, "ps5/tools/configure_ps5.py", "--sdk", sdk, "--vulkan", vulkan, "--mesa", mesa]
    configure += ["--imgui", imgui, "--glslc", glslc, "--repo", REPO, "--overlay", "build/ps5/patched"]
    if a.native_tls:
        configure.append("--native-tls")
    run(configure, work)
    say("compiling (the translated game is large: the first build takes a while; later ones only what changed)")
    run([a.ninja, "-f", "build/ps5/build.ninja", "-j", str(a.jobs)], work)
    title = json.loads((PS5 / "sce_sys/param.json").read_text())["titleId"]
    dist = REPO / "dist" / title
    place_icon(a.icon, dist / "sce_sys/icon0.png")
    say("done: %s" % dist)
    if shutil.which("wslpath"):
        w = subprocess.run(["wslpath", "-w", str(dist)], capture_output=True, text=True).stdout.strip()
        if w:
            say("in Windows: %s" % w)
    say("next: python3 ps5/tools/upload.py <PS5 IP> --iso %s (or bash ps5/tools/upload.sh)" % (a.iso or "<your .iso>"))


if __name__ == "__main__":
    main()
