#!/usr/bin/env python3
"""Turn a Zero Gravity course into a Sonic Riders stage mod, from the player's own two discs.

    python tools/zg_build_track.py <Zero Gravity DATA folder> <Sonic Riders disc.iso> <mod folder> [--track 1] [--slot 1]

<Zero Gravity DATA folder>: what Dolphin's "Extract Entire Disc" (or DolphinTool extract) makes; only files/Image1.cvm
is read. Writes <mod folder>/mod.ini and files/<slot>, <slot>M, <slot>V: the stage files of Riders' track number
<slot> with the course, collision, rails, lines, sky and objects of the Zero Gravity course in them. Everything
written comes from the player's discs: it stays on their machine and never goes into this repository or a release.
Standard library only.

Both games keep a course the same way (docs/notes/zg-tracks.md): the map models and textures go over byte for byte;
collision, objects, rails and lines are rewritten in Riders' layout. Not carried over: walls to ride on (Riders has no
such surface: they are plain walls), springs, traffic, moving scenery and street furniture.
"""
import argparse
import math
import os
import struct
import sys
from concurrent.futures import ProcessPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from zg_build_characters import cvm_listing, riders_file, unpack  # noqa: E402

FIRST_CHUNK = 16          # group 0x64: two scenery slots shown everywhere from file 4, then one chunk per area box
ROAD, WALL, FALL, ROUGH, RAMP = 0, 1, 2, 3, 5
WALL_RIDE = 7             # Zero Gravity only
RAMP_KIND = 2             # what every working jump ramp of Riders' own tracks has
LIST_MAX = 30             # triangles in one collision list (Riders' own: at most 32)
LINE_HALF_WIDTH = 30.0
START_LINE = 0x802        # Zero Gravity's start line object
SPEED_PANEL = 200.0


# --------------------------------------------------------------------------------------------- archives
def zg_groups(d):
    """{group id: [files]} of an unpacked Zero Gravity 'pack'."""
    if d[:4] != b"pack":
        raise ValueError("not a Zero Gravity pack")
    n = struct.unpack_from(">H", d, 4)[0]
    counts = d[8:8 + n]
    p = (8 + 2 * n + 3) & ~3
    p += 2 * n
    ids = struct.unpack_from(">%dH" % n, d, p)
    p = (p + 2 * n + 3) & ~3
    offs = struct.unpack_from(">%dI" % sum(counts), d, p)
    ends = sorted(set(o for o in offs if o)) + [len(d)]
    nxt = {o: ends[i + 1] for i, o in enumerate(ends[:-1])}
    out, k = {}, 0
    for gid, c in zip(ids, counts):
        out[gid] = [d[o:nxt[o]] if o else b"" for o in offs[k:k + c]]
        k += c
    return out


def riders_groups(d):
    """[[group id, [files]]] of an unpacked Riders stage file."""
    n = struct.unpack_from(">I", d, 0)[0]
    counts = d[4:4 + n]
    p = ((4 + n + 3) & ~3) + 2 * n
    ids = struct.unpack_from(">%dH" % n, d, p)
    offs = struct.unpack_from(">%dI" % sum(counts), d, p + 2 * n)
    ends = sorted(set(o for o in offs if o)) + [len(d)]
    nxt = {o: ends[i + 1] for i, o in enumerate(ends[:-1])}
    out, k = [], 0
    for gid, c in zip(ids, counts):
        out.append([gid, [d[o:nxt[o]] if o else b"" for o in offs[k:k + c]]])
        k += c
    return out


def riders_archive(groups):
    n, first, firsts = len(groups), 0, []
    for _, files in groups:
        firsts.append(first)
        first += len(files)
    head = bytearray(struct.pack(">I", n) + bytes(len(f) for _, f in groups))
    head += bytes(-len(head) % 4)
    head += struct.pack(">%dH" % n, *firsts) + struct.pack(">%dH" % n, *[g for g, _ in groups])
    at = len(head)
    body, offs = head + bytes(4 * first), []
    for _, files in groups:
        for f in files:
            if not f:
                offs.append(0)
                continue
            body += bytes(-len(body) % 0x20)
            offs.append(len(body))
            body += f
    struct.pack_into(">%dI" % first, body, at, *offs)
    return bytes(body)


def compress(d):
    """Riders' 80000001 format (the reverse of unpack): window and longest copy 255 bytes."""
    n, i, seen, bits = len(d), 0, {}, []
    while i < n:
        best = off = 0
        key = d[i:i + 3]
        for p in seen.get(key, ())[::-1]:
            if i - p > 255:
                break
            ln, lim = 3, min(255, n - i)
            while ln < lim and d[p + ln] == d[i + ln]:
                ln += 1
            if ln > best:
                best, off = ln, i - p
                if ln == lim:
                    break
        if best >= 3:
            bits.append("1" + format(off << 8 | best, "016b"))
        else:
            best = 1
            bits.append(format(d[i], "09b"))
        for q in range(i, i + best):
            s = seen.setdefault(d[q:q + 3], [])
            s.append(q)
            if len(s) > 24:
                del s[:16]
        i += best
    s = "".join(bits)
    s += "0" * (-len(s) % 8)
    return struct.pack(">II", 0x80000001, n) + bytes(24) + int(s, 2).to_bytes(len(s) // 8, "big")


# --------------------------------------------------------------------------------------------- collision
def normal(t):
    a, b, c = t
    u, v = [b[i] - a[i] for i in range(3)], [c[i] - a[i] for i in range(3)]
    n = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
    ln = math.sqrt(sum(x * x for x in n))
    return tuple(x / ln for x in n) if ln > 1e-9 else None


def zg_collision(b):
    """[(surface type, flags, [triangles])]: header u32 areas, u32 meshes; a mesh is u32 vertices, indices, vertex
    count, triangle count, type << 16, flags; vertices are 4 floats, indices u16."""
    out = []
    for k in range(struct.unpack_from(">I", b, 4)[0]):
        vo, io, nv, nt, attr, flags = struct.unpack_from(">6I", b, 16 + 32 * k)
        vs = [struct.unpack_from(">3f", b, vo + 16 * i) for i in range(nv)]
        ix = struct.unpack_from(">%dH" % (3 * nt), b, io)
        out.append((attr >> 16, flags, [(vs[ix[3 * i]], vs[ix[3 * i + 1]], vs[ix[3 * i + 2]]) for i in range(nt)]))
    return out


def riders_surfaces(meshes):
    """{(type, kind): [triangles]} in Riders' surface types."""
    out = {}
    for typ, flags, tris in meshes:
        for t in tris:
            n = normal(t)
            if n is None:
                continue
            if typ == RAMP and flags >> 24 in (0, 4):
                key = (RAMP, RAMP_KIND)          # jump ramps; the other kinds lead onto the walls to ride on
            elif typ in (RAMP, WALL_RIDE):
                key = (ROAD, 0) if n[1] > 0.6 else (WALL, 0)
            elif typ in (ROAD, WALL, ROUGH):
                key = (typ, 0)
            else:
                key = (WALL, 0)
            out.setdefault(key, []).append(t)
    pts = [p for ts in out.values() for t in ts for p in t]
    lo, hi = [min(p[i] for p in pts) for i in range(3)], [max(p[i] for p in pts) for i in range(3)]
    y, step, fall = lo[1] - 25.0, 120.0, []      # Zero Gravity has no surface to fall onto: one below everything
    x = lo[0] - 600.0
    while x < hi[0] + 600.0:
        zz = lo[2] - 600.0
        while zz < hi[2] + 600.0:
            a, b, c, d = (x, y, zz), (x, y, zz + step), (x + step, y, zz + step), (x + step, y, zz)
            fall += [(a, b, c), (a, c, d)]
            zz += step
        x += step
    out[(FALL, 0)] = fall
    return out


def write_collision(surfaces, cell=120.0, most=240):
    meshes = []
    for (typ, kind), tris in sorted(surfaces.items()):
        cells = {}
        for t in tris:
            c = tuple(int(sum(p[i] for p in t) / 3 // cell) for i in (0, 1, 2))
            cells.setdefault(c, []).append(t)
        for _, ts in sorted(cells.items()):
            meshes += [(typ, kind, ts[i:i + most]) for i in range(0, len(ts), most)]
    head = bytearray(struct.pack(">4H", 0x0101, 1, len(meshes), 0) + bytes(0x30 * len(meshes)))
    lists, tables = bytearray(), []
    for _, _, ts in meshes:
        tables.append(len(head) + len(lists))
        for i in range(0, len(ts), LIST_MAX):
            lists += struct.pack(">HH", 0, min(LIST_MAX, len(ts) - i))
    start = len(head) + len(lists)
    lists += bytes(-start % 0x20)
    start = len(head) + len(lists)
    body = bytearray()
    for k, (typ, kind, ts) in enumerate(meshes):
        pts = [p for t in ts for p in t]
        c = [(min(p[i] for p in pts) + max(p[i] for p in pts)) / 2 for i in range(3)]
        r2 = max(sum((p[i] - c[i]) ** 2 for i in range(3)) for p in pts)
        vo = start + len(body)
        for p in pts:
            body += struct.pack(">3f", *p)
        no = start + len(body)
        for t in ts:
            body += struct.pack(">3f", *normal(t))
        struct.pack_into(">4f5I2B", head, 8 + 0x30 * k, *c, r2, tables[k], typ << 16, 0, vo, no,
                         -(-len(ts) // LIST_MAX), kind)
    out = bytes(head + lists + body)
    return out + bytes(-len(out) % 0x20), len(meshes)


# --------------------------------------------------------------------------------------------- lines and rails
def zg_line(b):
    """points, [(from, to, flags, length, distance)] of a 'WI' course line (Riders' layout, 0x40-byte segments)."""
    po, so, eo = struct.unpack_from(">3I", b, 8)
    npts, nseg = struct.unpack_from(">H", b, 0x1E)[0], struct.unpack_from(">H", b, 0x22)[0]
    size = (eo - so) // nseg
    pts = [struct.unpack_from(">3f", b, po + 12 * i) for i in range(npts)]
    segs = [struct.unpack_from(">HHI3f", b, so + size * i) for i in range(nseg)]
    return pts, [(a, c, fl, ln, dist) for a, c, fl, _w, ln, dist in segs]


def riders_line(pts, segs, branches=True):
    """Riders' course line: the closed main line from point 0, then every branch as a line of its own."""
    main, at = [], 0
    by = {}
    for s in segs:
        by.setdefault(s[0], []).append(s)
    while True:
        main.append(min(by[at], key=lambda s: s[2] & 0xFFFFFFFE))
        at = main[-1][1]
        if at == 0:
            break
        if len(main) > len(segs):
            raise ValueError("the main line is not closed")
    lines = [main]
    left = [s for s in segs if s not in main]
    order = {s[0]: i for i, s in enumerate(main)}
    ends = set(order)
    while branches and left:
        s = next((s for s in left if s[0] in ends), left[0])
        line = [s]
        left.remove(s)
        while line[-1][1] not in ends:
            n = next((q for q in left if q[0] == line[-1][1]), None)
            if n is None:
                break
            line.append(n)
            left.remove(n)
        # a branch that comes back past the start line would hide the crossing from the lap counter: riders there
        # follow the main line above them instead
        if order.get(line[0][0], 0) <= order.get(line[-1][1], 0):
            lines.append(line)
    used = sorted({p for ln in lines for s in ln for p in s[:2]})
    new = {p: i for i, p in enumerate(used)}
    dist, total = {0: 0.0}, 0.0
    param = {}
    for i, s in enumerate(main):
        param[s[0]], dist[s[0]] = 10.0 * i, total
        total += math.dist(pts[s[0]], pts[s[1]])
    recs = []
    for li, line in enumerate(lines):
        last = line[-1][1]
        p0 = param.get(line[0][0], 0.0)
        p1 = param.get(last, p0 + 10.0 * len(line)) or 10.0 * len(main)
        for i, s in enumerate(line):
            par = 10.0 * i if li == 0 else p0 + (p1 - p0) * i / len(line)
            d = dist[s[0]] if li == 0 else s[4]
            recs.append(struct.pack(">HHI8fI4B", new[s[0]], new[s[1]], 0x80 if li == 0 else 0x40000,
                                    LINE_HALF_WIDTH if li == 0 else 15.0, 0, 0, 0, 0, par,
                                    math.dist(pts[s[0]], pts[s[1]]), d, li << 16 | i, 100, 100, 0x3F, 0))
    po = 0x30
    so = (po + 12 * len(used) + 15) & ~15
    eo = so + 0x30 * len(recs)
    out = bytearray(struct.pack(">HHIIIIffHHHHH", 0x4743, 0, 0xBF, po, so, eo, 10.0 * (len(main) - 1), total,
                                0, len(used), 0, len(recs), len(lines)))
    out += bytes(0x30 - len(out))
    for p in used:
        out += struct.pack(">3f", *pts[p])
    out += bytes(so - len(out)) + b"".join(recs)
    ending = sorted((struct.unpack_from(">H", r, 2)[0], k) for k, r in enumerate(recs))
    out += struct.pack(">I", next(k for p, k in ending if p == 0))
    for p, k in ending:
        if p:
            out += struct.pack(">HH", p, k)
    out += bytes(4)
    return bytes(out) + bytes(-len(out) % 0x20), total, len(lines)


def riders_paths(b, drop=0.0):
    """A path file: the same layout in both games, another tag; Riders keeps only the grind speed in the tail."""
    out = bytearray(b)
    out[0:8] = b"\x01\x02GC\0\0\0\0"
    n = struct.unpack_from(">I", out, 8)[0]
    for o in struct.unpack_from(">%dI" % n, out, 12):
        out[o + 0x22:o + 0x30] = bytes(14)
        if drop:
            so, po = struct.unpack_from(">2I", out, o)
            c = struct.unpack_from(">H", out, o + 0x1C)[0]
            at = [so + 28 * i + k for i in range(c - 1) for k in (4, 16)] + [po + 12 * i + 4 for i in range(c)]
            for q in at + [o + 0x10]:
                struct.pack_into(">f", out, q, struct.unpack_from(">f", out, q)[0] - drop)
    return bytes(out)


# --------------------------------------------------------------------------------------------- areas and objects
def boxes(b, group_always=()):
    """Area boxes: the same record in both games; Zero Gravity's lower-case letters are the lower storey."""
    n = b[1]
    return [(b[8 + 28 * i:20 + 28 * i], chr(b[20 + 28 * i])) for i in range(n)]


def riders_boxes(bs, letters):
    used = [letters[c] for _, c in bs]
    out = bytes([0x80, len(bs), ord(min(used)), ord(max(used)), 0, 0, 0, 0])
    for (box, _), ch in zip(bs, used):
        out += box + bytes([ord(ch), 0xFF]) + bytes(14)
    return out + bytes(-len(out) % 0x20)


def zg_objects(b):
    n = struct.unpack_from(">H", b, 2)[0]
    for i in range(n):
        o = 8 + 52 * i
        typ, _, letter, _, _, variant = struct.unpack_from(">HBBHHI", b, o)
        f = struct.unpack_from(">10f", b, o + 12)
        yield typ, chr(letter), variant, f[:3], f[3:6], f[6:]


def riders_objects(base, objects):
    """Riders' object file: its own start slots and start gate moved to the new start line, its light, then the new
    course's rings, item boxes, dash panels and dash rings."""
    n = struct.unpack_from(">H", base, 2)[0]
    old = [(base[8 + 48 * i:56 + 48 * i], base[8 + 48 * n + 2 * i:10 + 48 * n + 2 * i]) for i in range(n)]
    gate = next(struct.unpack_from(">3f", e, 12) for e, _ in old if e[:2] == b"\x07\xD0")
    line = next(pos for t, _, _, pos, _, _ in objects if t == START_LINE)
    out, count = [], {}
    for e, tail in old:
        t = struct.unpack_from(">H", e)[0]
        if t in (0, 0x7D0):
            p = struct.unpack_from(">3f", e, 12)
            e = e[:12] + struct.pack(">3f", *[p[i] - gate[i] + line[i] for i in range(3)]) + e[24:]
            out.append((e, tail))
        elif t == 0x3EB:
            out.append((e, tail))
    for t, letter, _, pos, rot, par in objects:
        if t == 0x7D0:
            new = (0x834, 0x1FCF, 0, rot, (-1.0, 0.0, 0.0))
        elif t == 0x7DA:
            new = (0x7DA, 0x0F, 11, rot, (0.1, 0.0, 0.0))
        elif t == 0x7E4 and abs(rot[0]) < 45:    # the steeper ones sit on walls to ride on
            new = (0x83E, 0x807, 0, rot, (SPEED_PANEL, 0.0, 0.0))
        elif t == 0x7F8:
            new = (0x848, 0x8F, 0, rot, (par[1], 1.0, 0.0))
        else:
            continue
        nt, flags, variant, rot, par = new
        letter = letter.upper()
        out.append((struct.pack(">HBBHHI", nt, 4, ord(letter), 0, flags, variant)
                    + struct.pack(">9f", *pos, *rot, *par), b"\0\4"))
        count[nt] = count.get(nt, 0) + 1
    b = struct.pack(">HHI", 0x8000, len(out), 46 * len(out) + 8)
    b += b"".join(e for e, _ in out) + b"".join(t for _, t in out)
    return b + bytes(-len(b) % 0x20), count


# --------------------------------------------------------------------------------------------- the stage file
def slots(files):
    """[(model, motion, material motion)] of a run of map files."""
    out = [tuple(files[i:i + 3]) for i in range(0, len(files), 3)]
    return [s for s in out if s[0]]


def build(args):
    zg_raw, base_raw, name = args
    zg, base = zg_groups(unpack(zg_raw)), riders_groups(unpack(base_raw))
    mapf = zg[0x64]
    area = boxes(mapf[2])
    chunks = slots(mapf[FIRST_CHUNK:])
    if len(chunks) != len(area):
        raise ValueError("%d map chunks but %d area boxes" % (len(chunks), len(area)))
    # Riders draws chunk 'A' + i with the areas before and after it; a lower storey (lower-case letter) would push the
    # next area out of that window, so it is drawn everywhere with the scenery and shares its storey's letter
    always, by_area, letters = slots(mapf[4:FIRST_CHUNK]), [], {}
    for (_, ch), slot in zip(area, chunks):
        letters[ch] = ch.upper()
        (always if ch.islower() else by_area).append(slot)
    main_boxes = riders_boxes(area, letters)
    coll, nmesh = write_collision(riders_surfaces(zg_collision(mapf[0])))
    pts, segs = zg_line(zg[0x457][0])
    course, length, nlines = riders_line(pts, segs)
    ai = riders_line(pts, segs, branches=False)[0]
    rails = riders_paths(zg[0x44E][0])
    parked = riders_paths(zg[0x44E][0], drop=3000.0)      # path groups must not be empty
    obj_boxes = boxes(zg[0x442][0])
    objects = list(zg_objects(zg[0x3E8][0]))
    split = any(g == 0xA2 for g, _ in base)               # split-screen files keep the map in 0xA0-0xA2
    g_always, g_second, g_map = (0xA0, 0xA1, 0xA2) if split else (0xA5, 0xA6, 0xA7)
    out, count = [], None
    for gid, files in base:
        if gid == g_second:
            continue
        if gid == g_always:
            files = [f for s in always for f in s]
        elif gid == g_map:
            files = [f for s in by_area for f in s] + [mapf[3]]
        elif gid in (0x78, 0x79):
            files = [main_boxes for _ in files]
        elif gid in (0x12D, 0x132):
            files = [riders_boxes(obj_boxes, {c: c.upper() for _, c in obj_boxes})]
        elif gid == 0x71:
            far = write_collision({(ROAD, 0): [((0.0, -9000.0, 0.0), (0.0, -9000.0, 1.0), (1.0, -9000.0, 0.0))]})[0]
            files = [coll] + [far for _ in files[1:]]
        elif gid == 0x72:
            files = [write_collision({(ROAD, 0): [((0.0, -9000.0, 0.0), (0.0, -9000.0, 1.0), (1.0, -9000.0, 0.0))]})[0]
                     for _ in files]
        elif gid == 0xCA:
            files = [rails]
        elif gid in (0xC8, 0xC9, 0xCB, 0xCC):
            files = [parked]
        elif gid == 0xD2:
            files = [course]
        elif gid == 0xDC:
            files = [ai]
        elif gid == 0x82:
            files = list(zg[0xC8][:2])
        elif gid == 0x131:
            made, count = riders_objects(files[0], objects)
            files = [made] + files[1:]
        out.append([gid, files])
    raw = riders_archive(out)
    note = "%s: %d map chunks + %d always, %d collision meshes, lap %.0f, %d lines, objects %s, %d bytes unpacked" % (
        name, len(by_area), len(always), nmesh, length, nlines,
        " ".join("%X:%d" % kv for kv in sorted(count.items())), len(raw))
    packed = compress(raw)
    if unpack(packed) != raw:
        raise ValueError("compression check failed")
    return name, packed, note


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("zg_data")
    ap.add_argument("riders_iso")
    ap.add_argument("out")
    ap.add_argument("--track", type=int, default=1, help="Zero Gravity course number (default 1)")
    ap.add_argument("--slot", type=int, default=1, help="Riders track it replaces (default 1)")
    ap.add_argument("--name", default="")
    a = ap.parse_args()
    cvm = os.path.join(a.zg_data, "files", "Image1.cvm")
    off, size = cvm_listing(cvm)["%02d_1V.P" % a.track]
    with open(cvm, "rb") as f:
        f.seek(off)
        zg_raw = f.read(size)
    jobs = [(zg_raw, riders_file(a.riders_iso, "%d%s" % (a.slot, s)), "%d%s" % (a.slot, s)) for s in ("", "M", "V")]
    os.makedirs(os.path.join(a.out, "files"), exist_ok=True)
    with ProcessPoolExecutor(3) as ex:
        for name, packed, note in ex.map(build, jobs):
            with open(os.path.join(a.out, "files", name), "wb") as f:
                f.write(packed)
            print(note, "(%d packed)" % len(packed))
    with open(os.path.join(a.out, "mod.ini"), "w", encoding="utf-8", newline="\n") as f:
        f.write("[mod]\nname = %s\ntype = stages\ngame = GXEE8P\n" % (a.name or "Zero Gravity course %d" % a.track))


if __name__ == "__main__":
    main()
