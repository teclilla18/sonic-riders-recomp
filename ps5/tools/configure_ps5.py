#!/usr/bin/env python3
"""Sonic Riders for the PlayStation 5 - write the console build (build/ps5/build.ninja) in a work tree.

    configure_ps5.py --sdk SDK --vulkan PS5_VULKAN --mesa PS5_MESA --imgui IMGUI [--glslc GLSLC] [--native-tls]

Run from the work tree tools/build-ps5.sh prepared (this repository's runtime with ps5/patches/runtime.patch
applied, and build/gen: the game's code, translated from the player's own disc). The graph follows
tools/switch2_build.py, the other target that draws with render_vk.c and no SDL:

  - every runtime source (runtime/src/*.c, *.cpp), render_vk.c, the console layer (ps5/src), Dear ImGui,
    and the translated code (build/gen/code_*.c, table.c) with the PC build's flags for it;
  - compiled by the payload SDK's prospero-clang (target x86_64-sie-ps5) for the PS5's Zen 2, through
    ps5/tools/cc-init-array.sh (constructors in source order, as PS5_Vulkan's CRT runs them);
  - the renderer's SPIR-V (tools/embed_shaders.py spv, tools/gen_shaders.py --vk) and the RADV entry points
    it calls (ps5/tools/gen_vk_trampolines.py);
  - linked, signed and packaged by ps5/tools/link-title.sh into dist/<TITLE_ID>/.

--native-tls: thread-locals as the CPU's own (%fs-relative) instead of the SDK's default emulated TLS
(a call per access). Faster for the scheduler's per-thread state; off until a console run confirms it.
SPDX-License-Identifier: MIT
"""
import argparse
import json
import os
import shlex
import subprocess
import sys
from pathlib import Path

ROOT = Path.cwd()
OUT = Path("build/ps5")


def q(value):
    """a ninja command word: POSIX shell quoting, or on Windows (no shell) the C runtime's"""
    if os.name == "nt":
        return subprocess.list2cmdline([str(value)])
    return shlex.quote(str(value))


EXE = ".exe" if os.name == "nt" else ""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--sdk", help="the payload SDK (a build with the Linux setup)")
    ap.add_argument("--vulkan", help="PS5_Vulkan (a build with the Linux setup)")
    ap.add_argument("--mesa", help="PS5_Mesa: its include/vulkan are the headers RADV was built with")
    ap.add_argument("--kit", help="a PS5 build kit (ps5/tools/make_buildkit.py) instead of --sdk/--vulkan/--mesa: "
                    "a build without Linux, as on Windows")
    ap.add_argument("--llvm", help="with --kit: the folder with clang, clang++, ld.lld and llvm-nm (llvm-mingw's bin)")
    ap.add_argument("--imgui", required=True)
    ap.add_argument("--glslc", default="")
    ap.add_argument("--gen", default="build/gen")
    ap.add_argument("--native-tls", action="store_true")
    ap.add_argument("--repo", default="", help="where dist/ goes (the repository the kit is in)")
    ap.add_argument("--overlay", default="", help="ps5/patches/runtime.patch applied to copies of the files it changes")
    a = ap.parse_args()
    sys.path.insert(0, str(ROOT / "tools"))
    from ninja_syntax import Writer

    kit = Path(a.kit).resolve() if a.kit else None
    if kit:
        if not a.llvm:
            sys.exit("configure_ps5.py: --kit needs --llvm")
        sdk, vulkan, mesa, llvm = kit / "sdk", None, kit / "mesa", Path(a.llvm).resolve()
        needed = [kit / "link/link.json", llvm / ("clang" + EXE), llvm / ("clang++" + EXE)]
    else:
        if not (a.sdk and a.vulkan and a.mesa):
            sys.exit("configure_ps5.py: give --sdk, --vulkan and --mesa (or --kit and --llvm)")
        sdk, vulkan, mesa = (Path(p).resolve() for p in (a.sdk, a.vulkan, a.mesa))
        needed = [sdk / "bin/prospero-clang"]
    imgui = Path(a.imgui).resolve()
    glslc = a.glslc or "ps5/tools/glslc-compat.sh"
    for f in needed + [sdk / "target/include", mesa / "include/vulkan/vulkan_core.h", imgui / "imgui.h"]:
        if not f.exists():
            sys.exit("configure_ps5.py: missing " + str(f))
    gen = Path(a.gen)
    generated = sorted(gen.glob("code_*.c")) + [gen / "table.c"]
    if not (gen / "table.c").is_file():
        sys.exit("configure_ps5.py: no translated game code in %s (tools/build-ps5.sh makes it from your disc)" % gen)
    param = json.loads(Path("ps5/sce_sys/param.json").read_text())
    title_id = param["titleId"]
    title_name = param["localizedParameters"]["en-US"]["titleName"]

    (OUT / "obj").mkdir(parents=True, exist_ok=True)
    (OUT / "gen").mkdir(exist_ok=True)
    arch = ["-march=znver2", "-fPIE", "-ffunction-sections", "-fdata-sections", "-fno-omit-frame-pointer"]
    if a.native_tls:
        arch.append("-fno-emulated-tls")
    defines = ["-DSR_PS5", "-include", "ps5/src/sr_ps5.h"]
    include = ["-Iruntime/include", "-Iruntime/src", "-I" + str(gen), "-I" + str(OUT / "gen"), "-I" + str(imgui),
               "-DIMGUI_DISABLE_DEMO_WINDOWS", "-DIMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS",
               "-isystem", str(mesa / "include"), "-Ips5/src"]
    if kit:  # prospero-clang's flags, given to clang itself through the Python init-array wrapper (no shell)
        ps5_flags = ["-target", "x86_64-sie-ps5", "-fvisibility-nodllstorageclass=default", "-isysroot", str(sdk),
                     "-isystem", str(sdk / "target/include"), "-fno-stack-protector", "-fno-plt", "-femulated-tls",
                     "-fdenormal-fp-math=ieee", "--sysroot", str(sdk)]
        # C++: what prospero-clang++'s job has instead of -isystem target/include (the driver adds that one itself):
        # libc++'s headers first, then clang's own, then the SDK's C headers
        cxx_flags = [f for f in ps5_flags if f != str(sdk / "target/include")]
        cxx_flags[cxx_flags.index("-isystem")] = "-isystem" + str(sdk / "target/include/c++/v1")
        cc = [sys.executable, "ps5/tools/cc_init_array.py", str(llvm / ("clang" + EXE))] + ps5_flags
        cxx = [sys.executable, "ps5/tools/cc_init_array.py", str(llvm / ("clang++" + EXE))] + cxx_flags
    else:
        cc = ["sh", "ps5/tools/cc-init-array.sh", str(sdk / "bin/prospero-clang")]
        cxx = ["sh", "ps5/tools/cc-init-array.sh", str(sdk / "bin/prospero-clang++")]
    runtime = sorted(Path("runtime/src").glob("*.c")) + sorted(Path("runtime/src").glob("*.cpp"))
    runtime += [Path("runtime/src/platform/android/render_vk.c")]
    console = sorted(Path("ps5/src").glob("*.c"))
    imgui_src = [imgui / n for n in ("imgui.cpp", "imgui_draw.cpp", "imgui_tables.cpp", "imgui_widgets.cpp")]
    version, tramp = OUT / "gen/version.c", OUT / "gen/vk_trampolines.c"
    shader_h, spec_h = OUT / "gen/gx_shaders_spv.h", OUT / "gen/gx_spec_spv.h"

    with open(OUT / "build.ninja", "w") as f:
        n = Writer(f, width=120)
        n.comment("generated by ps5/tools/configure_ps5.py: Sonic Riders for the PlayStation 5")
        n.variable("ninja_required_version", "1.10")
        n.variable("builddir", str(OUT))
        n.variable("cc", " ".join(q(x) for x in cc))
        n.variable("cxx", " ".join(q(x) for x in cxx))
        n.variable("cflags", " ".join(q(x) for x in arch + defines + include + ["-std=gnu11"]))
        n.variable("cxxflags", " ".join(q(x) for x in arch + defines + include + ["-std=gnu++20", "-fno-rtti", "-fno-exceptions"]))
        n.rule("cc", "$cc -MMD -MF $out.d $cflags $extra -c $in -o $out", depfile="$out.d", deps="gcc", description="CC $in")
        n.rule("cxx", "$cxx -MMD -MF $out.d $cxxflags $extra -c $in -o $out", depfile="$out.d", deps="gcc", description="CXX $in")
        py = q(sys.executable)
        n.rule("version", py + " ps5/tools/configure_ps5.py --write-version $out", description="VERSION", restat=True)
        n.build(str(version), "version", implicit=["version_always"])
        n.build("version_always", "phony")
        shaders = [str(p) for p in sorted(Path("runtime/shaders").glob("*")) if p.is_file()]
        n.rule("shaders", py + " tools/embed_shaders.py spv $out " + q(glslc) + " " + str(OUT / "shaders"), description="SPIR-V shaders")
        n.build(str(shader_h), "shaders", shaders + ["tools/embed_shaders.py"])
        n.rule("spec", py + " tools/gen_shaders.py --vk $out " + q(glslc) + " " + str(OUT / "spec") + " config/GXEE8P/shader_keys.txt",
               description="SPIR-V specialized shaders", restat=True)
        n.build(str(spec_h), "spec", shaders + ["tools/gen_shaders.py", "tools/embed_shaders.py", "config/GXEE8P/shader_keys.txt"])
        n.rule("tramp", py + " ps5/tools/gen_vk_trampolines.py " + q(mesa / "include/vulkan/vulkan_core.h") + " $in $out",
               description="RADV entry points", restat=True)
        render_vk = Path("runtime/src/platform/android/render_vk.c")
        if a.overlay and (Path(a.overlay) / render_vk).is_file():
            render_vk = Path(a.overlay) / render_vk
        n.build(str(tramp), "tramp", str(render_vk), implicit=["ps5/tools/gen_vk_trampolines.py"])
        headers = [str(shader_h), str(spec_h)]
        objects, own = [], []
        overlay = Path(a.overlay) if a.overlay else None
        def patched(src):  # the console's copy of a file runtime.patch changes
            return overlay / src if overlay and (overlay / src).is_file() else src
        def obj(src, rule, extra, implicit=None):
            o = str(OUT / "obj" / (str(src).replace("/", "_").lstrip("_") + ".o"))
            n.build(o, rule, str(patched(src)), implicit=implicit, variables={"extra": extra})
            objects.append(o)
            return o
        for p in generated:
            obj(p, "cc", "-O2 -ffp-contract=off -fno-strict-aliasing -fwrapv -w")
        # The runtime's own sources and the console layer only (the translated game's command lines stay as they
        # are, so a kit update does not recompile it): their C11 threads calls go to src/c11threads.c, not to the
        # ones in Mesa's archive (src/sr_ps5_threads.h says why), and the SDK's math.h macros stop filling the log
        # with clang 22's warning about their qualified _Generic cases.
        threads = "-include ps5/src/sr_ps5_threads.h"
        quiet = "-Wno-unreachable-code-generic-assoc"
        for p in runtime:
            own.append(obj(p, "cxx" if p.suffix == ".cpp" else "cc", "-O2 -Wall " + quiet + " " + threads, implicit=headers))
        title = "-DPS5_TITLE_NAME=%s -DPS5_TITLE_ID=%s" % (q('"%s"' % title_name), q('"%s"' % title_id))
        for p in console:
            own.append(obj(p, "cc", "-O2 -Wall " + quiet + " " + threads + " " + title))
        for p in imgui_src:
            own.append(obj(p, "cxx", "-O2 -w"))
        own.append(obj(version, "cc", "-O2"))
        own.append(obj(tramp, "cc", "-O2 -Wall"))
        n.build("own_objects", "phony", own)
        repo = Path(a.repo).resolve() if a.repo else ROOT
        if kit:
            n.rule("link", "%s ps5/tools/link_title.py $out %s %s %s %s @%s" % (py, q(OUT.resolve()), q(kit), q(llvm), q(repo),
                                                                                 str(OUT / "objects.rsp")),
                   description="LINK, SIGN, PACKAGE " + title_id, pool="console")
        else:
            n.rule("link", "bash ps5/tools/link-title.sh $out %s %s %s %s @%s" % (q(OUT.resolve()), q(vulkan), q(sdk), q(repo), str(OUT / "objects.rsp")),
                   description="LINK, SIGN, PACKAGE " + title_id, pool="console")
        (OUT / "objects.rsp").write_text("\n".join(str(Path(o).resolve()) for o in objects) + "\n")
        n.build(str(OUT / "eboot.stamp"), "link", objects,
                implicit=["ps5/tools/link_title.py" if kit else "ps5/tools/link-title.sh", "ps5/sce_sys/param.json"])
        n.default(str(OUT / "eboot.stamp"))
    print("configure_ps5.py: %d translated + %d own sources -> %s (thread-locals %s)" %
          (len(generated), len(own), OUT / "build.ninja", "native" if a.native_tls else "emulated"))


def write_version(out):
    sys.path.insert(0, str(ROOT / "tools"))
    from write_version import build_version
    kit = Path("ps5/KIT_VERSION").read_text().strip() if Path("ps5/KIT_VERSION").is_file() else "dev"
    text = 'const char g_build_version[] = "PS5 %s (PS5 kit %s)";\n' % (build_version().replace('"', ""), kit)
    path = Path(out)
    if not path.is_file() or path.read_text() != text:
        path.write_text(text)


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--write-version":
        write_version(sys.argv[2])
    else:
        main()
