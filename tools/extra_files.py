#!/usr/bin/env python3
"""The optional files shipped next to the setup (Running Shoes models and animations, boost effects, achievement
pictures): the game reads them from its own folder on every platform. One list for the Mac, iPhone / iPad and PS5
setups; setup/setup.ps1 has the same one for the SD card and Android ($Extras; tests/test_extra_files.py compares).

    python3 tools/extra_files.py [FOLDER]      prints the files of the list that FOLDER (default: this tree) has
"""
import os
import sys

EXTRAS = ("sonic-drift.rrdrift", "sonic-shoes-boost-aura.glb", "super-boost-aura.glb", "super-shadow-card.rrpose",
          "sonic-shoes.rrskate", "shadow-shoes.rrskate", "boost-fx.rrfx", "shadow-air-shoes.glb", "shadow-air-shoes.rrjets",
          "sonic-shoes-card.glb", "shadow-air-shoes.rrjetfx", "shoes-boost.rrsnd")
# copied whole; voices, characters, gear: one folder per added character or gear (voice_bank.c, char_slots.c)
EXTRA_DIRS = ("running-shoes", "super-sonic", "excalibur", "chaos", "items", "achievements", "voices", "characters", "gear")


def extra_files(root):
    """the paths, relative to root and with /, of the files that are there"""
    found = [n for n in EXTRAS if os.path.isfile(os.path.join(root, n))]
    for folder in EXTRA_DIRS:
        for d, dirs, names in os.walk(os.path.join(root, folder)):
            dirs.sort()
            found += [os.path.relpath(os.path.join(d, n), root).replace(os.sep, "/") for n in sorted(names)
                      if not n.startswith(".")]  # Finder's .DS_Store and the like
    mods = os.path.join(root, "mods")                      # the Gravity Stages, built from the player's Zero Gravity disc (zg_build_stages.py)
    for name in sorted(os.listdir(mods)) if os.path.isdir(mods) else []:
        if name.startswith("Zero Gravity"):
            for d, dirs, names in os.walk(os.path.join(mods, name)):
                dirs.sort()
                found += [os.path.relpath(os.path.join(d, n), root).replace(os.sep, "/") for n in sorted(names) if not n.startswith(".")]
    return found


if __name__ == "__main__":
    here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    for name in extra_files(sys.argv[1] if len(sys.argv) > 1 else here):
        print(name)
