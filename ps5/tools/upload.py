#!/usr/bin/env python3
"""Sonic Riders for the PlayStation 5 - send the title folder to the console over FTP, on every platform.

    python3 ps5/tools/upload.py PS5_ADDRESS [--port 2121] [--iso IMAGE [--reupload-iso]] [--from FOLDER] [--extras DIR]

The Python counterpart of upload.sh (no lftp needed, so it runs on Windows too). FOLDER (default dist/PPSA99280)
goes to /data/homebrew/PPSA99280 on the console: files that changed (size or a newer local time) are sent, nothing
there is deleted, so saves/, settings.ini, the logs and the disc image stay. With --iso the disc image is sent as
SonicRiders.iso when the console does not have one of that size (1.4 GB, once), or with --reupload-iso always (one
there that is damaged). It goes up as SonicRiders.iso.part and takes the name once it is all there, so a send that
stops half way leaves the console's own copy as it was. With --extras, the optional files of tools/extra_files.py that
DIR has (Running Shoes models and animations, effects, achievement pictures) are sent too, each time: a changed
animation can keep its size.
SPDX-License-Identifier: MIT
"""
import argparse
import ftplib
import os
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from extra_files import extra_files  # noqa: E402

DEST = "/data/homebrew/PPSA99280"


def listing_sizes(ftp, path):
    """name -> size (None for a folder or an unknown size) from LIST's ls-style lines"""
    sizes, lines = {}, []
    try:
        ftp.retrlines("LIST " + path, lines.append)
    except ftplib.error_perm:
        return sizes
    for line in lines:
        parts = line.split(None, 8)
        if len(parts) == 9:
            name = parts[8].rsplit("/", 1)[-1]
            sizes[name] = None if line.startswith("d") else int(parts[4]) if parts[4].isdigit() else None
    return sizes


def remote_sizes(ftp, path):
    """name -> size of what a console folder holds (None: a folder): MLSD, else LIST"""
    sizes = {}
    try:
        for name, facts in ftp.mlsd(path, facts=["type", "size"]):
            if facts.get("type") == "file" and facts.get("size", "").isdigit():
                sizes[name] = int(facts["size"])
            elif name not in (".", ".."):
                sizes[name] = None
        if sizes:
            return sizes
    except (ftplib.error_perm, ftplib.error_reply):
        pass
    return listing_sizes(ftp, path)


def remote_size(ftp, path):
    """the size of one file on the console, or None when it is not there: SIZE (binary mode, which servers want
    for it), else the folder's listing"""
    try:
        return ftp.size(path)
    except ftplib.error_perm as e:
        if str(e)[:3] == "550":  # no such file
            return None
    except (ftplib.error_reply, ValueError, TypeError):
        pass
    folder, name = path.rsplit("/", 1)
    return remote_sizes(ftp, folder).get(name)


def ensure_dir(ftp, path):
    try:
        ftp.mkd(path)
    except ftplib.error_perm:
        pass


def send(ftp, local, remote, label):
    size = local.stat().st_size
    sent = [0]

    def block(b):
        sent[0] += len(b)
        if size > 64 << 20 and sent[0] % (64 << 20) < len(b):
            print("upload: %s %d%%" % (label, sent[0] * 100 // size), flush=True)
    with open(local, "rb") as f:
        ftp.storbinary("STOR " + remote, f, blocksize=1 << 20, callback=block)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("address")
    ap.add_argument("--port", type=int, default=int(os.environ.get("PS5_FTP_PORT", "2121")))
    ap.add_argument("--iso", help="your disc image: sent as SonicRiders.iso when the console has none of its size")
    ap.add_argument("--reupload-iso", action="store_true", help="with --iso: send it even if the console has one")
    ap.add_argument("--from", dest="src", default=str(Path(__file__).resolve().parents[2] / "dist" / "PPSA99280"))
    ap.add_argument("--extras", help="the folder with the optional files (tools/extra_files.py)")
    a = ap.parse_args()
    src = Path(a.src)
    if not (src / "eboot.bin").is_file():
        sys.exit("upload: no %s: build it first" % (src / "eboot.bin"))
    try:
        ftp = ftplib.FTP()
        ftp.connect(a.address, a.port, timeout=20)
        ftp.login()
        ftp.voidcmd("TYPE I")  # binary: what the files are, and what SIZE answers in
    except (OSError, ftplib.Error) as e:
        sys.exit("upload: cannot reach the PS5's FTP server at %s:%d (%s): is it running, on this network?"
                 % (a.address, a.port, e))
    print("upload: %s -> ftp://%s:%d%s" % (src, a.address, a.port, DEST))
    count = 0
    ensure_dir(ftp, "/data/homebrew")
    for root, dirs, files in os.walk(src):
        rel = Path(root).relative_to(src).as_posix()
        rdir = DEST if rel == "." else DEST + "/" + rel
        ensure_dir(ftp, rdir)
        have = remote_sizes(ftp, rdir)
        for name in sorted(files):
            local = Path(root) / name
            if have.get(name) == local.stat().st_size and name != "eboot.bin":
                continue  # same size: unchanged (eboot.bin is always sent: a rebuild can keep its size)
            send(ftp, local, rdir + "/" + name, name)
            count += 1
    if a.extras:
        extras, made = extra_files(a.extras), set()
        for rel in extras:
            folder = DEST
            for part in rel.split("/")[:-1]:
                folder += "/" + part
                if folder not in made:
                    ensure_dir(ftp, folder)
                    made.add(folder)
            send(ftp, Path(a.extras) / rel, DEST + "/" + rel, rel)
        count += len(extras)
        print("upload: %d extra file(s) (Running Shoes, effects, achievement pictures)" % len(extras), flush=True)
    if a.iso:
        iso = Path(a.iso)
        size = iso.stat().st_size
        there = remote_size(ftp, DEST + "/SonicRiders.iso")
        if there == size and not a.reupload_iso:
            print("upload: the console already has the disc image (SonicRiders.iso, %d bytes): not sent again" % size)
        else:
            why = ("sending it again, as asked" if there == size else "the console has none yet" if there is None
                   else "the console's copy is %d bytes, not %d" % (there, size))
            print("upload: the disc image (1.4 GB): %s" % why, flush=True)
            part = DEST + "/SonicRiders.iso.part"
            send(ftp, iso, part, "SonicRiders.iso")
            try:  # the finished copy takes the name: a send that stopped half way never replaces a good one
                if there is not None:
                    ftp.delete(DEST + "/SonicRiders.iso")
                ftp.rename(part, DEST + "/SonicRiders.iso")
            except ftplib.error_perm as e:  # a server without rename: send it under its own name
                print("upload: the FTP server did not rename it (%s): sending it as SonicRiders.iso" % e)
                send(ftp, iso, DEST + "/SonicRiders.iso", "SonicRiders.iso")
                try:
                    ftp.delete(part)
                except ftplib.error_perm:
                    pass
            count += 1
    ftp.quit()
    print("upload: done (%d file(s) sent). Start Sonic Riders from the home screen (ShadowMountPlus lists "
          "/data/homebrew)." % count)
    return 0


if __name__ == "__main__":
    sys.exit(main())
