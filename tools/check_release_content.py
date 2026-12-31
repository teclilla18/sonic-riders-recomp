#!/usr/bin/env python3
"""No device may miss a file (the maintainer, 2026-12-30). Run before every release, on the finished downloads:

    python tools/check_release_content.py --extras <release-extras> <folder with the release's zips>

Every file of the content (running-shoes/, characters/, gear/, voices/, the loose model and effect files) must be in every download, byte for byte: in the
setup zips under their top folder, in the No-PC Android zips inside the .apk (assets/standalone-extras.zip). A folder of a character or a gear must have its
CREDITS.txt and origins.json. Also says which device has no download at all. Ends with an error when anything is missing or differs.
"""
import argparse
import hashlib
import io
import os
import re
import sys
import zipfile
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import embed_content  # noqa: E402

DEVICES = {"PC": r"PC-Setup", "Android with a PC": r"-Android-Setup", "Android without a PC, 64-bit": r"NoPC-64bit", "Android without a PC, 32-bit": r"NoPC-32bit",
           "Linux": r"Linux-Setup", "Mac": r"Mac-Setup", "iPhone / iPad": r"iOS-Setup", "Switch": r"-Switch-Setup", "Switch 2": r"Switch2-Setup", "PS5": r"PS5-Setup"}


def sums(z, strip):
    out = {}
    for i in z.infolist():
        if not i.is_dir():
            name = i.filename.split("/", 1)[1] if strip and "/" in i.filename else i.filename
            out[name] = (i.file_size, i.CRC)
    return out


def held(path):
    """name -> (size, crc) of a download"""
    with zipfile.ZipFile(path) as z:
        apk = [n for n in z.namelist() if n.endswith(".apk")]
        if apk:
            with zipfile.ZipFile(io.BytesIO(z.read(apk[0]))) as a:
                inner = [n for n in a.namelist() if n.endswith("standalone-extras.zip")]
                if not inner:
                    return {}
                with zipfile.ZipFile(io.BytesIO(a.read(inner[0]))) as e:
                    return sums(e, False)
        return sums(z, True)


def wanted(extras):
    """name -> (size, crc) of the content"""
    want = {}
    for rel in embed_content.content_files(extras):
        with open(os.path.join(extras, rel), "rb") as f:
            data = f.read()
        want[rel] = (len(data), zlib.crc32(data) & 0xFFFFFFFF)
    return want


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--extras", required=True)
    ap.add_argument("--only", action="append", default=[], help="a device's name: check only this one (the others may be missing)")
    ap.add_argument("folder", help="the folder with the zips, or one zip")
    a = ap.parse_args()
    want, bad = wanted(a.extras), 0
    if not want:
        sys.exit("no content in %s" % a.extras)
    for item in sorted({"/".join(r.split("/")[:2]) for r in want if r.split("/")[0] in ("gear", "characters", "voices") and r.count("/") >= 2}):
        for need in ("CREDITS.txt", "origins.json"):
            if item + "/" + need not in want:
                print("!! %s has no %s" % (item, need))
                bad += 1
    zips = [a.folder] if os.path.isfile(a.folder) else [os.path.join(a.folder, n) for n in sorted(os.listdir(a.folder)) if n.endswith(".zip")]
    print("%d content files, %.1f MB (list %s)" % (len(want), sum(s for s, _ in want.values()) / 1048576, hashlib.sha256(repr(sorted(want.items())).encode()).hexdigest()[:12]))
    for device, pattern in DEVICES.items():
        if a.only and device not in a.only:
            continue
        mine = [z for z in zips if re.search(pattern, os.path.basename(z))]
        if not mine:
            print("!! %-30s no download" % device)
            bad += 1
        for z in mine:
            has = held(z)
            missing = [r for r in want if r not in has]
            other = [r for r in want if r in has and has[r] != want[r]]
            print("%s %-30s %d of %d files%s" % ("!!" if missing or other else "ok", device, len(want) - len(missing), len(want), ", %d differ" % len(other) if other else ""))
            for r in (missing + other)[:12]:
                print("      %s %s" % ("missing:" if r in missing else "differs:", r))
            bad += len(missing) + len(other)
    if bad:
        sys.exit("NOT complete: %d problem(s)" % bad)
    print("every device has every file")


if __name__ == "__main__":
    main()
