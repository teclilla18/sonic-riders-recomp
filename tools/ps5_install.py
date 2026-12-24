#!/usr/bin/env python3
"""Lay out only the PS5 build's own files as they sit on the console; keep everything else that is there.

    python3 tools/ps5_install.py --title dist/PPSA99280 --destination build/ps5/data/homebrew/PPSA99280 [--iso IMAGE] [--extras DIR]

The PS5 counterpart of tools/switch2_install.py, for setup.ps1 -Target ps5 (which runs it in WSL). It checks that
--title is a signed PS5 title folder for PPSA99280, copies its build products (eboot.bin, sce_sys/, sce_module/,
licenses/, README.txt) into --destination through checksum-verified temporary files, and writes build-info.json
(the files and the eboot's SHA-256). The player's files in --destination are never touched: saves/, settings.ini,
the logs, the pipeline cache and SonicRiders.iso. With --iso, the disc image is linked in as SonicRiders.iso when
the folder has none (a hard link: no second copy on the disk), so the folder is complete for copying by hand.
With --extras, the optional files of tools/extra_files.py that DIR has (Running Shoes models and animations, effects,
achievement pictures) go in too.
SPDX-License-Identifier: MIT
"""
import argparse
import hashlib
import json
import os
import shutil
import sys
from pathlib import Path

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from extra_files import extra_files  # noqa: E402

TITLE_ID = "PPSA99280"
SELF_MAGIC = bytes.fromhex("4f153d1d")  # 0x1D3D154F, the console's signed-ELF container (ps5/tools/link-title.sh)
PRODUCTS = ("eboot.bin", "README.txt", "sce_sys", "sce_module", "licenses")


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def copy_checked(src, dst, rel):
    dst.parent.mkdir(parents=True, exist_ok=True)
    temporary = dst.with_name(dst.name + ".installing")
    shutil.copyfile(src, temporary)
    if sha256(temporary) != sha256(src):
        temporary.unlink()
        raise OSError("installation copy checksum mismatch: %s" % rel)
    temporary.replace(dst)


def install(title, destination, iso=None, extras=None):
    title, destination = Path(title), Path(destination)
    eboot = title / "eboot.bin"
    if not eboot.is_file() or eboot.read_bytes()[:4] != SELF_MAGIC:
        raise ValueError("%s is not a PS5 title folder: no signed eboot.bin" % title)
    param = json.loads((title / "sce_sys" / "param.json").read_text(encoding="utf-8"))
    if param.get("titleId") != TITLE_ID:
        raise ValueError("%s is title %s, not %s" % (title, param.get("titleId"), TITLE_ID))
    destination.mkdir(parents=True, exist_ok=True)
    copied = []
    for name in PRODUCTS:
        source = title / name
        if not source.exists():
            continue
        files = [source] if source.is_file() else sorted(p for p in source.rglob("*") if p.is_file())
        for src in files:
            rel = src.relative_to(title)
            copy_checked(src, destination / rel, rel)
            copied.append(rel.as_posix())
    added = extra_files(extras) if extras else []
    for rel in added:
        copy_checked(Path(extras) / rel, destination / rel, rel)
    manifest = {"format": "sonicriders-ps5-v1", "title_id": TITLE_ID, "eboot_sha256": sha256(eboot), "files": copied}
    (destination / "build-info.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    disc = destination / "SonicRiders.iso"
    if iso and not disc.exists():
        try:
            os.link(iso, disc)
            print("ps5_install: disc image linked in as SonicRiders.iso")
        except OSError as e:
            print("ps5_install: the disc image was not linked in (%s): add it as SonicRiders.iso when copying by hand"
                  % e.strerror)
    if extras:
        print("ps5_install: %d extra file(s) (Running Shoes, effects, achievement pictures)" % len(added))
    print("ps5_install: %d files in %s (eboot %s)" % (len(copied), destination, manifest["eboot_sha256"][:12]))


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--title", required=True, help="the built title folder (dist/PPSA99280)")
    ap.add_argument("--destination", required=True, help="where it goes, laid out as on the console")
    ap.add_argument("--iso", help="the disc image, linked in as SonicRiders.iso when the folder has none")
    ap.add_argument("--extras", help="the folder with the optional files (tools/extra_files.py), the setup's own")
    a = ap.parse_args()
    try:
        install(a.title, a.destination, a.iso, a.extras)
    except (OSError, ValueError) as e:
        sys.exit("ps5_install: %s" % e)


if __name__ == "__main__":
    main()
