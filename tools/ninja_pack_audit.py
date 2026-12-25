#!/usr/bin/env python3
"""Validate a custom character / Extreme Gear package made of Ninja GameCube files.

Reads a package folder laid out like the Silver / Psychic Wave package (docs/notes/custom-characters.md):
  Files/Model/*.gno, Files/Model/*.gvr                 character model and textures
  Files/Extreme Gear/<Gear>/*.gno, *.gvr               gear model and textures
  Files/Animation/<GG><SLV|UNI>.tbl                    motion tables (GG = group, e.g. BD)
  01 Animations/*/*.gnm                                single clips
  02 Animation and Timing/Clip ranges.csv              optional documentation
  03 Motion Routing/Motion slots.csv                   optional documentation

Prints facts only (no data from the files is copied anywhere):
  nodes   node table of each .gno (parent, palette entry, flags, local translation, rest world position)
  motions header, rate, track encodings of every .gnm; whether the runtime decoder supports them
  tables  slot layout of each .tbl, cross-checked against the .gnm files and Motion slots.csv
  dupes   byte-identical .gnm files (explains clips missing from Clip ranges.csv)

Usage: py -3 -I tools/ninja_pack_audit.py <package folder> [nodes|motions|tables|dupes|all]
Run with -I: the package is outside data.
"""
import collections
import csv
import glob
import hashlib
import os
import struct
import sys


def le32(b, o):
    return struct.unpack_from("<I", b, o)[0]


def be32(b, o):
    return struct.unpack_from(">I", b, o)[0]


def chunks(b, start=0):
    """Ninja chunk list: 4-byte id, little-endian size, big-endian data. Returns (data base, {id: offset}, end)."""
    if b[start:start + 4] != b"NGIF":
        raise ValueError("not a Ninja file")
    base = start + 8 + le32(b, start + 4)
    found, pos = {}, start
    while pos + 8 <= len(b):
        kind = b[pos:pos + 4]
        found.setdefault(kind, pos)
        pos += 8 + le32(b, pos + 4)
        if kind == b"NEND":
            break
    return base, found, pos


def cmd_nodes(root):
    for path in sorted(glob.glob(os.path.join(root, "Files", "**", "*.gno"), recursive=True)):
        b = open(path, "rb").read()
        base, ch, _ = chunks(b)
        obj = base + be32(b, ch[b"NGOB"] + 8)
        count, offset, palette = be32(b, obj + 0x28), base + be32(b, obj + 0x30), be32(b, obj + 0x34)
        names = []
        if b"NGTL" in ch:
            names = [s.decode("latin1") for s in b[ch[b"NGTL"] + 8:ch[b"NGOB"]].split(b"\0") if s.endswith(b".gvr")]
        print(f"== {os.path.relpath(path, root)}: {count} nodes, {palette} skin matrices, textures {names}")
        print("  i  par pal flags     t(x y z)                  rot(x y z, 65536 = 360 deg)   rest world position")
        for i in range(count):
            r = offset + i * 0x80
            flags, pal, parent = struct.unpack_from(">Ihh", b, r)
            t = struct.unpack_from(">3f", b, r + 0x0C)
            rot = struct.unpack_from(">3i", b, r + 0x18)
            m = struct.unpack_from(">12f", b, r + 0x30)  # inverse bind (3x4, rows)
            rr = [[m[0], m[1], m[2]], [m[4], m[5], m[6]], [m[8], m[9], m[10]]]
            tt = [m[3], m[7], m[11]]
            w = [-sum(rr[k][j] * tt[k] for k in range(3)) for j in range(3)]
            print(f"{i:3d} {parent:4d} {pal:3d} {flags:08X} ({t[0]:6.3f} {t[1]:6.3f} {t[2]:6.3f})"
                  f"  ({rot[0]:6d} {rot[1]:6d} {rot[2]:6d})  ({w[0]:6.2f} {w[1]:6.2f} {w[2]:6.2f})")


# Track encodings the runtime's NGMO reader decodes (modkit_motion.h): transform masks within 0x3ff00,
# frame times 2 or 4 bytes, values 2 or 4 bytes, interpolation modes 2 / 4 / 512 / 1024.
def track_supported(flags, mode):
    mask = flags & 0x3FF00
    if not mask:
        return "no transform (visibility / event track)"
    ok = (flags & 3) in (1, 2) and (mode & 0xFFFF) in (2, 4, 512, 1024)
    return "decoded" if ok else "UNSUPPORTED"


def cmd_motions(root):
    heads, rates, kinds, maxnode = collections.Counter(), collections.Counter(), collections.Counter(), 0
    files = sorted(glob.glob(os.path.join(root, "01 Animations", "*", "*.gnm")))
    for path in files:
        b = open(path, "rb").read()
        base, ch, _ = chunks(b)
        mo = base + be32(b, ch[b"NGMO"] + 8)
        heads[f"{be32(b, mo):08X}"] += 1
        rates[struct.unpack_from(">f", b, mo + 20)[0]] += 1
        tracks, lst = be32(b, mo + 12), base + be32(b, mo + 16)
        for i in range(tracks):
            t = lst + 40 * i
            flags, mode = be32(b, t), be32(b, t + 4)
            maxnode = max(maxnode, be32(b, t + 8))
            kinds[(f"{flags:06X}", f"{mode:06X}", track_supported(flags, mode))] += 1
    print(f"{len(files)} clips; motion types {dict(heads)}; rates {dict(rates)}; highest node {maxnode}")
    print("  (the game's own looping banks use 0x10020001; bits 0x70000 hold the playback mode [meaning per value not yet verified])")
    for (flags, mode, verdict), n in kinds.most_common():
        print(f"  track flags {flags} mode {mode}: {n:5d}  {verdict}")


def gnm_index(root):
    by_name, by_hash = {}, collections.defaultdict(list)
    for path in glob.glob(os.path.join(root, "01 Animations", "*", "*.gnm")):
        h = hashlib.sha1(open(path, "rb").read()).hexdigest()
        by_name[os.path.basename(path)] = h
        by_hash[h].append(os.path.basename(path))
    return by_name, by_hash


def cmd_tables(root):
    by_name, by_hash = gnm_index(root)
    bad = 0
    for path in sorted(glob.glob(os.path.join(root, "Files", "Animation", "*.tbl"))):
        b = open(path, "rb").read()
        slots, size = be32(b, 0), be32(b, 4)
        stem = os.path.basename(path)[:-4]
        group, kind = stem[:2], stem[2:]
        used = 0
        for s in range(slots):
            off = be32(b, 8 + 4 * s)
            if not off:
                continue
            used += 1
            _, _, end = chunks(b, off)
            h = hashlib.sha1(b[off:end]).hexdigest()
            want = f"{group} {s:02d} - {'Shared' if kind == 'UNI' else 'Silver'}.gnm"
            if by_name.get(want) != h:
                bad += 1
                print(f"  MISMATCH {stem} slot {s}: expected {want}, holds {by_hash.get(h)}")
        print(f"{stem}: {slots} slots, {used} used, size field {'ok' if size == len(b) else 'WRONG'}")
    print(f"slot / file mismatches: {bad}")
    route = os.path.join(root, "03 Motion Routing", "Motion slots.csv")
    if os.path.exists(route):
        c = collections.Counter()
        for r in csv.DictReader(open(route, encoding="utf-8")):
            c[(bool(r["Silver action"]), bool(r["Shared action"]))] += 1
        print(f"Motion slots.csv: own + shared {c[(True, True)]}, own only {c[(True, False)]}, "
              f"shared only {c[(False, True)]}, empty {c[(False, False)]}")


def cmd_dupes(root):
    by_name, by_hash = gnm_index(root)
    listed = set()
    ranges = os.path.join(root, "02 Animation and Timing", "Clip ranges.csv")
    if os.path.exists(ranges):
        listed = {os.path.basename(r["File"].replace("\\", "/")) for r in csv.DictReader(open(ranges, encoding="utf-8"))}
    groups = [sorted(v) for v in by_hash.values() if len(v) > 1]
    extra = sum(len(g) - 1 for g in groups)
    unlisted = sorted(set(by_name) - listed) if listed else []
    covered = all(any(by_name[o] == by_name[u] for o in listed) for u in unlisted)
    print(f"{len(by_name)} clips, {len(by_hash)} distinct contents, {len(groups)} duplicate groups ({extra} extra copies)")
    if listed:
        print(f"{len(unlisted)} clips missing from Clip ranges.csv; all are byte copies of a listed clip: {covered}")
    for g in sorted(groups):
        print("  " + " = ".join(g))


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    root, what = sys.argv[1], (sys.argv[2] if len(sys.argv) > 2 else "all")
    for name, fn in (("nodes", cmd_nodes), ("motions", cmd_motions), ("tables", cmd_tables), ("dupes", cmd_dupes)):
        if what in (name, "all"):
            fn(root)
    return 0


if __name__ == "__main__":
    sys.exit(main())
