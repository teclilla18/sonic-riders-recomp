#!/usr/bin/env python3
"""Sonic Riders for the PlayStation 5 (from the Brawl Recompiled port) - mirror a source tree into the build tree, touching only what changed.

    mirror.py SRC DST [--rewrite FROM TO]... [--keep RELPATH]...

Like rsync -a --delete, with two differences that keep a re-run of build-ps5.sh from recompiling every
translated function (a new timestamp on one header the shards include would):

- a file whose content is already right in DST is left alone, timestamp and all;
- in the translator's sources (.cmake .S .cpp .h, as tools/build-linux.sh rewrites them) each FROM is replaced by TO first: the translator
  writes absolute paths, which must name the build tree (whose runtime carries the console's patch).

--keep RELPATH: never written or deleted here (the files ps5/patches/runtime.patch owns in DST).
SPDX-License-Identifier: MIT
"""
import argparse
import os
import pathlib
import shutil
import sys

TEXT = {".cmake", ".S", ".cpp", ".h"}  # what tools/build-linux.sh rewrites too


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("src")
    parser.add_argument("dst")
    parser.add_argument("--rewrite", nargs=2, action="append", default=[], metavar=("FROM", "TO"))
    parser.add_argument("--keep", action="append", default=[])
    parser.add_argument("--skip", action="append", default=[], help="a subtree left out entirely")
    args = parser.parse_args()
    src, dst = pathlib.Path(args.src), pathlib.Path(args.dst)
    keep = {pathlib.PurePosixPath(k) for k in args.keep}
    skips = tuple(s.rstrip("/") + "/" for s in args.skip)
    skipped = lambda rel: str(rel).startswith(skips) if skips else False
    rewrites = [(a.encode(), b.encode()) for a, b in args.rewrite if a]
    written = 0
    seen = set()
    for directory, _, files in os.walk(src):
        rel_dir = pathlib.Path(directory).relative_to(src)
        for name in files:
            rel = pathlib.PurePosixPath((rel_dir / name).as_posix())
            seen.add(rel)
            if rel in keep or skipped(rel):
                continue
            source, target = src / rel, dst / rel
            data = source.read_bytes()
            if rewrites and source.suffix in TEXT:
                for old, new in rewrites:
                    data = data.replace(old, new)
            if target.is_file() and target.stat().st_size == len(data) and target.read_bytes() == data:
                continue
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
            shutil.copymode(source, target)
            written += 1
    removed = 0
    if dst.is_dir():
        for directory, _, files in os.walk(dst):
            rel_dir = pathlib.Path(directory).relative_to(dst)
            for name in files:
                rel = pathlib.PurePosixPath((rel_dir / name).as_posix())
                if rel not in seen and rel not in keep and not skipped(rel):
                    (dst / rel).unlink()
                    removed += 1
    print(f"mirror {src} -> {dst}: {written} written, {removed} removed", file=sys.stderr)


if __name__ == "__main__":
    main()
