"""Audit an unpacked racer pack (P<letter>00 / P<letter>00M after SR_UNPACK) and compare it with another.

Used to check whether an added character's pack, made to replace a native racer, keeps that racer's skeleton (so
the game's own animations for that racer can drive it) and which parts differ (docs/notes/custom-characters.md,
"Native-pack characters"). Reads only the files given on the command line; prints structure facts, no data.

    py -3 -I tools/racer_pack_audit.py <pack.bin> [<reference pack.bin>] [--meshes]

Unpack first with the runtime's developer switch, e.g.
    SR_UNPACK="<mod>/PA00>blaze.bin;disc:PA00>amy.bin"   (output stays local: unpacked disc files are game data)
"""
import struct
import sys


def be32(b, o):
    return struct.unpack_from(">I", b, o)[0]


def archive_parts(b):
    """Riders archive (modkit_archive.h): u32 group count, u8 part count per group, then (aligned) u16 first part
    per group, u16 type per group, then one u32 offset per part (0 = empty)."""
    groups = be32(b, 0)
    if not 0 < groups < 4096:
        return None
    counts = list(b[4:4 + groups])
    index = (groups + 7) & ~3
    total = sum(counts)
    offsets_at = index + 4 * groups
    offs = [be32(b, offsets_at + 4 * i) for i in range(total)]
    ends = sorted(set(o for o in offs if o) | {len(b)})
    out = []
    for g in range(groups):
        first = struct.unpack_from(">H", b, index + 2 * g)[0]
        gtype = struct.unpack_from(">H", b, index + 2 * (groups + g))[0]
        for s in range(counts[g]):
            o = offs[first + s]
            out.append((gtype, s, o, (next(x for x in ends if x > o) - o) if o else 0))
    return out


def ninja_chunks(b, start, size):
    """Ninja chunks (4-char id + little-endian length) inside one part; returns (data base, [(id, pos, len)])."""
    out, p, end = [], start, start + size
    base = start + 8 + struct.unpack_from("<I", b, start + 4)[0] if b[start:start + 4] == b"NGIF" else start
    while p + 8 <= end:
        cid = b[p:p + 4]
        if not all(32 <= c < 127 for c in cid):
            break
        n = struct.unpack_from("<I", b, p + 4)[0]
        out.append((cid.decode(), p, n))
        if cid == b"NEND":
            break
        p += 8 + n
    return base, out


def object_nodes(b, ngob, base):
    """NGOB (tools/ninja_pack_audit.py layout): node count +0x28, node array +0x30, skin matrices +0x34;
    node record 0x80 bytes: flags, palette, parent, child, sibling, translation, rotation (16.16 ints), scale."""
    obj = base + be32(b, ngob + 8)
    count, offset, palette = be32(b, obj + 0x28), base + be32(b, obj + 0x30), be32(b, obj + 0x34)
    nodes = []
    for i in range(count):
        r = offset + i * 0x80
        flags, pal, parent, child, sibling = struct.unpack_from(">Ihhhh", b, r)
        tr = struct.unpack_from(">3f", b, r + 0x0C)
        rot = struct.unpack_from(">3i", b, r + 0x18)
        nodes.append((flags, pal, parent, child, sibling, tr, rot))
    # sub-objects (+0x38 count, +0x3C pointer): {type, nMeshset, pMeshset, nTex, pTex}; mesh set 0x24 bytes
    # {centre[3], radius, node, palette, material, vertex list, primitive} (runtime/src/gear_icon.c)
    meshes = []
    n_sub, p_sub = be32(b, obj + 0x38), be32(b, obj + 0x3C)
    for k in range(min(n_sub, 8)):
        sub = base + p_sub + 0x14 * k
        n_set, p_set = be32(b, sub + 4), be32(b, sub + 8)
        for m in range(min(n_set, 512)):
            r = base + p_set + 0x24 * m
            radius = struct.unpack_from(">f", b, r + 0xC)[0]
            node, pal, mat = struct.unpack_from(">iii", b, r + 0x10)
            meshes.append((k, node, pal, mat, radius))
    return dict(nodes=nodes, mtx_pal=palette, meshes=meshes)


def scan(path):
    b = open(path, "rb").read()
    parts = archive_parts(b) or []
    info = {"size": len(b), "parts": []}
    for g, s, o, n in parts:
        entry = dict(group=g, slot=s, offset=o, size=n, chunks=[], object=None, textures=[])
        if n:
            nbase, ch = ninja_chunks(b, o, n)
            entry["chunks"] = [c for c, _, _ in ch]
            for cid, p, ln in ch:
                if cid == "NGOB":
                    try:
                        entry["object"] = object_nodes(b, p, nbase)
                    except struct.error:
                        entry["object"] = "unreadable"
                if cid == "NGTL":
                    entry["textures"] = [x.decode("latin1") for x in b[p + 8:p + 8 + ln].split(b"\0")
                                         if x.lower().endswith(b".gvr")]
        info["parts"].append(entry)
    return info


def describe(info, name):
    print(f"== {name}: {info['size']} bytes, {len(info['parts'])} parts")
    for e in info["parts"]:
        obj = e["object"]
        objs = ""
        if isinstance(obj, dict):
            objs = f" nodes {len(obj['nodes'])}, skin matrices {obj['mtx_pal']}"
        print(f"  type {e['group']} part {e['slot']} @{e['offset']:#x} {e['size']:>7} {'/'.join(e['chunks'][:6])}{objs}")
        if isinstance(obj, dict) and "--meshes" in sys.argv:
            for k, node, pal, mat, radius in obj["meshes"]:
                fl = obj["nodes"][node][0] if 0 <= node < len(obj["nodes"]) else 0
                print(f"      sub {k} node {node:3d} (flags {fl:08X}) palette {pal:3d} material {mat:3d} radius {radius:.3f}")
        if e["textures"]:
            print(f"      textures: {', '.join(e['textures'])}")


def compare(a, b):
    """Objects matched by (group type, part); node by node: links, palette slot, flags, rest pose."""
    ka = {(e["group"], e["slot"]): e["object"] for e in a["parts"] if isinstance(e["object"], dict)}
    kb = {(e["group"], e["slot"]): e["object"] for e in b["parts"] if isinstance(e["object"], dict)}
    print("== comparison (objects matched by group type and part)")
    for key in sorted(set(ka) & set(kb)):
        nx, ny = ka[key]["nodes"], kb[key]["nodes"]
        links = [k for k, (p, q) in enumerate(zip(nx, ny)) if p[2:5] != q[2:5]]
        pal = [k for k, (p, q) in enumerate(zip(nx, ny)) if p[1] != q[1]]
        flags = [k for k, (p, q) in enumerate(zip(nx, ny)) if p[0] != q[0]]
        moved = [k for k, (p, q) in enumerate(zip(nx, ny)) if max(abs(u - v) for u, v in zip(p[5], q[5])) > 1e-3]
        turned = [k for k, (p, q) in enumerate(zip(nx, ny)) if p[6] != q[6]]
        print(f"  type {key[0]} part {key[1]}: nodes {len(nx)} vs {len(ny)}, skin matrices "
              f"{ka[key]['mtx_pal']} vs {kb[key]['mtx_pal']}")
        print(f"    other links (parent/child/sibling): {links}")
        print(f"    other palette slot: {pal}")
        print(f"    other flags: {[(k, f'{nx[k][0]:08X}', f'{ny[k][0]:08X}') for k in flags]}")
        print(f"    other rest offset: {moved}")
        print(f"    other rest rotation: {turned}")


if __name__ == "__main__":
    files = [x for x in sys.argv[1:] if not x.startswith("--")]
    a = scan(files[0])
    describe(a, files[0])
    if len(files) > 1:
        b = scan(files[1])
        describe(b, files[1])
        compare(a, b)
