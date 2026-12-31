#!/usr/bin/env python3
"""All sixteen Zero Gravity courses and their Course Select, as stage mods beside the game, from the player's own two discs.

    python tools/zg_build_stages.py <Zero Gravity DATA folder> <Sonic Riders disc.iso> <game folder>

Writes <game folder>/mods/Zero Gravity <nn> <name> and /Zero Gravity Menu; what an earlier run finished is left alone (built.txt holds the
builder's own version). Prints STEP n/17 lines and DONE. A course that fails is left out and named; the others stay. Standard library only."""
import hashlib
import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor, as_completed

HERE = os.path.dirname(os.path.abspath(__file__))
NAMES = ("Megalo Station", "Botanical Kingdom", "MeteorTech Premises", "Aquatic Capital", "Gigan Rocks", "Crimson Crater", "Astral Babylon", "80s Boulevard",
         "Nightside Rush", "Snowy Kingdom", "MeteorTech Sparkworks", "Tempest Waterway", "Gigan Device", "Security Corridor", "Mobius Strip", "90s Boulevard")


def version(*files):
    h = hashlib.sha256()
    for n in files:
        with open(os.path.join(HERE, n), "rb") as f:
            h.update(f.read().replace(b"\r\n", b"\n"))
    return h.hexdigest()[:16]


def main():
    if len(sys.argv) != 4:
        raise SystemExit(__doc__)
    data, iso, game = sys.argv[1:]
    # the builder asks for the disc's DATA folder; the setups unpack the three archives alone
    root = data if os.path.isfile(os.path.join(data, "files", "Image1.cvm")) else os.path.dirname(data) if os.path.basename(data) == "files" else None
    if not root:
        root = os.path.join(data, "stage-disc")
        os.makedirs(os.path.join(root, "files"), exist_ok=True)
        for n in ("Image1.cvm", "Image2.cvm", "Image3.cvm"):
            if os.path.isfile(os.path.join(data, n)) and not os.path.exists(os.path.join(root, "files", n)):
                os.link(os.path.join(data, n), os.path.join(root, "files", n))
    mods = os.path.join(game, "mods")
    os.makedirs(mods, exist_ok=True)
    v = version("zg_build_track.py", "zg_scenery.py", "zg_motion.py", "zg_build_menu.py", "zg_build_characters.py", "zg_voice.py")
    jobs = [("Zero Gravity %02d %s" % (i + 1, n), i + 1) for i, n in enumerate(NAMES)] + [("Zero Gravity Menu", 0)]

    def build(job):
        name, n = job
        out, part = os.path.join(mods, name), os.path.join(mods, "." + name + ".part")
        mark = os.path.join(out, "built.txt")
        if os.path.isfile(mark) and open(mark).read().strip() == v:
            return name, ""
        shutil.rmtree(part, ignore_errors=True)
        tool = [sys.executable, "-I", os.path.join(HERE, "zg_build_track.py"), root, iso, part, "--track", str(n), "--name", NAMES[n - 1]] if n else \
               [sys.executable, "-I", os.path.join(HERE, "zg_build_menu.py"), root, part]
        r = subprocess.run(tool, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
        if r.returncode or not os.path.isfile(os.path.join(part, "mod.ini")):
            shutil.rmtree(part, ignore_errors=True)
            return name, (r.stdout.strip().splitlines() or ["no reason given"])[-1][:200]
        with open(os.path.join(part, "built.txt"), "w") as f:
            f.write(v + "\n")
        shutil.rmtree(out, ignore_errors=True)
        os.replace(part, out)
        return name, ""

    done = bad = 0
    with ThreadPoolExecutor(max(1, min(4, (os.cpu_count() or 2) // 4))) as ex:      # each builds its three files side by side already
        for f in as_completed([ex.submit(build, j) for j in jobs]):
            name, why = f.result()
            done += 1
            bad += bool(why)
            print("STEP %d/%d %s" % (done, len(jobs), name[13:]) if not why else "FAILED %s: %s" % (name, why), flush=True)
    if bad == len(jobs):
        raise SystemExit("ERROR no stage could be built")
    print("DONE", flush=True)


if __name__ == "__main__":
    main()
