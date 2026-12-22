#!/usr/bin/env python3
"""Copy one racer's native files out of the player's own Sonic Riders disc image, for an added character.

    python tools/import_racer.py <disc image.iso> <file letter> <character folder> [--name NAME] [--base BASE]

A racer's files on a Riders-format GameCube disc are named P<letter><suffix> (models: two digits; animation sets
O / S / B / P; attack pack X; ...). This copies the model files of one letter into <character folder>/native/ and,
when the folder has no character.ini yet, writes a small one (render = native, files = native, pack = the body
file). The game then draws and animates the character itself on its base's skeleton, on every gear
(runtime/src/char_slots.c "files" and "pack"). --sets X also copies the named sets (an attack pack, say): only sets
laid out as the original game's work; a set made for a changed game can crash or mix up textures, so try one at a time.

The disc image is only read. What is copied is the player's own data: it stays on their machine and never goes into
this repository or a release. Standard library only; plain .iso images (convert .rvz with tools/rvz2iso.py first).
"""
import argparse
import os
import re
import struct
import sys


def listing(f):
    f.seek(0x424)
    fst_off, fst_size = struct.unpack(">II", f.read(8))
    f.seek(fst_off)
    d = f.read(fst_size)
    n = struct.unpack_from(">I", d, 8)[0]
    names = n * 12
    out = {}
    for i in range(1, n):
        w, off, size = struct.unpack_from(">III", d, i * 12)
        if w >> 24:
            continue  # a directory
        s = names + (w & 0xFFFFFF)
        out[d[s:d.index(b"\0", s)].decode("latin1")] = (off, size)
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("iso")
    ap.add_argument("letter", help="the racer's file letter on that disc (one character)")
    ap.add_argument("out", help="the character's folder (characters/<Name>)")
    ap.add_argument("--name", help="its name (character.ini, default: the folder's name)")
    ap.add_argument("--base", default="Sonic", help="the game character it stands on for everything it has no file for")
    ap.add_argument("--sets", default="", help="set letters to copy too, e.g. X (the attack pack); default: models only")
    ap.add_argument("--body", help="the model file used as the body for every gear (default: the first model found)")
    a = ap.parse_args()
    if len(a.letter) != 1:
        sys.exit("ERROR the letter is one character")
    pat = re.compile(r"^P%s([0-9]{2}M?|[A-Z]{1,2})$" % re.escape(a.letter.upper()))
    with open(a.iso, "rb") as f:
        if f.read(0x20)[0x1C:0x20] != b"\xC2\x33\x9F\x3D":
            sys.exit("ERROR this is not a GameCube disc image")
        want = set(a.sets.upper().replace(",", " ").split())
        files = {n: v for n, v in listing(f).items()
                 if pat.match(n.upper()) and (n[2].isdigit() or n.upper()[2:] in want)}
        if not any(re.match(r"^P.[0-9]{2}$", n) for n in files):
            sys.exit("ERROR no racer with the letter %s on this disc" % a.letter)
        dst = os.path.join(a.out, "native")
        os.makedirs(dst, exist_ok=True)
        for n, (off, size) in sorted(files.items()):
            f.seek(off)
            with open(os.path.join(dst, n.upper()), "wb") as o:
                o.write(f.read(size))
    ini = os.path.join(a.out, "character.ini")
    if not os.path.exists(ini):
        name = a.name or os.path.basename(os.path.normpath(a.out))
        with open(ini, "w", encoding="utf-8", newline="\n") as o:
            body = a.body or sorted(n.upper() for n in files if n[2].isdigit())[-1 if len(files) > 1 else 0]
            o.write("name = %s\nbase = %s\nrender = native\nfiles = native\npack = native/%s\n" % (name, a.base, body))
    print("DONE %d files" % len(files))


if __name__ == "__main__":
    main()
