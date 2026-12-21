#!/usr/bin/env python3
"""Sonic Riders for the PlayStation 5 - make the PS5 build kit: the Linux-built parts a Windows build downloads.

    python3 ps5/tools/make_buildkit.py [--out build/ps5-buildkit] [--zip]

Run once on Linux or in WSL, with the setup ps5/tools/bootstrap.sh makes (or the Brawl port's: found the way
build-ps5.sh finds it), whenever a pin changes. Nothing in it comes from a disc or is game code: it is the same
for every player, like the Switch 2 SDK the Windows setup downloads. It holds

  sdk/       the PS5 payload SDK's target tree and linker script (Mihawk-99's fork at its pin)
  mesa/      PS5_Mesa's include/ (the Vulkan headers RADV is built with)
  radv/      RADV's release archive, libvulkan_radeon.ps5.a, and its PROVENANCE.txt
  link/      PS5_Vulkan's linker scripts and symbol map, its CRT object and the libSceAgc stubs (built here), the
             clang runtime builtins for the console, and link.json: radv_link_recipe worked out, paths as {kit}/...
  runtime/   libc.prx and its SHA-256 (PS5_Vulkan's, rebuilt to its published hash)
  bin/       PS5_Vulkan's host tool, for Linux and, cross-compiled here with llvm-mingw, for Windows (.exe)
  licenses/  the licences of all of the above, and buildkit.json: the pins and every file's SHA-256

ps5/tools/link_title.py and configure_ps5.py --kit use it. With --zip it also writes sonicriders-ps5-buildkit-
<id>.zip and its SHA-256 next to the folder, for a release download (setup/toolchain.json "ps5" "buildkit").
SPDX-License-Identifier: MIT
"""
import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tarfile
import tempfile
import urllib.request
import zipfile
from pathlib import Path

PS5 = Path(__file__).resolve().parent.parent
REPO = PS5.parent
FORMAT = "sonicriders-ps5-buildkit-1"
# to cross-compile the host tool for Windows: the llvm-mingw release upstream's Windows setup uses (its Linux build)
LLVM_MINGW = ("https://github.com/mstorsjo/llvm-mingw/releases/download/20261006/"
              "llvm-mingw-20261006-ucrt-ubuntu-22.04-x86_64.tar.xz",
              "5f9c6ed95b2d4bdb2869a488c5fd5857fbdabcf288a0aa3eb1da43f6a08d8ab4")
ZLIB = ("https://zlib.net/fossils/zlib-1.3.2.tar.gz",  # the version and hash PS5_Vulkan's host tool is built with
        "bb329a0a2cd0274d05519d61c667c062e06990d72e125ee2dfa8de64f0119d16")
ZLIB_SOURCES = ("adler32", "compress", "crc32", "deflate", "infback", "inffast", "inflate", "inftrees", "trees",
                "uncompr", "zutil")


def say(text):
    print("make_buildkit: " + text, flush=True)


def stop(text):
    sys.exit("make_buildkit: " + text)


def run(cmd, **kw):
    r = subprocess.run([str(c) for c in cmd], **kw)
    if r.returncode:
        stop("failed (exit %d): %s" % (r.returncode, " ".join(str(c) for c in cmd[:3])))
    return r


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def fetch(url, digest, cache):
    cache.mkdir(parents=True, exist_ok=True)
    path = cache / url.rsplit("/", 1)[1]
    if not path.is_file() or sha256(path) != digest:
        say("downloading " + url)
        urllib.request.urlretrieve(url, path)
        if sha256(path) != digest:
            path.unlink()
            stop("%s does not match its pinned SHA-256" % url)
    return path


def env_from_bootstrap():
    """the paths bootstrap.sh wrote to env.sh, as build-ps5.sh reads them"""
    env_sh = Path(os.environ.get("SR_PS5_DEPS") or Path.home() / ".local/share/SonicRidersSetup/ps5") / "env.sh"
    if env_sh.is_file():
        out = subprocess.run(["bash", "-c", 'source "$1" && env -0', "bash", str(env_sh)], capture_output=True)
        for item in out.stdout.split(b"\0"):
            k, _, v = item.decode(errors="replace").partition("=")
            if k in ("PATH", "PS5_VULKAN_DIR", "PS5_MESA_DIR", "PS5_PAYLOAD_SDK", "PS5_PAYLOAD_SDK_FORK"):
                os.environ.setdefault(k, v) if k != "PATH" else os.environ.__setitem__(k, v)


def sibling(env, name):
    return Path(os.environ.get(env) or REPO.parent / name).resolve()


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--out", default=str(REPO / "build/ps5-buildkit"))
    ap.add_argument("--zip", action="store_true", help="also write the release zip and its SHA-256 next to --out")
    ap.add_argument("--cache", default=str(Path.home() / ".cache/sonicriders-ps5-buildkit"))
    ap.add_argument("--keep-debug", action="store_true",
                    help="keep RADV's debug information (build-radv.sh builds it debugoptimized: about 5x the size)")
    a = ap.parse_args()
    env_from_bootstrap()
    vk, mesa = sibling("PS5_VULKAN_DIR", "PS5_Vulkan"), sibling("PS5_MESA_DIR", "PS5_Mesa")
    sdk = Path(os.environ.get("PS5_PAYLOAD_SDK") or REPO / ".deps/native/ps5-payload-sdk").resolve()
    radv = vk / ".deps/native/radv-release"
    clang = shutil.which("clang")
    for f in (radv / "lib/libvulkan_radeon.ps5.a", vk / "build/host/ps5-native-tool", vk / "runtime/libc.prx",
              mesa / "include/vulkan/vulkan_core.h", sdk / "bin/prospero-lld", sdk / "target/include"):
        if not f.exists():
            stop("missing %s: run ps5/tools/bootstrap.sh first (or set up as for the Brawl port)" % f)
    if not clang or "version 22." not in subprocess.run([clang, "--version"], capture_output=True, text=True).stdout:
        stop("LLVM 22's clang must be first on PATH (bootstrap.sh's env.sh puts it there)")
    out = Path(a.out).resolve()
    shutil.rmtree(out, ignore_errors=True)
    (out / "link/stubs").mkdir(parents=True)

    say("payload SDK, PS5_Mesa headers, RADV")
    shutil.copytree(sdk / "target", out / "sdk/target", symlinks=False)
    shutil.copytree(sdk / "ldscripts", out / "sdk/ldscripts")
    shutil.copytree(mesa / "include", out / "mesa/include")
    (out / "radv").mkdir()
    shutil.copyfile(radv / "lib/libvulkan_radeon.ps5.a", out / "radv/libvulkan_radeon.ps5.a")
    if not a.keep_debug:  # the code is the same; only symbolize.sh loses RADV's line numbers
        run([Path(clang).parent / "llvm-strip", "--strip-debug", out / "radv/libvulkan_radeon.ps5.a"])
    if (radv / "PROVENANCE.txt").is_file():
        shutil.copyfile(radv / "PROVENANCE.txt", out / "radv/PROVENANCE.txt")

    say("RADV's link recipe (PS5_Vulkan tools/radv-link.sh)")
    script = ('source "$1/tools/radv-link.sh" && radv_link_recipe "$1" "$2" "$3" >&2 && '
              'printf "%s\\0" "${radv_linker_script[@]}" && printf "\\1\\0" && printf "%s\\0" "${radv_link_inputs[@]}" '
              '&& printf "\\1\\0" && printf "%s\\0" "${radv_link_flags[@]}"')
    r = run(["bash", "-c", script, "bash", vk, sdk, radv / "lib/libvulkan_radeon.ps5.a"], capture_output=True,
            env=dict(os.environ, PS5_CLANG=clang))
    parts, cur = [], []
    for item in r.stdout.decode().split("\0")[:-1]:
        if item == "\1":
            parts.append(cur)
            cur = []
        else:
            cur.append(item)
    parts.append(cur)
    linker_script, inputs, flags = parts
    builtins = Path(run([clang, "--print-resource-dir"], capture_output=True, text=True).stdout.strip()) / \
        "lib/linux/libclang_rt.builtins-x86_64.a"
    for ld in sorted((vk / "tooling/native").glob("*.ld")) + sorted((vk / "tooling/psbc").glob("*.ld")):
        shutil.copyfile(ld, out / "link" / ld.name)
    shutil.copyfile(vk / "tooling/native/app-symbols.map", out / "link/app-symbols.map")
    shutil.copyfile(builtins, out / "link" / builtins.name)
    platform_map = vk / "build/radv-platform-local.map"
    shutil.copyfile(platform_map, out / "link/radv-platform-local.map")
    moves = [(str(vk / "tooling/psbc") + "/", "{kit}/link/"), (str(vk / "tooling/native") + "/", "{kit}/link/"),
             (str(vk / "tooling/native"), "{kit}/link"), (str(platform_map), "{kit}/link/radv-platform-local.map"),
             (str(radv / "lib/libvulkan_radeon.ps5.a"), "{kit}/radv/libvulkan_radeon.ps5.a"),
             (str(builtins), "{kit}/link/" + builtins.name), (str(sdk) + "/", "{kit}/sdk/")]

    def portable(v):
        for old, new in moves:
            if v == old or v.startswith(old):
                return new + v[len(old):]
            if "=" in v and v.split("=", 1)[1].startswith(old):  # --version-script=..., -T... forms
                k, p = v.split("=", 1)
                return k + "=" + portable(p)
        if v.startswith("/"):
            stop("the link recipe has a path the kit does not carry: " + v)
        return v
    nm_out = run([sdk / "bin/llvm-nm", "--defined-only", sdk / "target/lib/libps5platform.a"], capture_output=True,
                 text=True).stdout
    recipe = {"linker_script": [portable(v) for v in linker_script], "inputs": [portable(v) for v in inputs],
              "flags": [portable(v) for v in flags],
              "platform_has_localeconv": any(l.endswith(" T ps5_localeconv") for l in nm_out.splitlines())}
    (out / "link/link.json").write_text(json.dumps(recipe, indent=1) + "\n")

    say("PS5_Vulkan's CRT object and the libSceAgc stubs (as link-title.sh builds them)")
    cc = ["sh", vk / "tooling/prospero-clang18"]
    env = dict(os.environ, PS5_PAYLOAD_SDK=str(sdk))
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        run(cc + ["-std=c++20", "-O2", "-fno-exceptions", "-fno-rtti", "-c", vk / "tooling/native/app_crt.cpp", "-o",
                  out / "link/app_crt.o"], env=env)
        for library, source in (("libSceAgc", "agc_canary_link_stub.c"), ("libSceAgcDriver", "agc_driver_canary_link_stub.c")):
            o = tmp / (library + "_stub.o")
            run(cc + ["-std=c11", "-O2", "-fPIC", "-c", vk / "vendor/ps5/sdk/stubs" / source, "-o", o], env=env)
            run([sdk / "bin/prospero-lld", "--shared", "-soname", library + ".prx", "-o", out / "link/stubs" / (library + ".so"), o])

    say("libc.prx and the host tool (Linux, and Windows with llvm-mingw)")
    (out / "runtime").mkdir()
    shutil.copyfile(vk / "runtime/libc.prx", out / "runtime/libc.prx")
    shutil.copyfile(vk / "runtime/libc.prx.sha256", out / "runtime/libc.prx.sha256")
    (out / "bin").mkdir()
    shutil.copyfile(vk / "build/host/ps5-native-tool", out / "bin/ps5-native-tool")
    os.chmod(out / "bin/ps5-native-tool", 0o755)
    cache = Path(a.cache)
    lm_dir = cache / "llvm-mingw"
    if not (lm_dir / "bin/x86_64-w64-mingw32-clang++").exists():
        archive = fetch(*LLVM_MINGW, cache)
        shutil.rmtree(lm_dir, ignore_errors=True)
        with tarfile.open(archive) as t:
            t.extractall(cache, filter="fully_trusted") if hasattr(tarfile, "data_filter") else t.extractall(cache)
        next(cache.glob("llvm-mingw-*-ubuntu-*")).rename(lm_dir)
    zsrc = cache / "zlib-1.3.2"
    if not (zsrc / "deflate.c").is_file():
        with tarfile.open(fetch(*ZLIB, cache)) as t:
            t.extractall(cache)
    with tempfile.TemporaryDirectory() as tmp:
        objs = []
        for name in ZLIB_SOURCES:
            o = Path(tmp) / (name + ".o")
            run([lm_dir / "bin/x86_64-w64-mingw32-clang", "-O2", "-c", zsrc / (name + ".c"), "-o", o])
            objs.append(o)
        native = vk / "tooling/native"
        run([lm_dir / "bin/x86_64-w64-mingw32-clang++", "-std=c++20", "-O2", "-Wall", "-Wextra", "-static", "-s",
             "-I", zsrc] + [native / f for f in ("native_app_builder.cpp", "self_container.cpp", "elf_object.cpp",
                                                 "sce_module_writer.cpp")] + objs + ["-o", out / "bin/ps5-native-tool.exe"])

    say("licences and buildkit.json")
    lic = out / "licenses"
    lic.mkdir()
    for src, name in ((vk / "LICENSE", "PS5_Vulkan-LICENSE.txt"), (sibling("PS5_PAYLOAD_SDK_FORK", "PS5_PayloadSDK") / "LICENSE",
                       "PS5_PayloadSDK-LICENSE.txt"), (mesa / "docs/license.rst", "Mesa-license.rst"),
                      (zsrc / "LICENSE", "zlib-LICENSE.txt"), (lm_dir / "LICENSE.TXT", "llvm-mingw-LICENSE.txt")):
        if src.is_file():
            shutil.copyfile(src, lic / name)
    git = lambda d: subprocess.run(["git", "-C", d, "rev-parse", "HEAD"], capture_output=True, text=True).stdout.strip()
    files = {p.relative_to(out).as_posix(): sha256(p) for p in sorted(out.rglob("*")) if p.is_file()}
    manifest = {"format": FORMAT, "kit_version": (PS5 / "KIT_VERSION").read_text().strip(),
                "pins": {"ps5_payload_sdk": (sdk / ".ps5-sdk-revision").read_text().strip()
                         if (sdk / ".ps5-sdk-revision").is_file() else "", "ps5_vulkan": git(vk), "ps5_mesa": git(mesa),
                         "llvm": subprocess.run([clang, "--version"], capture_output=True, text=True).stdout.splitlines()[0],
                         "llvm_mingw": LLVM_MINGW[0].rsplit("/", 1)[1], "zlib": ZLIB[0].rsplit("/", 1)[1]},
                "files": files}
    (out / "buildkit.json").write_text(json.dumps(manifest, indent=1) + "\n")
    kit_id = hashlib.sha256(json.dumps(manifest["files"], sort_keys=True).encode()).hexdigest()[:12]
    say("%s: %d files (id %s)" % (out, len(files) + 1, kit_id))
    if a.zip:
        zpath = out.parent / ("sonicriders-ps5-buildkit-%s.zip" % kit_id)
        with zipfile.ZipFile(zpath, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
            for p in sorted(out.rglob("*")):
                if p.is_file():
                    info = zipfile.ZipInfo(p.relative_to(out).as_posix(), date_time=(2026, 1, 1, 0, 0, 0))
                    info.external_attr = (0o755 if os.access(p, os.X_OK) else 0o644) << 16
                    info.compress_type = zipfile.ZIP_DEFLATED
                    z.writestr(info, p.read_bytes())
        digest = sha256(zpath)
        Path(str(zpath) + ".sha256").write_text("%s  %s\n" % (digest, zpath.name))
        say("%s (%d bytes, sha256 %s)" % (zpath, zpath.stat().st_size, digest))


if __name__ == "__main__":
    main()
