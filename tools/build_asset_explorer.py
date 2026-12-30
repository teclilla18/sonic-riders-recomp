"""Builds the Asset Explorer (asset_explorer/) for Windows into build/asset_explorer/.

    python tools/build_asset_explorer.py [--llvm-mingw <dir>] [--imgui <dir>] [--cli-only]
                                            [--zip --extras <content folder>]

"Asset Explorer.exe" is one self-contained program (only Windows' own DLLs at run time); asset-explorer-cli.exe is
the same engine on the command line, for tests. It holds no game data. Four small permissively licensed decoders
are downloaded once, checked against the SHA-256 below and kept in build/asset_explorer/deps
(licences: asset_explorer/THIRD_PARTY_NOTICES.txt). --zip makes the download: the program, START HERE.txt, the licences and
Riders Rebuilt's own content (the same folder tools/make_release.py --extras takes; local, never in git).
"""
import argparse
import concurrent.futures
import hashlib
import os
import shutil
import subprocess
import sys
import urllib.request
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOOLS = os.path.join(os.environ.get("LOCALAPPDATA", ""), "SonicRidersSetup", "tools")
OUT = os.path.join(ROOT, "build", "asset_explorer")
DEPS = os.path.join(OUT, "deps")
VERSION = "1.0"
PINNED = {  # file: (url, SHA-256)
    "zstd-1.5.7.tar.gz": ("https://github.com/facebook/zstd/releases/download/v1.5.7/zstd-1.5.7.tar.gz",
                          "eb33e51f49a15e023950cd7825ca74a4a2b43db8354825ac24fc1b7ee09e6fa3"),
    "bzip2-1.0.8.tar.gz": ("https://sourceware.org/pub/bzip2/bzip2-1.0.8.tar.gz",
                           "ab5a03176ee106d3f0fa90e381da478ddae405918153cca248e682cd0c4a2269"),
    "lzma2409.7z": ("https://github.com/ip7z/7zip/releases/download/24.09/lzma2409.7z",
                    "79b39f10b7b69eea293caa90c3e7ea07faf8f01f8ae9db1bb1b90c092375e5f3"),
    "pl_mpeg.h": ("https://raw.githubusercontent.com/phoboslab/pl_mpeg/c871f2be022ece7ef4f64230b4fb8e1fb9eb6023/pl_mpeg.h",
                  "3a8cb30c83c2a1147719c30fe0c8b93da2987aa43140077c575b39aaa75fc2c9"),
}


def fetch():
    os.makedirs(DEPS, exist_ok=True)
    for name, (url, sha) in PINNED.items():
        p = os.path.join(DEPS, name)
        if not (os.path.isfile(p) and hashlib.sha256(open(p, "rb").read()).hexdigest() == sha):
            print("build_asset_explorer: downloading", name)
            data = urllib.request.urlopen(url, timeout=120).read()
            if hashlib.sha256(data).hexdigest() != sha:
                sys.exit("build_asset_explorer: %s is not the expected file (SHA-256)" % name)
            with open(p, "wb") as f:
                f.write(data)
        if name.endswith(".h"):
            continue
        d = os.path.join(DEPS, name.split(".tar")[0].split(".7z")[0])
        if not os.path.isdir(d):
            tar = os.path.join(os.environ.get("SystemRoot", r"C:\Windows"), "System32", "tar.exe")  # reads .7z too
            os.makedirs(d + ".part", exist_ok=True)
            subprocess.run([tar if os.path.isfile(tar) else "tar", "-xf", p, "-C", d + ".part"] + (["zstd-1.5.7/lib"] if name.startswith("zstd") else []), check=True)
            inner = os.listdir(d + ".part")
            src = os.path.join(d + ".part", inner[0]) if len(inner) == 1 else d + ".part"
            os.rename(src, d)
            shutil.rmtree(d + ".part", ignore_errors=True)


def patch_movie_decoder():
    """pl_mpeg.h -> riders_mpeg.h: the high-quality movies store block brightness with up to 11 bits instead of 8 (as
    MPEG-2 may; the encoder notes it in the stream's user data, IDCPREC). Three small changes, each must apply."""
    s = open(os.path.join(DEPS, "pl_mpeg.h"), encoding="utf-8").read()

    def change(old, new, count=1):
        nonlocal s
        if s.count(old) != count:
            sys.exit("build_asset_explorer: pl_mpeg.h is not the expected version")
        s = s.replace(old, new)

    change("{       0,    8}, {      -1,    0},", "{       0,    8}, {  9 << 1,    0}, {       0,    9}, { 10 << 1,    0}, {       0,   10}, {       0,   11},", 2)
    change("self->block_data[0] <<= (3 + 5);", "self->block_data[0] <<= (3 + 5 - plm_dc_extra_bits);")
    for i in range(3):
        n = s.count("self->dc_predictor[%d] = 128;" % i)
        change("self->dc_predictor[%d] = 128;" % i, "self->dc_predictor[%d] = 128 << plm_dc_extra_bits;" % i, n or 1)
    change("static const plm_vlc_t PLM_VIDEO_DCT_SIZE_LUMINANCE[] = {",
           "static thread_local int plm_dc_extra_bits = 0;  // set by movie.cpp before decoding\n\nstatic const plm_vlc_t PLM_VIDEO_DCT_SIZE_LUMINANCE[] = {")
    out = os.path.join(DEPS, "riders_mpeg.h")
    if not os.path.isfile(out) or open(out, encoding="utf-8").read() != s:
        with open(out, "w", encoding="utf-8") as f:
            f.write(s)


def make_zip(exe, extras):
    from extra_files import extra_files
    content = extra_files(extras) if extras else []
    if not any(n.startswith("gear/") for n in content) or not any(n.startswith("running-shoes/") for n in content):
        sys.exit("build_asset_explorer: --zip needs --extras <the releases' content folder>")
    out = os.path.join(OUT, "Asset-Explorer-v%s.zip" % VERSION)
    top = "Asset Explorer/"
    with zipfile.ZipFile(out + ".part", "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        z.write(exe, top + "Asset Explorer.exe")
        for src, name in (("START HERE.txt", "START HERE.txt"), ("THIRD_PARTY_NOTICES.txt", "Licences/Third-party software.txt")):
            z.write(os.path.join(ROOT, "asset_explorer", src), top + name)
        z.write(os.path.join(ROOT, "LICENSE"), top + "Licences/Riders Rebuilt.txt")
        for n in content:
            z.write(os.path.join(extras, n), top + "Riders Rebuilt content/" + n)
    os.replace(out + ".part", out)
    print("build_asset_explorer: %s (%.1f MB, %d content files)" % (out, os.path.getsize(out) / 1e6, len(content)))
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--llvm-mingw", default=os.path.join(TOOLS, "llvm-mingw"))
    ap.add_argument("--imgui", default=os.path.join(TOOLS, "imgui"))
    ap.add_argument("--cli-only", action="store_true")
    ap.add_argument("--zip", action="store_true")
    ap.add_argument("--extras", default="", help="with --zip: the folder of the releases' extra content")
    a = ap.parse_args()
    fetch()
    patch_movie_decoder()
    binp = os.path.join(a.llvm_mingw, "bin", "x86_64-w64-mingw32-")
    cc, cxx = binp + "clang.exe", binp + "clang++.exe"
    if not os.path.isfile(cxx):
        sys.exit("build_asset_explorer: no compiler at %s (--llvm-mingw)" % cxx)
    z, bz, lz = (os.path.join(DEPS, n) for n in ("zstd-1.5.7", "bzip2-1.0.8", "lzma2409"))
    objs = os.path.join(OUT, "obj")
    os.makedirs(objs, exist_ok=True)
    maps = []
    for real, name in ((ROOT, "."), (a.imgui, "third_party/imgui"), (DEPS, "third_party")):  # no home folders in the exe
        for r in {real, real.replace("\\", "/")}:
            maps.append("-ffile-prefix-map=%s=%s" % (r, name))
    base = ["-O2", "-D_WIN32_WINNT=0x0A00", "-DWINVER=0x0A00", "-DUNICODE", "-D_UNICODE"] + maps
    third = base + ["-w", "-DZSTD_DISABLE_ASM", "-DZ7_ST"]
    ours = base + ["-std=c++20", "-Wall", "-Wextra", "-Wno-missing-field-initializers", "-I", os.path.join(z, "lib"), "-I", bz, "-I", os.path.join(lz, "C"), "-isystem", DEPS]
    gui = ["-DIMGUI_DISABLE_OBSOLETE_FUNCTIONS", "-I", a.imgui, "-I", os.path.join(a.imgui, "backends")]
    jobs = []  # (source, command, object)

    def add(comp, src, flags, group):
        o = os.path.join(objs, group + "_" + os.path.basename(src) + ".o")
        jobs.append((src, [comp] + flags + ["-c", src, "-o", o], o, group))

    for sub in ("common", "decompress"):
        d = os.path.join(z, "lib", sub)
        for f in sorted(os.listdir(d)):
            if f.endswith(".c"):
                add(cc, os.path.join(d, f), third, "dep")
    for f in ("blocksort", "bzlib", "compress", "crctable", "decompress", "huffman", "randtable"):
        add(cc, os.path.join(bz, f + ".c"), third + ["-DBZ_NO_STDIO"], "dep-bz")
    for f in ("LzmaDec", "Lzma2Dec"):
        add(cc, os.path.join(lz, "C", f + ".c"), third, "dep")
    core = os.path.join(ROOT, "asset_explorer", "core")
    for f in sorted(os.listdir(core)):
        if f.endswith(".cpp"):
            add(cxx, os.path.join(core, f), ours, "core")
    app = os.path.join(ROOT, "asset_explorer", "app")
    add(cxx, os.path.join(app, "cli.cpp"), ours, "cli")
    if not a.cli_only:
        add(cxx, os.path.join(app, "main_win.cpp"), ours + gui, "gui")
        for f in ("imgui", "imgui_draw", "imgui_tables", "imgui_widgets"):
            add(cxx, os.path.join(a.imgui, f + ".cpp"), base + ["-w", "-std=c++17"] + gui, "gui")
        for f in ("imgui_impl_win32", "imgui_impl_dx11"):
            add(cxx, os.path.join(a.imgui, "backends", f + ".cpp"), base + ["-w", "-std=c++17"] + gui, "gui")
    newest = max(os.path.getmtime(os.path.join(core, f)) for f in os.listdir(core) if f.endswith(".h"))

    def compile_one(j):
        src, cmd, o, group = j
        if os.path.isfile(o) and os.path.getmtime(o) > max(os.path.getmtime(src), 0 if group.startswith("dep") else newest):
            return 0, src, ""
        r = subprocess.run(cmd, capture_output=True, text=True, errors="replace")
        return r.returncode, src, r.stderr

    bad = 0
    with concurrent.futures.ThreadPoolExecutor(max(2, (os.cpu_count() or 4) - 2)) as ex:
        for code, src, err in ex.map(compile_one, jobs):
            if err:
                print(err)
            if code:
                bad += 1
                print("build_asset_explorer: FAILED", os.path.relpath(src, ROOT))
    if bad:
        return 1
    libs = ["-static", "-s", "-Wl,--no-insert-timestamp", "-lmfuuid", "-lole32", "-luuid", "-lshell32"]
    pick = lambda *g: [j[2] for j in jobs if j[3] in g]
    cli = os.path.join(OUT, "asset-explorer-cli.exe")
    subprocess.run([cxx] + pick("dep", "dep-bz", "core", "cli") + libs + ["-o", cli], check=True)
    print("build_asset_explorer: %s (%d KB)" % (cli, os.path.getsize(cli) // 1024))
    if a.cli_only:
        return 0
    sys.path.insert(0, os.path.join(ROOT, "tools"))
    from build_launcher import MANIFEST, write_png_ico
    ico, rc, man, res = (os.path.join(OUT, "app" + e) for e in (".ico", ".rc", ".manifest", "_res.o"))
    write_png_ico(ico, [os.path.join(ROOT, "asset_explorer", "art", "icon_%d.png" % n) for n in (256, 48, 32, 16)])
    with open(man, "w") as f:
        f.write(MANIFEST)
    with open(rc, "w") as f:
        f.write('APPICON ICON "%s"\n1 24 "%s"\nLOGO RCDATA "%s"\n' % tuple(
            p.replace("\\", "/") for p in (ico, man, os.path.join(ROOT, "asset_explorer", "art", "logo.png"))))
    subprocess.run([binp + "windres.exe", rc, "-O", "coff", "-o", res], check=True)
    exe = os.path.join(OUT, "Asset Explorer.exe")
    subprocess.run([cxx] + pick("dep", "dep-bz", "core", "gui") + [res, "-municode", "-mwindows"] + libs +
                   ["-ld3d11", "-ldxgi", "-ld3dcompiler", "-ldwmapi", "-lgdi32", "-limm32", "-o", exe], check=True)
    print("build_asset_explorer: %s (%d KB)" % (exe, os.path.getsize(exe) // 1024))
    return make_zip(exe, a.extras) if a.zip else 0


if __name__ == "__main__":
    sys.exit(main())
