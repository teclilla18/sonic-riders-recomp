#!/usr/bin/env python3
"""Fingerprints of every version of our own content files that ever reached players.

  content_history.py add <setup zip or folder> ...    adds what is in them (before a release: its own zip)
  content_history.py check <folder>                   exit 1 when a file of <folder> is not in the list

The program carries its content files (tools/embed_content.py). Someone who replaces only the program (an .apk, an
.nro) still has the files of the version before next to it. The program replaces a file only when it is one of these
older versions of ours; anything else is the player's own and stays (runtime/src/content_restore.c).

config/content_history.txt holds one line per version: size, CRC-32, path. No file contents.
"""
import os
import sys
import zipfile
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from embed_content import FOLDERS, LOOSE, MAX_BYTES, SKIP_NAMES, content_files  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LIST = os.path.join(ROOT, "config", "content_history.txt")


def load(path=LIST):
    out = set()
    if os.path.isfile(path):
        for line in open(path, encoding="utf-8"):
            p = line.rstrip("\n").split(" ", 2)
            if len(p) == 3 and not line.startswith("#"):
                out.add((p[2], int(p[0]), int(p[1], 16)))
    return out


def crc_of(path):
    with open(path, "rb") as f:
        return zlib.crc32(f.read())


def of_folder(root):
    return {(r, os.path.getsize(os.path.join(root, r)), crc_of(os.path.join(root, r))) for r in content_files(root)}


def of_zip(path):
    """The content lies in the zip's root, or in one folder of it."""
    out = set()
    with zipfile.ZipFile(path) as z:
        names = [i for i in z.infolist() if not i.is_dir()]
        base = next((i.filename.split("running-shoes/")[0] for i in names if "running-shoes/" in i.filename
                     and i.filename.count("/") <= 4 and "characters/" not in i.filename), None)
        if base is None:
            return out
        for i in names:
            if not i.filename.startswith(base):
                continue
            rel = i.filename[len(base):]
            top, name = rel.split("/")[0], rel.split("/")[-1]
            if "/" in rel:
                ok = top in FOLDERS and "/native/" not in rel and name not in SKIP_NAMES and not name.endswith(".pack")
            else:
                ok = name.lower().endswith(LOOSE)
            if ok and i.file_size <= MAX_BYTES:
                out.add((rel, i.file_size, i.CRC))
    return out


def older(root):
    """What the program needs: (path, size, crc) of older versions of the files in <root>."""
    now = of_folder(root)
    paths = {p for p, _, _ in now}
    return sorted(e for e in load() - now if e[0] in paths)


def main():
    if len(sys.argv) < 3 or sys.argv[1] not in ("add", "check"):
        sys.exit(__doc__)
    have = load()
    if sys.argv[1] == "check":
        missing = sorted(of_folder(sys.argv[2]) - have)
        for m in missing:
            print("not in the list: %s" % m[0])
        return 1 if missing else 0
    for src in sys.argv[2:]:
        got = of_folder(src) if os.path.isdir(src) else of_zip(src)
        print("%s: %d files, %d new" % (os.path.basename(src.rstrip("/\\")), len(got), len(got - have)))
        have |= got
    with open(LIST, "w", encoding="utf-8", newline="\n") as f:
        f.write("# Every version of our own content files that reached players: size, CRC-32, path (tools/content_history.py)\n")
        for p, n, c in sorted(have):
            f.write("%d %08x %s\n" % (n, c, p))
    return 0


if __name__ == "__main__":
    sys.exit(main())
