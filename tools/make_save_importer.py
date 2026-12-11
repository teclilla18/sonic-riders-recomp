"""Builds the Save Importer (tools/save_import) and its own release zip.

    py -3 tools/make_save_importer.py --version v0.14.2 [--llvm-mingw <dir>] [--out build/release]

Writes <out>/RidersRebuilt-SaveImporter-<version>.zip: RidersRebuilt-SaveImporter.exe + "How to use.txt".
The user's decision (2026-12-11): the importer ships as its own zip on the release page, not inside the setup zips."""
import argparse
import os
import subprocess
import sys
import zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from build_launcher import MANIFEST, TOOLS, write_png_ico  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = "RidersRebuilt-SaveImporter.exe"

HOW_TO = """Riders Rebuilt Save Importer ({version})
=========================================

Puts a Sonic Riders save you downloaded (for example a 100% save) into Riders Rebuilt.

1. Close the game.
2. Double-click RidersRebuilt-SaveImporter.exe.
3. Press PICK SAVE FILE and pick the save (or drop the save file on the window). These work:
   - .gci and .gcs save files
   - a whole Dolphin memory card (.raw) that has a Sonic Riders save on it
4. Under YOUR GAME, the program shows where it found your game. Click the right one.
   - Switch: put the SD card into your PC first. It finds switch\\sonicriders on the card.
   - Not in the list? Press PICK ANOTHER FOLDER and pick the game's folder.
5. Press PUT THE SAVE IN. Done! Start the game and play as usual.

Good to know
- Your old memory card is kept as a backup in the game's saves folder
  (card_a.before-import-<date>.raw). To go back, rename it to card_a.raw.
- Only the Sonic Riders file of the same kind is replaced: a game save keeps your Time Attack ghosts,
  and saves of other games on the card stay.
- The save must be for Sonic Riders USA (code GXEE). Saves for Europe or Japan don't work.
- Phones: the app keeps its saves inside the phone, so this program can't reach them yet.
"""



# The website's fonts (SIL Open Font License; licence texts in tools/save_import/fonts). The repo keeps no binary
# files, so they are fetched from the Google Fonts repository once, checked, and kept in build/save_import/fonts.
FONT_URL = "https://raw.githubusercontent.com/google/fonts/main/ofl/"
FONTS = {
    "SairaCondensed-ExtraBold.ttf": ("sairacondensed", "8821cabbc8bb3b0727be0a82d192c96baadbaf608012aff557eaaced1897ae84"),
    "SairaCondensed-Bold.ttf": ("sairacondensed", "560297e4bccfb8c6e643095e716b5ea2ea9d7289801ddd79ab901698ffb0dee6"),
    "AtkinsonHyperlegible-Regular.ttf": ("atkinsonhyperlegible", "7fb917c89019896d0b52ee84b7cbb3304c18cb90b19a62f5e32712bd23e97669"),
    "AtkinsonHyperlegible-Bold.ttf": ("atkinsonhyperlegible", "5a3b0c8cc8ca545155150b4512a1fa248298df121c50d6557e651e61fbdab92f"),
    "ShareTechMono-Regular.ttf": ("sharetechmono", "9ceab1f87414829af259c0f537573ae03ef7dd3147c0b27a36a1a0beb6732677"),
}


def fetch_fonts(folder):
    import hashlib
    import urllib.request
    os.makedirs(folder, exist_ok=True)
    for name, (family, digest) in FONTS.items():
        path = os.path.join(folder, name)
        if os.path.isfile(path) and hashlib.sha256(open(path, "rb").read()).hexdigest() == digest:
            continue
        data = urllib.request.urlopen(FONT_URL + family + "/" + name, timeout=60).read()
        if hashlib.sha256(data).hexdigest() != digest:
            sys.exit("make_save_importer: %s did not match its checksum" % name)
        with open(path, "wb") as f:
            f.write(data)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--version", required=True)
    ap.add_argument("--llvm-mingw", default=os.path.join(TOOLS, "llvm-mingw"))
    ap.add_argument("--imgui", default=os.path.join(TOOLS, "imgui"))
    ap.add_argument("--out", default=os.path.join("build", "release"))
    a = ap.parse_args()
    cc = os.path.join(a.llvm_mingw, "bin", "x86_64-w64-mingw32-clang.exe")
    cxx = os.path.join(a.llvm_mingw, "bin", "x86_64-w64-mingw32-clang++.exe")
    windres = os.path.join(a.llvm_mingw, "bin", "x86_64-w64-mingw32-windres.exe")
    im = a.imgui
    if not os.path.isfile(cxx):
        sys.exit("make_save_importer: no compiler at %s (--llvm-mingw)" % cxx)
    if not os.path.isfile(os.path.join(im, "imgui.h")):
        sys.exit("make_save_importer: no Dear ImGui at %s (--imgui)" % im)
    src = os.path.join(ROOT, "tools", "save_import")
    work = os.path.join(ROOT, "build", "save_import")
    os.makedirs(work, exist_ok=True)
    ico = os.path.join(work, "importer.ico")
    write_png_ico(ico, [os.path.join(ROOT, "launcher", "icon_%d.png" % n) for n in (256, 32)])
    man = os.path.join(work, "importer.manifest")
    with open(man, "w") as f:
        f.write(MANIFEST)
    fwd = lambda p: p.replace("\\", "/")
    fonts = os.path.join(work, "fonts")
    fetch_fonts(fonts)
    rc, res = os.path.join(work, "importer.rc"), os.path.join(work, "importer_res.o")
    with open(rc, "w") as f:
        f.write('APPICON ICON "%s"\n1 24 "%s"\n' % (fwd(ico), fwd(man)))
        # the website's fonts and the logo, ids as in importer_ui.cpp
        for rid, name in ((101, "SairaCondensed-ExtraBold.ttf"), (102, "SairaCondensed-Bold.ttf"),
                          (103, "AtkinsonHyperlegible-Regular.ttf"), (104, "AtkinsonHyperlegible-Bold.ttf"),
                          (105, "ShareTechMono-Regular.ttf")):
            f.write('%d RCDATA "%s"\n' % (rid, fwd(os.path.join(fonts, name))))
        f.write('110 RCDATA "%s"\n' % fwd(os.path.join(ROOT, "launcher", "logo.png")))
    subprocess.run([windres, rc, "-O", "coff", "-o", res], check=True)
    maps = ["-ffile-prefix-map=" + ROOT + "=.", "-ffile-prefix-map=" + fwd(ROOT) + "=.",
            "-ffile-prefix-map=" + im + "=third_party/imgui", "-ffile-prefix-map=" + fwd(im) + "=third_party/imgui"]
    core = os.path.join(work, "save_import.o")
    subprocess.run([cc, "-O2", "-Wall", "-c", "-DUNICODE", "-D_UNICODE", "-include", "initguid.h", "-include",
                    "knownfolders.h", *maps, os.path.join(src, "save_import.c"), "-o", core], check=True)
    srcs = [os.path.join(src, "importer_ui.cpp")]
    srcs += [os.path.join(im, f) for f in ("imgui.cpp", "imgui_draw.cpp", "imgui_tables.cpp", "imgui_widgets.cpp")]
    srcs += [os.path.join(im, "backends", f) for f in ("imgui_impl_win32.cpp", "imgui_impl_dx11.cpp")]
    exe = os.path.join(work, EXE)
    subprocess.run([cxx, "-std=c++17", "-O2", "-Wl,--no-insert-timestamp", "-municode", "-mwindows", "-static", "-s",
                    "-DUNICODE", "-D_UNICODE", "-D_WIN32_WINNT=0x0A00", "-DWINVER=0x0A00",
                    "-DIMGUI_DISABLE_OBSOLETE_FUNCTIONS", *maps, "-I", im, "-I", os.path.join(im, "backends"), "-I", src,
                    *srcs, core, res, "-o", exe, "-ld3d11", "-ldxgi", "-ld3dcompiler", "-ldwmapi", "-lwindowscodecs",
                    "-lcomdlg32", "-lshell32", "-lole32", "-luuid", "-lgdi32", "-limm32"], check=True)
    os.makedirs(a.out, exist_ok=True)
    out = os.path.join(a.out, "RidersRebuilt-SaveImporter-%s.zip" % a.version)
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        z.write(exe, EXE)
        z.writestr("How to use.txt", HOW_TO.format(version=a.version).replace("\n", "\r\n"))
        for lic in sorted(os.listdir(os.path.join(src, "fonts"))):  # the embedded fonts' licences
            z.write(os.path.join(src, "fonts", lic), "Font licences/" + lic)
    print("make_save_importer: wrote %s (%d KB)" % (out, os.path.getsize(out) // 1024))


if __name__ == "__main__":
    main()
