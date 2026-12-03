#!/usr/bin/env python3
"""Inspect and build an imported standalone GameCube edition on Windows."""
import argparse
from contextlib import contextmanager
import hashlib
import os
from pathlib import Path
import stat
import struct
import subprocess
import sys
import tempfile
from zipfile import BadZipFile, ZipFile, is_zipfile

ROOT = Path(__file__).resolve().parents[1]
DISC_SUFFIXES = {".iso", ".gcm"}
MAX_DISC = 0xffff8000
MAGIC = b"\xc2\x33\x9f\x3d"


def read_at(stream, offset, length, size):
    if offset > size or length > size - offset:
        raise ValueError("Disc structures extend past the end of the image.")
    stream.seek(offset)
    data = stream.read(length)
    if len(data) != length:
        raise ValueError("The disc image is truncated.")
    return data


def inspect_disc(stream, size):
    if not 0x440 <= size <= MAX_DISC:
        raise ValueError("The disc image size is outside the supported GameCube range.")
    header = read_at(stream, 0, 0x440, size)
    if header[0x1c:0x20] != MAGIC:
        raise ValueError("Choose an uncompressed GameCube ISO or GCM.")
    dol_start, fst_start, fst_len = struct.unpack_from(">3I", header, 0x420)
    if not (0x440 <= dol_start < fst_start and 12 <= fst_len <= 4 << 20):
        raise ValueError("The disc has an unsupported executable or file table layout.")
    dol_header = read_at(stream, dol_start, 0x100, fst_start)
    offsets, addresses, lengths = (struct.unpack_from(">18I", dol_header, off) for off in (0, 0x48, 0x90))
    entry = struct.unpack_from(">I", dol_header, 0xe0)[0]
    arena_end = (0x81800000 - fst_len) & ~31
    sections = []
    dol_len = 0x100
    for i, (offset, address, length) in enumerate(zip(offsets, addresses, lengths)):
        if not length:
            continue
        if (offset < 0x100 or dol_start + offset + length > fst_start or
                address < 0x80000100 or address + length > arena_end or
                (i < 7 and (address | length) & 3)):
            raise ValueError("The disc executable has an invalid section.")
        sections.append((address, address + length))
        dol_len = max(dol_len, offset + length)
    sections.sort()
    if any(end > next_start for (_, end), (next_start, _) in zip(sections, sections[1:])):
        raise ValueError("Executable sections overlap in memory.")
    bss, bss_len = struct.unpack_from(">II", dol_header, 0xd8)
    if bss_len and (bss < 0x80000100 or bss + bss_len > arena_end):
        raise ValueError("The executable's zero-initialized data does not fit in GameCube memory.")
    if entry & 3 or not any(a <= entry < a + n for a, n in zip(addresses[:7], lengths[:7])):
        raise ValueError("The executable entry is outside aligned code.")
    fst = read_at(stream, fst_start, fst_len, size)
    root_type, root_parent, count = struct.unpack_from(">3I", fst)
    if root_type != 0x01000000 or root_parent or not 1 <= count <= fst_len // 12:
        raise ValueError("Invalid root directory in the disc file table.")
    names = fst[count * 12:]
    stack = [(0, count)]
    for i in range(1, count):
        while i == stack[-1][1]:
            stack.pop()
        tag, start, end = struct.unpack_from(">3I", fst, i * 12)
        name_offset = tag & 0xffffff
        stop = names.find(b"\0", name_offset)
        if stop <= name_offset:
            raise ValueError("Invalid name in the disc file table.")
        if tag >> 24 == 1:
            parent, limit = stack[-1]
            if start != parent or not i < end <= limit:
                raise ValueError("Invalid directory bounds in the disc file table.")
            stack.append((i, end))
        elif tag >> 24 or start + end > size:
            raise ValueError("A disc file is outside the supplied image.")
        elif names[name_offset:stop].lower().endswith(b".rel"):
            raise ValueError("This disc loads separate REL code. The standalone importer needs one linked executable.")
    dol = read_at(stream, dol_start, dol_len, size)
    return header, dol, fst


def choose(candidates):
    if len(candidates) != 1:
        if candidates:
            raise ValueError("This package has several disc images. Select the one you want to run.")
        raise ValueError("No ISO or GCM inside. If this is a patcher or patch, apply it to your disc and import the output.")
    return candidates[0]


@contextmanager
def open_input(source):
    if source.is_dir():
        candidates = [p for p in source.rglob("*") if p.suffix.lower() in DISC_SUFFIXES
                      and p.is_file() and not p.is_symlink()]
        source = choose(candidates)
    if source.suffix.lower() == ".dol":
        raise ValueError("A standalone DOL still needs its disc files. Import the assembled ISO or GCM.")
    if source.suffix.lower() == ".zip" or is_zipfile(source):
        with ZipFile(source) as archive:
            member = choose([m for m in archive.infolist() if not m.is_dir()
                             and Path(m.filename).suffix.lower() in DISC_SUFFIXES
                             and not stat.S_ISLNK(m.external_attr >> 16)])
            # The member name never becomes an output path.
            with archive.open(member) as stream:
                yield stream, member.file_size
    else:
        with source.open("rb") as stream:
            yield stream, source.stat().st_size


def publish(path, data):
    if path.is_file() and path.read_bytes() == data:
        return
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as temp:
        staged = Path(temp.name)
        try:
            temp.write(data)
            temp.close()
            os.replace(staged, path)
        finally:
            temp.close()
            staged.unlink(missing_ok=True)


def prepare_disc(source, profiles):
    profiles.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=profiles, delete=False) as temp:
        staged = Path(temp.name)
        try:
            with open_input(source) as (stream, size):
                if not 0x440 <= size <= MAX_DISC:
                    raise ValueError("The supplied disc image is too large or incomplete.")
                digest = hashlib.sha256()
                remaining = size
                while remaining:
                    chunk = stream.read(min(4 << 20, remaining))
                    if not chunk:
                        raise ValueError("The supplied image was truncated while reading.")
                    temp.write(chunk)
                    digest.update(chunk)
                    remaining -= len(chunk)
                if stream.read(1):
                    raise ValueError("The supplied image grew while reading.")
            temp.close()
            with staged.open("rb") as disc:
                header, dol, fst = inspect_disc(disc, size)
            profile = profiles / ("import-" + digest.hexdigest()[:24])
            profile.mkdir(exist_ok=True)
            layout = hashlib.sha256(header + dol + fst).digest()
            signature = ("#define EDITION_DISC_SIZE %dull\n#define EDITION_DOL_SIZE %du\n"
                         "#define EDITION_FST_SIZE %du\n#define EDITION_DISC_DIGEST {%s}\n" %
                         (size, len(dol), len(fst), ", ".join("0x%02x" % x for x in layout)))
            publish(profile / "main.dol", dol)
            publish(profile / "edition_disc.h", signature.encode("ascii"))
            os.replace(staged, profile / "game.iso")
            return profile
        finally:
            temp.close()
            staged.unlink(missing_ok=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("source", type=Path)
    ap.add_argument("--prepare-only", action="store_true")
    ap.add_argument("--llvm-mingw", type=Path)
    ap.add_argument("--sdl", type=Path)
    ap.add_argument("--imgui", type=Path)
    ap.add_argument("--ninja", type=Path)
    args = ap.parse_args()
    profiles = ROOT / "build/editions"
    print("Reading the package and checking the disc layout...", flush=True)
    profile = prepare_disc(args.source.resolve(), profiles)
    if not args.prepare_only:
        tools = Path(os.environ["LOCALAPPDATA"]) / "SonicRidersSetup/tools"
        ninja = args.ninja or tools / "ninja/ninja.exe"
        if not ninja.is_file():
            raise ValueError("Ninja is missing. Run the Windows PC setup first.")
        subprocess.run([sys.executable, "configure.py", "--edition", profile.name,
                        "--target", "host", "--toolchain", "mingw",
                        "--llvm-mingw", args.llvm_mingw or tools / "llvm-mingw",
                        "--sdl", args.sdl or tools / "sdl2",
                        "--imgui", args.imgui or tools / "imgui"], cwd=ROOT, check=True)
        subprocess.run([ninja, "-f", profile / "build.ninja"], cwd=ROOT, check=True)
        (profile / "play").mkdir(exist_ok=True)
        publish(profiles / "active.txt", profile.name.encode("ascii"))
    print("Prepared " + profile.name, flush=True)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, BadZipFile, RuntimeError, subprocess.CalledProcessError) as error:
        sys.exit("Edition import: %s" % error)
