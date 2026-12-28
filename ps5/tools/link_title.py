#!/usr/bin/env python3
"""Sonic Riders for the PlayStation 5 - link, sign and package the title from a PS5 build kit, on any platform.

    python3 ps5/tools/link_title.py STAMP WORK KIT LLVM_BIN REPO @objects.rsp

The Python counterpart of link-title.sh for a build without Linux (setup.ps1 -Target ps5 on Windows). Everything
link-title.sh takes from PS5_Vulkan, the payload SDK and the host's LLVM comes from the build kit that
ps5/tools/make_buildkit.py makes from them on Linux (KIT: its folder): the payload SDK's target tree, RADV's
archive, PS5_Vulkan's linker scripts, symbol map, CRT object, stubs and host tool, libc.prx, the clang runtime
builtins, and link/link.json, the RADV link recipe (radv_link_recipe) already worked out. LLVM_BIN holds clang,
ld.lld and llvm-nm (llvm-mingw's on Windows). The steps and their checks are link-title.sh's, in its order:
link (twice when C++ thread-local hooks are missing), the localeconv and null-import checks, the native tool's
module link and signing, then dist/PPSA99280.
SPDX-License-Identifier: MIT
"""
import datetime
import hashlib
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

PS5 = Path(__file__).resolve().parent.parent
EXE = ".exe" if os.name == "nt" else ""
SHIMS = ("isatty", "getresuid", "getresgid", "dl_iterate_phdr", "fchown", "fork", "vfork", "setsid", "pathconf",
         "getnameinfo", "gai_strerror", "lstat", "realpath")


def fail(text):
    print("link_title.py: " + text, file=sys.stderr)
    sys.exit(1)


def run(cmd, capture=False):
    r = subprocess.run([str(c) for c in cmd], capture_output=capture, text=capture)
    if r.returncode:
        if capture:
            sys.stderr.write(r.stderr)
        fail("failed (exit %d): %s" % (r.returncode, " ".join(str(c) for c in cmd[:2])))
    return r.stdout if capture else None


def nm_names(nm, path, *flags):
    """(kind, name) of llvm-nm's lines, the symbol version (@...) dropped"""
    out = run([nm] + list(flags) + [path], capture=True)
    names = []
    for line in out.splitlines():
        parts = line.split()
        if not parts:
            continue
        names.append((parts[-2] if len(parts) >= 2 else "", parts[-1].split("@")[0]))
    return names


def check_paths(nm, elf):
    """src/paths.c and shims.c answer the path calls. A --defsym of the build kit's recipe for the same name takes a
    --wrap's place without an error (opendir, until 2026-12-27: no added gear or character on any PS5)."""
    at = {}
    for line in run([nm, elf], capture=True).splitlines():
        parts = line.split()
        if len(parts) == 3:
            at.setdefault(parts[2], parts[0])
    for ours in ["__wrap_" + n for n in ("fopen", "mkdir", "remove", "rename", "stat")] + ["ps5_title_opendir"]:
        name = ours.replace("__wrap_", "").replace("ps5_title_", "")
        if ours not in at or at[ours] == at.get("ps5_" + name):
            fail("%s is not answered by the port's own %s: relative paths would not be found" % (name, ours))


def sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def main():
    if len(sys.argv) < 7:
        sys.exit(__doc__.strip().splitlines()[2].strip())
    target, work, kit, llvm, repo = (Path(p) for p in sys.argv[1:6])
    work, kit, llvm, repo = work.resolve(), kit.resolve(), llvm.resolve(), repo.resolve()
    objects = []
    for argument in sys.argv[6:]:
        if argument.startswith("@"):
            objects += [o for o in Path(argument[1:]).read_text().splitlines() if o]
        else:
            objects.append(argument)

    sdk, link = kit / "sdk", kit / "link"
    recipe = json.loads((link / "link.json").read_text())
    tool = kit / "bin" / ("ps5-native-tool" + EXE)
    clang, lld, nm = (llvm / (n + EXE) for n in ("clang", "ld.lld", "llvm-nm"))
    param = PS5 / "sce_sys/param.json"
    for f in (tool, clang, lld, nm, param, kit / "radv/libvulkan_radeon.ps5.a", kit / "runtime/libc.prx"):
        if not f.exists():
            fail("missing " + str(f))
    expand = lambda v: v.replace("{kit}", str(kit))
    obj = work / "link/obj"
    obj.mkdir(parents=True, exist_ok=True)

    ps5_flags = ["-target", "x86_64-sie-ps5", "-fvisibility-nodllstorageclass=default", "-isysroot", sdk,
                 "-isystem", sdk / "target/include", "-fno-stack-protector", "-fno-plt", "-femulated-tls",
                 "-fdenormal-fp-math=ieee", "--sysroot", sdk]

    def cc(*args):
        run([sys.executable, PS5 / "tools/cc_init_array.py", clang] + ps5_flags + list(args))

    flags = [expand(f) for f in recipe["flags"]]
    if recipe.get("platform_has_localeconv") and "--defsym=localeconv=ps5_localeconv" not in flags:
        (work / "link/localeconv-local.map").write_text("{\n    local:\n        localeconv;\n};\n")
        flags += ["--defsym=localeconv=ps5_localeconv", "--version-script", str(work / "link/localeconv-local.map")]
    flags = [f for f in flags if not f.startswith(("--defsym=getaddrinfo=", "--defsym=freeaddrinfo=", "--defsym=opendir="))]
    flags += ["--defsym=opendir=ps5_title_opendir"]  # relative folders from the title's folder (src/paths.c)
    flags += ["--defsym=getaddrinfo=ps5net_getaddrinfo", "--defsym=freeaddrinfo=ps5net_freeaddrinfo"]
    experimental = [sdk / "target/lib/libc++experimental.a"] if (sdk / "target/lib/libc++experimental.a").is_file() else []
    (work / "link/shims-local.map").write_text("{\n    local:\n" + "".join("        %s;\n" % s for s in SHIMS) + "};\n")
    flags += ["--defsym=%s=ps5dl_%s" % (s, s) for s in SHIMS]
    flags += ["--version-script", str(work / "link/shims-local.map"), "--wrap=exit", "--wrap=_Exit", "--wrap=stat"]
    flags += ["--wrap=" + n for n in ("fopen", "mkdir", "remove", "rename")] + ["--wrap=abort"]

    patch = PS5 / "patches/runtime.patch"
    patch_id = sha256(patch)[:12] if patch.is_file() else "none"
    kit_version = (PS5 / "KIT_VERSION").read_text().strip() if (PS5 / "KIT_VERSION").is_file() else "dev"
    now = datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%d %H:%M UTC")
    stamp = "built %s, runtime.patch %s, kit %s" % (now, patch_id, kit_version)
    (work / "link/build_stamp.c").write_text('const char ps5_build_stamp[] = "%s";\n' % stamp)
    cc("-std=c11", "-O2", "-c", work / "link/build_stamp.c", "-o", obj / "build_stamp.o")
    print("link_title.py: " + stamp, flush=True)

    stubs = [link / "stubs/libSceAgc.so", link / "stubs/libSceAgcDriver.so"]
    # system libraries the SDK has no stub for, from ps5/src/stubs (libSceCommonDialog: keyboard_ps5.c)
    (work / "link/stubs").mkdir(parents=True, exist_ok=True)
    for source in sorted((PS5 / "src/stubs").glob("*.c")):
        o, so = obj / (source.stem + "_stub.o"), work / "link/stubs" / (source.stem + ".so")
        cc("-std=c11", "-O2", "-fPIC", "-c", source, "-o", o)
        run([lld, "-m", "elf_x86_64", "-T" + str(sdk / "ldscripts/elf_x86_64.x"), "--eh-frame-hdr", "-z",
             "max-page-size=0x4000", "--shared", "-soname", source.stem + ".sprx", "-o", so, o, "--hash-style=gnu"])
        stubs.append(so)
    sdk_so = sorted((sdk / "target/lib").glob("*.so"))
    elf = work / "link/llvm-pie.elf"

    def link_elf(extra=()):
        script = [expand(v) for v in recipe["linker_script"]]
        prospero_lld = [lld, "-m", "elf_x86_64", "-pie"] + ([] if "-T" in script or "--script" in script else
                                                           ["-T" + str(sdk / "ldscripts/elf_x86_64.x")])
        prospero_lld += ["--eh-frame-hdr", "-z", "max-page-size=0x4000", "-mllvm", "-emulated-tls"]
        run(prospero_lld + script + ["--eh-frame-hdr"] + flags +
            ["--version-script", link / "app-symbols.map", "--exclude-libs=ALL", "-e", "_start", "-o", elf,
             link / "app_crt.o", obj / "build_stamp.o"] + list(extra) +
            ["--start-group"] + objects + experimental + ["--end-group"] + stubs +
            [expand(v) for v in recipe["inputs"]] + ["--as-needed"] + sdk_so + ["--hash-style=gnu"])
    link_elf()
    check_paths(nm, elf)

    hooks = sorted({n for k, n in nm_names(nm, elf, "-D", "--undefined-only") if n.startswith("_ZTH")})
    if hooks:
        (work / "link/tls_hooks.c").write_text("".join("void %s(void) {}\n" % h for h in hooks))
        cc("-std=c11", "-O2", "-c", work / "link/tls_hooks.c", "-o", obj / "tls_hooks.o")
        link_elf([obj / "tls_hooks.o"])
    if recipe.get("platform_has_localeconv") and ("U", "localeconv") in nm_names(nm, elf):
        fail("localeconv is not bound to the platform layer's ps5_localeconv")
    wanted = {n for k, n in nm_names(nm, elf, "-D", "--undefined-only") if k in ("U", "w")}
    have = set()
    for library in sdk_so + stubs:
        if library.name in ("libkernel_sys.so", "libScePosixForWebKit.so"):
            continue
        have |= {n for k, n in nm_names(nm, library, "-D", "--defined-only")}
    missing = sorted(wanted - have)
    if missing:
        fail("imports that no module a title loads exports (null at run time): %s\n"
             "link_title.py: guard them for SR_PS5 in the runtime, or add a ps5dl_ shim (ps5/src/shims.c)"
             % " ".join(missing))

    run([tool, "link", "--in", elf, "--out", work / "eboot.elf.new", "--stub-dir", sdk / "target/lib",
         *[x for st in stubs for x in ("--stub", st)], "--module-sdk", "0x02000009", "--companion-sdk", "0x08050001",
         "--file-name", "eboot.elf"])
    title_id = json.loads(param.read_text())["titleId"]
    app = repo / "dist" / title_id
    for d in ("sce_sys", "sce_module", "licenses"):
        (app / d).mkdir(parents=True, exist_ok=True)
    run([tool, "self", "--sign", "--in", work / "eboot.elf.new", "--out", app / "eboot.bin", "--magic", "0x1D3D154F"])
    run([tool, "self", "--inspect", "--file", app / "eboot.bin"], capture=True)
    shutil.copyfile(param, app / "sce_sys/param.json")
    for asset in ("icon0.png", "pic0.dds", "pic1.dds", "snd0.at9"):
        if (PS5 / "sce_sys" / asset).is_file():
            shutil.copyfile(PS5 / "sce_sys" / asset, app / "sce_sys" / asset)
    if not (app / "sce_sys/icon0.png").is_file() and (repo / "setup/icon.png").is_file():
        shutil.copyfile(repo / "setup/icon.png", app / "sce_sys/icon0.png")  # the fan icon, 512 x 512 (README credits)
    libc = kit / "runtime/libc.prx"
    expected = (kit / "runtime/libc.prx.sha256").read_text().split()[0]
    if sha256(libc) != expected:
        fail("the build kit's libc.prx does not match libc.prx.sha256")
    shutil.copyfile(libc, app / "sce_module/libc.prx")
    os.replace(work / "eboot.elf.new", work / "eboot.elf")
    (repo / "build").mkdir(exist_ok=True)
    shutil.copyfile(elf, repo / "build/ps5-last-game.elf")  # for ps5/tools/symbolize.sh
    shutil.copyfile(kit / "licenses/PS5_Vulkan-LICENSE.txt", app / "licenses/PS5_Vulkan-LICENSE.txt")
    shutil.copyfile(PS5 / "VENDORED.md", app / "licenses/PS5-port-VENDORED.md")
    if (repo / "LICENSE").is_file():
        shutil.copyfile(repo / "LICENSE", app / "licenses/sonic-riders-recomp-LICENSE.txt")
    shutil.copyfile(PS5 / "PLAYERS.md", app / "README.txt")
    if any(p.suffix.lower() == ".iso" for p in app.iterdir()):
        print("link_title.py: note: dist/%s has a disc image in it" % title_id, file=sys.stderr)
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text(stamp + "\n")  # what ninja expects the link to have produced
    print("==> %s: %s (eboot.bin %d bytes)" % (title_id, app, (app / "eboot.bin").stat().st_size), flush=True)


if __name__ == "__main__":
    main()
