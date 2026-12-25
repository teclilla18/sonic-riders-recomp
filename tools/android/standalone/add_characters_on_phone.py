"""Standalone Android app: Silver and Blaze, built on the phone from the player's own Sonic Riders: Zero Gravity
disc image (the phone's version of setup/add_characters.ps1).

argv: <tools root> <native library dir> <Zero Gravity image> <the game's own disc image> <game data folder> [keep]

The image is a file in the app's own storage (the app copies the picked document there: the disc tool needs a file
it can seek in). It is deleted as soon as the three archives the builder needs are out of it, unless "keep" is given.
The disc tool is the packaged decomp-toolkit (libsr_dtk.so, `vfs cp`), which reads Wii images in the usual formats;
tools/zg_build_characters.py then writes characters/, gear/ and voices/ into the game data folder.

Prints "<percent>|<stage>" lines and, when it fails, "FAIL|<short reason>" (as build_on_phone.py does)."""
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ARCHIVES = ("Image1.cvm", "Image2.cvm", "Image3.cvm")


def say(percent, title):
    print(f"{percent}|{title}", flush=True)


def fail(reason):
    print(f"FAIL|{reason}", flush=True)
    sys.exit(1)


def main():
    root, native, image, riders, game = (Path(p) for p in sys.argv[1:6])
    keep = len(sys.argv) > 6 and sys.argv[6] == "keep"
    if not image.is_file():
        fail("The disc image was not found")
    work = Path(tempfile.mkdtemp(prefix="zg-", dir=root))
    try:
        for n, name in enumerate(ARCHIVES):
            say(30 + n * 8, f"Reading your Zero Gravity disc ({n + 1} of 3)")
            done = subprocess.run([str(native / "libsr_dtk.so"), "--no-color", "vfs", "cp", "-q",
                                   f"{image}:files/{name}", str(work) + os.sep],
                                  stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            if done.returncode or not (work / name).is_file():
                fail("This is not a Sonic Riders Zero Gravity disc image (the North American version is needed)")
        if not keep:
            image.unlink()  # its space is needed for the build
        say(55, "Building Silver and Blaze")
        build = subprocess.Popen(
            [sys.executable, str(root / "zg_build_characters.py"), str(work), str(game),
             "--ninja2glb", str(native / "libsr_ninja2glb.so"), "--keep-gear", "--riders", str(riders),
             "--templates", str(root / "zg_templates")],
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
        ok = False
        tail = []
        for line in build.stdout:
            line = line.strip()
            step = re.match(r"STEP (\d+)/(\d+) (.+)$", line)
            if step:
                say(55 + 43 * (int(step[1]) - 1) // max(int(step[2]), 1), "Building " + step[3])
            elif line == "DONE":
                ok = True
            elif line:
                tail = (tail + [line])[-12:]
        if build.wait() or not ok:
            (game / "add-characters.log").write_text("\n".join(tail) + "\n", encoding="utf-8")
            fail("Silver and Blaze could not be built from this disc image")
        say(100, "Silver and Blaze are ready")
    finally:
        shutil.rmtree(work, ignore_errors=True)
        if not keep and image.is_file():
            image.unlink()


if __name__ == "__main__":
    main()
