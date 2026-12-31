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
import heapq
import math
import os
import struct
import sys
from concurrent.futures import ProcessPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from zg_build_characters import cvm_listing, riders_file, unpack  # noqa: E402
import zg_motion as motion
import zg_scenery as scenery  # noqa: E402

FIRST_CHUNK = 16          # group 0x64: two scenery slots shown everywhere from file 4, then one chunk per area box
ROAD, WALL, FALL, ROUGH, RAMP = 0, 1, 2, 3, 5
WALL_RIDE = 7             # Zero Gravity only
TURNED = 0xB              # Zero Gravity only: the road where gravity is turned
TUBE = 0xF                # Zero Gravity only: the inside of a tube
TURN = "turned", 0        # surfaces of turned gravity, kept apart until the course's gaps are known
PIPE = 8                  # half-pipe: Riders' type; Zero Gravity's is a ramp of kind 3 with the number of its path
RAMP_KIND = 2             # what every working jump ramp of Riders' own tracks has
LIST_MAX = 30             # triangles in one collision list (Riders' own: at most 32)
LINE_HALF_WIDTH = 30.0
START_LINE = 0x802        # Zero Gravity's start line object
SPEED_PANEL = 1000.0     # the game (gravity.c gravity_panel) knows by it: his own top speed and this much over 1000 more
# Riders' things that look as Zero Gravity's own do: group of its model -> group of theirs (the same files in the same order)
LOOKS = {0x7D0: 0x802, 0x83E: 0x7E4, 0x848: 0x7F8}     # not the ring: the game crashes with it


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


def is_trigger(typ, tris):
    """An invisible zone, not a surface: Zero Gravity's types from 10 up are used both for closed boxes and tubes that
    switch something on, and for real floors. A zone's faces look every way; a floor's look up."""
    if typ < 10:
        return False
    ns = [n for n in map(normal, tris) if n]
    return not ns or sum(n[1] for n in ns) / len(ns) < 0.5


def downhill(tris, pts, segs):
    """A jump ramp that slopes down the way the course goes: Riders throws a racer up the slope, so backwards."""
    ns = [n for n in map(normal, tris) if n]
    up = [-sum(n[k] for n in ns) for k in (0, 2)]
    if not ns or math.hypot(*up) < 0.05 * len(ns):
        return False
    c = [sum(p[k] for t in tris for p in t) / (3 * len(tris)) for k in range(3)]

    def far(s):
        a, b = pts[s[0]], pts[s[1]]
        ab = [b[k] - a[k] for k in range(3)]
        f = min(1.0, max(0.0, sum((c[k] - a[k]) * ab[k] for k in range(3)) / (sum(v * v for v in ab) or 1.0)))
        return math.dist(c, [a[k] + ab[k] * f for k in range(3)])
    s = min(segs, key=far)
    way = [pts[s[1]][k] - pts[s[0]][k] for k in (0, 2)]
    if math.hypot(*way) < 0.7 * math.dist(pts[s[0]], pts[s[1]]):
        return False                             # a shaft: which way it goes says little
    return far(s) < 40 and up[0] * way[0] + up[1] * way[1] < -0.5 * math.hypot(*up) * math.hypot(*way)


def in_the_line(t, line):
    """A steep "you fell" face across the course itself: the edge a jump lands on, which caught racers who had made it."""
    n = normal(t)
    if n is None or abs(n[1]) > 0.5:
        return False
    pts, segs = line
    lo, hi = [min(p[k] for p in t) - 8 for k in range(3)], [max(p[k] for p in t) + 8 for k in range(3)]
    for s in segs:
        a, b = pts[s[0]], pts[s[1]]
        da, db = (sum((q[k] - t[0][k]) * n[k] for k in range(3)) for q in (a, b))
        if da * db < 0:
            f = da / (da - db)
            if all(lo[k] <= a[k] + (b[k] - a[k]) * f <= hi[k] for k in range(3)):
                return True
    return False


def riders_surfaces(meshes, line=None, starts=(), rising=(), pipes=()):
    """{(type, kind): [triangles]} in Riders' surface types. line: (points, segments) of the course; starts: the places
    of the start grid; rising: places of the ramps that are only there at times (each a kind of its own);
    pipes: the half-pipes' paths that work in Riders."""
    out = {}
    for typ, flags, tris in meshes:
        typ &= 0xFF                              # the high byte marks sections (ice, spray...): not carried over
        if typ == TURNED:                        # road on walls and ceilings; under the start grid it must hold
            out.setdefault((ROAD, 0), []).extend(t for t in tris if (normal(t) or (0, 0))[1] > 0.6
                                                 and any(math.dist(p, q) < 60 for p in t for q in starts))
        if typ in (WALL_RIDE, TURNED, TUBE) or typ == RAMP and flags >> 24 == 3 and flags >> 8 & 0xFF not in pipes:
            zone = is_trigger(typ, tris)         # to drive on, whichever way it looks (gravity_wall.c); what is no floor counts
            for t in tris:                       # as no ground for the course line and the computer racers
                n = normal(t)
                if n:
                    out.setdefault(TURN if zone or n[1] <= 0.6 else (ROAD, 0), []).append(t)
            continue
        if is_trigger(typ, tris):
            continue
        if typ == RAMP and line and flags >> 24 in (0, 1, 4) and downhill(tris, *line):
            typ = ROAD
        for t in tris:
            n = normal(t)
            if n is None or typ == FALL and line and in_the_line(t, line):
                continue
            if typ == RAMP and flags >> 24 in (0, 1, 4):
                c = [sum(p[i] for q in tris for p in q) / (3 * len(tris)) for i in range(3)]
                own = [i for i, at in enumerate(rising) if at and flags >> 24 == 4 and math.dist(c, at) < 25]
                key = (RAMP, RAMP_KIND | (own[0] + 1 << 8 if own else 0))      # jump ramps; the other kinds lead onto the walls to ride on
            elif typ == RAMP and flags >> 24 == 3 and flags >> 8 & 0xFF in pipes:
                key = (PIPE, RAMP_KIND)
            elif typ in (ROAD, WALL, ROUGH):
                key = (typ, 0)
            elif typ == FALL:
                key = (FALL, 0)
            else:
                key = (ROAD, 0) if n[1] > 0.6 else (WALL, 0)
            out.setdefault(key, []).append(t)
    # a Zero Gravity jump follows a fixed path, Riders' rises higher: undersides close above a ramp would stop it
    ramps = [[sum(p[i] for p in t) / 3 for i in range(3)] for t in out.get((RAMP, RAMP_KIND), ())]

    def in_the_way(t):
        c = [sum(p[i] for p in t) / 3 for i in range(3)]
        return normal(t)[1] < -0.2 and any(math.hypot(c[0] - r[0], c[2] - r[2]) < 45 and 0 < c[1] - r[1] < 45
                                           for r in ramps)
    if (WALL, 0) in out:
        out[(WALL, 0)] = [t for t in out[(WALL, 0)] if not in_the_way(t)]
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
    out.setdefault((FALL, 0), []).extend(fall)
    return out


class Ground:
    """The heights of everything to ride on at a place."""

    def __init__(self, surfaces, cell=40):
        self.cell, self.cells = cell, {}
        for (typ, _), tris in surfaces.items():
            for t in tris if typ in (ROAD, ROUGH, RAMP, PIPE) else ():
                n = normal(t)
                if n and n[1] > 0.3:
                    xs, zs = [p[0] for p in t], [p[2] for p in t]
                    for cx in range(int(min(xs) // cell), int(max(xs) // cell) + 1):
                        for cz in range(int(min(zs) // cell), int(max(zs) // cell) + 1):
                            self.cells.setdefault((cx, cz), []).append((t, n))

    def heights(self, x, z):
        out = []
        for t, n in self.cells.get((int(x // self.cell), int(z // self.cell)), ()):
            (x0, y0, z0), (x1, _, z1), (x2, _, z2) = t
            e = ((x1 - x0) * (z - z0) - (z1 - z0) * (x - x0), (x2 - x1) * (z - z1) - (z2 - z1) * (x - x1),
                 (x0 - x2) * (z - z2) - (z0 - z2) * (x - x2))
            if min(e) >= -1e-3 or max(e) <= 1e-3:
                out.append(y0 - (n[0] * (x - x0) + n[2] * (z - z0)) / n[1])
        return out


def ground_gaps(ground, pts, main, step=5.0, above=12.0, below=40.0):
    """[(distance, length)] of the places along the lap with no ground to ride on (jumps, or something missing)."""
    out, at, gap = [], 0.0, None
    for s in main:
        a, b = pts[s[0]], pts[s[1]]
        ln = math.dist(a, b)
        k = 0.0
        while k < ln:
            x, y, z = (a[i] + (b[i] - a[i]) * k / ln for i in range(3))
            if any(y - below <= h <= y + above for h in ground.heights(x, z)):
                if gap is not None and at + k - gap > 10:
                    out.append((round(gap), round(at + k - gap)))
                gap = None
            elif gap is None:
                gap = at + k
            k += step
        at += ln
    if gap is not None:
        out.append((round(gap), round(at - gap)))
    return out


def steep_climbs(pts, main, rise=0.75, least=100.0):
    """[(distance, length)] of the places where the lap climbs so steeply that a racer of Riders would come to a stop."""
    out, at = [], 0.0
    for s in main:
        a, b = pts[s[0]], pts[s[1]]
        ln, run = math.dist(a, b), math.hypot(b[0] - a[0], b[2] - a[2])
        if b[1] - a[1] > rise * run and ln > 8:
            if out and at - sum(out[-1]) < 1:
                out[-1] = (out[-1][0], at + ln - out[-1][0])
            else:
                out.append((at, ln))
        at += ln
    return [(d, ln) for d, ln in out if ln >= least]


def between_storeys(ground, pts):
    """The points for the computer racers' line: where a second road runs below the main one, half way between them.
    They steer for the points, and one far overhead makes a racer on the lower road circle under it."""
    out = []
    for x, y, z in pts:
        hs = [h for h in ground.heights(x, z) if y - 45 < h < y + 4]
        out.append((x, (max(hs) + min(hs)) / 2 + 1, z) if hs and max(hs) - min(hs) > 12 else (x, y, z))
    return out


def wide_corners(ground, pts, main, reach=45.0, most=11.0):
    """The computer racers aim ahead along their line and so cut a corner: where the lap turns sharply within a short
    way, the points around it go outward as far as there is road."""
    out, ids = list(pts), [m[0] for m in main]
    n = len(ids)

    def flat(a, b):
        d = (b[0] - a[0], b[2] - a[2])
        ln = math.hypot(*d) or 1.0
        return d[0] / ln, d[1] / ln
    for i in range(n):
        p = pts[ids[i]]
        before, after = pts[ids[i - 1]], pts[ids[(i + 1) % n]]
        u, v = flat(before, p), flat(p, after)
        if u[0] * v[0] + u[1] * v[1] > 0.5:          # less than 60 degrees
            continue
        away = unit((u[0] - v[0], 0.0, u[1] - v[1]))
        for k in range(-3, 4):
            j = ids[(i + k) % n]
            q = out[j]
            far = math.dist(pts[j], p)
            if far > reach:
                continue
            side = away if k == 0 else (lambda t: tuple(w * (1 if sum(a * b for a, b in zip((w0, 0, w1), away)) > 0 else -1)
                                                        for w0, w1 in [(-t[1], t[0])] for w in (w0, 0.0, w1)))(u if k < 0 else v)
            for d in (most, most * 0.7, most * 0.4):
                r = tuple(q[a] + side[a] * d * (1 - 0.5 * far / reach) for a in range(3))
                edge = tuple(q[a] + side[a] * (d + 9) for a in range(3))
                if all(any(abs(y - q[1]) < 8 for y in ground.heights(t[0], t[2])) for t in (r, edge)):
                    out[j] = r
                    break
    return out


def finer_corners(pts, segs, main, reach=70.0, step=12.0):
    """(points, segments) with more points where the lap turns sharply: the computer racers aim points ahead, and with
    long steps that is far behind the corner."""
    pts, segs, n = list(pts), list(segs), len(main)
    sharp = []
    for i, s in enumerate(main):
        a, b, c = pts[s[0]], pts[s[1]], pts[main[(i + 1) % n][1]]
        u, v = unit((b[0] - a[0], 0.0, b[2] - a[2])), unit((c[0] - b[0], 0.0, c[2] - b[2]))
        if u[0] * v[0] + u[2] * v[2] < 0.6:
            sharp.append(b)
    for s in main:
        a, b = pts[s[0]], pts[s[1]]
        k = round(math.dist(a, b) / step)
        if k < 2 or s[2] & 1 or not any(min(math.dist(a, q), math.dist(b, q)) < reach for q in sharp):
            continue
        at = segs.index(s)
        ids = [s[0]] + list(range(len(pts), len(pts) + k - 1)) + [s[1]]
        pts += [tuple(a[j] + (b[j] - a[j]) * i / k for j in range(3)) for i in range(1, k)]
        segs[at:at + 1] = [(p, q, s[2], s[3] / k, s[4] + s[3] * i / k) for i, (p, q) in enumerate(zip(ids, ids[1:]))]
    return pts, segs


def keep_off_holes(ground, pts, segs, main, step=12.0, ahead=60.0, out=(9.0, 6.0)):
    """(points, segments): where the lap bends round a place without ground, the computer racers' points move away from it.
    They aim ahead along their line, cut the bend and fell in."""
    pts, segs, total = list(pts), list(segs), distances(pts, main)

    def way(d):
        a, b = along(pts, main, max(0.0, d - 6)), along(pts, main, min(total[-1] - 1, d + 6))
        return unit((b[0] - a[0], 0.0, b[2] - a[2]))

    def road(x, y, z):
        return any(-12 < h - y < 8 for h in ground.heights(x, z))
    old, at = list(pts), 0.0
    for s, end in zip(main, total):
        a, b, d0, at = old[s[0]], old[s[1]], at, end
        k = max(1, round(math.dist(a, b) / step))
        new, moved = [], False
        for i in range(1, k + 1):
            p, d = tuple(a[j] + (b[j] - a[j]) * i / k for j in range(3)), d0 + (end - d0) * i / k
            if 80 < d < total[-1] - 80 and not s[2] & 1:
                u, v = way(d), way(min(d + ahead, total[-1] - 10))
                turn = u[0] * v[2] - u[2] * v[0]                     # the side it bends to
                if abs(turn) > 0.35 and u[0] * v[0] + u[2] * v[2] > -0.3:
                    side = (-u[2], u[0]) if turn > 0 else (u[2], -u[0])
                    if not all(road(p[0] + side[0] * q, p[1], p[2] + side[1] * q) for q in (6, 12)):
                        for far in out:
                            if all(road(p[0] - side[0] * q, p[1], p[2] - side[1] * q) for q in (far / 2, far, far + 4)):
                                p, moved = (p[0] - side[0] * far, p[1], p[2] - side[1] * far), True
                                break
            new.append(p)
        if not moved or s[2] & 1:
            continue
        ids = [s[0]] + list(range(len(pts), len(pts) + k - 1)) + [s[1]]
        pts += new[:-1]
        pts[s[1]] = new[-1]
        w = segs.index(s)
        segs[w:w + 1] = [(p, q, s[2], s[3] / k, s[4] + s[3] * i / k) for i, (p, q) in enumerate(zip(ids, ids[1:]))]
    return pts, segs


def ramp_normal(t, pts, segs, ways=None):
    """The game throws a racer up a jump ramp's slope, by its normal. Where a ramp is flat or lies in a banked road that is
    not the way the course goes: the normal then leans back along the course instead."""
    n = normal(t)
    if ways and t in ways:                       # the stage's own way up this ramp
        way = ways[t]
        lean = max(math.hypot(n[0], n[2]), 0.1)
        return -way[0] * lean, math.sqrt(1.0 - lean * lean), -way[1] * lean
    c = [sum(p[k] for p in t) / 3 for k in range(3)]

    def far(s):
        a, b = pts[s[0]], pts[s[1]]
        ab = [b[k] - a[k] for k in range(3)]
        f = min(1.0, max(0.0, sum((c[k] - a[k]) * ab[k] for k in range(3)) / (sum(v * v for v in ab) or 1.0)))
        return math.dist(c, [a[k] + ab[k] * f for k in range(3)])
    s = min(segs, key=far)
    way = [pts[s[1]][k] - pts[s[0]][k] for k in (0, 2)]
    ln, lean = math.hypot(*way), math.hypot(n[0], n[2])
    if n[1] < 0.5 or far(s) > 40 or ln < 0.7 * math.dist(pts[s[0]], pts[s[1]]):
        return n
    if lean > 0.05 and -(n[0] * way[0] + n[2] * way[1]) > 0.97 * lean * ln:
        return n
    lean = max(lean, 0.1)
    up = math.sqrt(1.0 - lean * lean)
    return -way[0] / ln * lean, up, -way[1] / ln * lean


def ramp_ways(zg):
    """{triangle: (x, z)}: which way each jump ramp throws. A ramp mesh's flags name the short path up it (group 0x451)."""
    climbs = path_points(riders_paths(zg[0x451][0])) if zg.get(0x451) and zg[0x451][0] else []
    out = {}
    for typ, flags, tris in zg_collision(zg[0x64][0]):
        number = flags >> 16 & 0xFF
        if typ & 0xFF == RAMP and flags >> 24 in (0, 1, 4) and number < len(climbs):
            ps = climbs[number][0]
            way = [ps[-1][k] - ps[0][k] for k in (0, 2)]
            c = [sum(p[k] for t in tris for p in t) / (3 * len(tris)) for k in range(3)]
            if math.hypot(*way) > 2 and min(math.dist(c, p) for p in ps) < 40:
                out.update({t: tuple(v / math.hypot(*way) for v in way) for t in tris})
    return out


def write_collision(surfaces, cell=120.0, most=240, line=None):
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
            body += struct.pack(">3f", *(ramp_normal(t, *line) if line and typ == RAMP else normal(t)))
        struct.pack_into(">4f5I2B", head, 8 + 0x30 * k, *c, r2, tables[k], typ << 16, 0, vo, no,
                         -(-len(ts) // LIST_MAX), kind & 0xFF)
    out = bytes(head + lists + body)
    where = {}
    for k, (_, kind, _t) in enumerate(meshes):
        if kind > 0xFF:
            where.setdefault((kind >> 8) - 1, []).append(8 + 0x30 * k + 0x14)
    return out + bytes(-len(out) % 0x20), len(meshes), where


# --------------------------------------------------------------------------------------------- lines and rails
def zg_line(b):
    """points, [(from, to, flags, length, distance)] of a 'WI' course line (Riders' layout, 0x40-byte segments)."""
    po, so, eo = struct.unpack_from(">3I", b, 8)
    npts, nseg = struct.unpack_from(">H", b, 0x1E)[0], struct.unpack_from(">H", b, 0x22)[0]
    size = (eo - so) // nseg
    pts = [struct.unpack_from(">3f", b, po + 12 * i) for i in range(npts)]
    segs = [struct.unpack_from(">HHI3f", b, so + size * i) for i in range(nseg)]
    return pts, [(a, c, fl, ln, dist) for a, c, fl, _w, ln, dist in segs]


def lap(pts, segs):
    """The main lap as segments, from the start line round to it: the shortest way back that keeps off the branches
    (their number is in the segment flags' bits 16-20 and 23)."""
    start = next(s for s in segs if s[2] & 1 and abs(s[4]) < 1)
    by = {}
    for s in segs:
        by.setdefault(s[0], []).append(s)
    cost, came, todo = {start[1]: 0.0}, {}, [(0.0, start[1])]
    while todo:
        c, at = heapq.heappop(todo)
        if at == start[0]:
            break
        if c > cost[at]:
            continue
        for s in by.get(at, ()):
            d = c + math.dist(pts[s[0]], pts[s[1]]) * (20.0 if s[2] & 0x9F0000 else 1.0)
            if d < cost.get(s[1], 1e30):
                cost[s[1]], came[s[1]] = d, s
                heapq.heappush(todo, (d, s[1]))
    if start[0] not in came:
        raise ValueError("the main line is not closed")
    way, at = [], start[0]
    while at != start[1]:
        way.append(came[at])
        at = came[at][0]
    return [start] + way[::-1]


def riders_line(pts, segs, branches=True):
    """Riders' course line: the closed main line from point 0, then every branch as a line of its own."""
    main = lap(pts, segs)
    lines = [main]
    left = [s for s in segs if s not in main]
    first = main[0][0]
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
        if line[0][0] in order and line[-1][1] in order and order[line[0][0]] <= (order[line[-1][1]] or len(main)):
            lines.append(line)
    used = [s[0] for s in main]                  # point 0 must be the start line
    used += sorted({p for ln in lines for s in ln for p in s[:2]} - set(used))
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
        p1 = 10.0 * len(main) if last == first else param.get(last, p0 + 10.0 * len(line))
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


def path_points(b):
    """[(points, up vectors)] of a path file."""
    out = []
    for o in struct.unpack_from(">%dI" % struct.unpack_from(">I", b, 8)[0], b, 12):
        po, uo = struct.unpack_from(">2I", b, o + 4)
        n = struct.unpack_from(">H", b, o + 0x1C)[0]
        out.append(([struct.unpack_from(">3f", b, po + 12 * i) for i in range(n)],
                    [struct.unpack_from(">3f", b, uo + 12 * i) for i in range(n)]))
    return out


def along(pts, main, d):
    """The place at distance d of the lap."""
    for s in main:
        ln = math.dist(pts[s[0]], pts[s[1]])
        if d <= ln:
            return tuple(pts[s[0]][i] + (pts[s[1]][i] - pts[s[0]][i]) * d / ln for i in range(3))
        d -= ln
    return pts[main[-1][1]]


def unit(v):
    ln = math.sqrt(sum(x * x for x in v)) or 1.0
    return tuple(x / ln for x in v)


def smooth(ps, step):
    """A curve through the points (Catmull-Rom), a point about every `step`."""
    q = [ps[0]] + list(ps) + [ps[-1]]
    out = []
    for a, b, c, d in zip(q, q[1:], q[2:], q[3:]):
        n = max(1, round(math.dist(b, c) / step))
        for i in range(n):
            t = i / n
            out.append(tuple(0.5 * (2 * b[k] + (c[k] - a[k]) * t + (2 * a[k] - 5 * b[k] + 4 * c[k] - d[k]) * t * t
                                    + (3 * b[k] - a[k] - 3 * c[k] + d[k]) * t ** 3) for k in range(3)))
    return out + [ps[-1]]


class Sheets:
    """Everything to drive on, whichever way it looks: what is under a place for someone whose up is u."""
    def __init__(self, surfaces, cell=48.0):
        self.cell, self.at = cell, {}
        for (typ, _), tris in surfaces.items():
            if typ not in (WALL, FALL):
                for t in tris:
                    lo, hi = ([int((f(p[k] for p in t) + e) // cell) for k in range(3)] for f, e in ((min, -10), (max, 10)))
                    for x in range(lo[0], hi[0] + 1):
                        for y in range(lo[1], hi[1] + 1):
                            for z in range(lo[2], hi[2] + 1):
                                self.at.setdefault((x, y, z), []).append(t)

    def under(self, p, u, above=6.0, below=10.0):
        """(how far below p, normal) or None."""
        best = None
        for t in self.at.get(tuple(int(v // self.cell) for v in p), ()):
            n = normal(t)
            d = sum(n[k] * u[k] for k in range(3)) if n else 0
            if d < 0.6:
                continue
            s = sum(n[k] * (p[k] - t[0][k]) for k in range(3)) / d
            if not -above <= s <= below or best and abs(best[0]) < abs(s):
                continue
            q = [p[k] - s * u[k] for k in range(3)]
            for a, b in ((t[0], t[1]), (t[1], t[2]), (t[2], t[0])):
                e, w = [b[k] - a[k] for k in range(3)], [q[k] - a[k] for k in range(3)]
                if ((e[1] * w[2] - e[2] * w[1]) * n[0] + (e[2] * w[0] - e[0] * w[2]) * n[1] + (e[0] * w[1] - e[1] * w[0]) * n[2]) < -0.02 * math.dist(a, b):
                    break
            else:
                best = s, n
        return best


def driven_on(sheets, ps, ups):
    """For each point of a way: 1 = there is something to drive on under it, 0 = a gap."""
    out = bytearray(bool(sheets.under(p, u)) for p, u in zip(ps, ups))
    for i in range(1, len(out) - 1):             # one point alone: a seam, unless a little beside it is nothing either
        if not out[i] and out[i - 1] and out[i + 1]:
            t = unit([ps[i + 1][k] - ps[i - 1][k] for k in range(3)])
            u = ups[i]
            side = (u[1] * t[2] - u[2] * t[1], u[2] * t[0] - u[0] * t[2], u[0] * t[1] - u[1] * t[0])
            near = [sheets.under(tuple(ps[i][k] + a * side[k] + b * t[k] for k in range(3)), u) for a in (-4, 4) for b in (-3, 0, 3)]
            out[i] = sum(map(bool, near)) > 3
    return bytes(out)


def find_rides(zg, surfaces, pts, main, gaps, ground=None):
    """The places where Zero Gravity carries every racer along (tubes, dives, launches): [(points, ups)]. A gap with a
    jump ramp before it is a jump. The way is the stage's own path when one runs there, or the course line."""
    ramps = [p for t in surfaces.get((RAMP, RAMP_KIND), ()) if (normal(t) or (0, 0))[1] > 0.2 for p in t]
    ways = []
    for gid in (0x44C, 0x452, 0x450, 0x44F):
        for f in zg.get(gid, ())[:1]:
            ways += path_points(riders_paths(f))
    joined, whole = [], []
    for d, ln in gaps:                           # a ledge too short to land on
        if whole and d - sum(whole[-1]) < 30:
            whole[-1] = (whole[-1][0], d + ln - whole[-1][0])
        else:
            whole.append((d, ln))
    for d, ln in whole:
        a, b = along(pts, main, d), along(pts, main, d + ln)
        ramp = any(math.dist(a, p) < 28 for p in ramps)
        close = joined and d - sum(joined[-1]) < 80     # only a ledge between two of them: carried on over it
        if ln < 30 or not close and ramp and ln < 150 and b[1] - a[1] < min(25.0, max(14.0, 0.25 * ln)):
            continue
        if close:
            joined[-1] = (joined[-1][0], d + ln - joined[-1][0])
        else:
            joined.append((d, ln))
    for d, ln in steep_climbs(pts, main):
        if not any(d < e + m and d + ln > e for e, m in joined):
            joined.append((d, ln))
    joined.sort()
    total, out = distances(pts, main), []
    for d, ln in joined:
        if d > 60:                               # a bend right before it: from before the bend, nobody hits the edge there
            way0 = [unit(tuple(q[k] - p[k] if k != 1 else 0.0 for k in range(3))) for p, q in
                    ((along(pts, main, d - 50), along(pts, main, d - 38)), (along(pts, main, d - 8), along(pts, main, d)))]
            if sum(x * y for x, y in zip(*way0)) < 0.7:
                d, ln = d - 38, ln + 38
        ln = min(ln + 14, total[-1] - d - 1)     # on to the ground behind the gap
        a, b = along(pts, main, d), along(pts, main, d + ln)
        low = None
        for back in (0, 4, 8, 12) if ground else ():
            q = along(pts, main, max(0.0, d - back))
            under = [h for h in ground.heights(q[0], q[2]) if -45 < h - q[1] < 4]
            if under:
                if q[1] - max(under) > 10:       # the line runs high above the road there: from the road up to it
                    a = low = q[0], max(under) + 1.0, q[2]
                break
        probe = [along(pts, main, d + ln * i / 24) for i in range(25)]
        mids = [(at, pts[s[1]]) for s, at in zip(main, total) if d + 12 < at < d + ln - 12]
        # stretches the stage has a path of its own for, the best one first
        way = [(d, a, None)] + [(at, p, None) for at, p in mids] + [(d + ln, b, None)]
        taken = []
        cands = []
        for ps, ups in ways:
            near = [min(((math.dist(p, x), i) for i, x in enumerate(probe))) for p in ps]
            run = [i for i, n in enumerate(near) if n[0] < 24]
            if len(run) > 2 and near[run[-1]][1] > near[run[0]][1]:
                cands.append((near[run[0]][1], near[run[-1]][1], ps[run[0]:run[-1] + 1], ups[run[0]:run[-1] + 1]))
        for i0, i1, ps, ups in sorted(cands, key=lambda q: q[0] - q[1]):
            if any(i0 < j1 and i1 > j0 for j0, j1 in taken):
                continue
            taken.append((i0, i1))
            d0, d1 = d + ln * i0 / 24, d + ln * i1 / 24
            way = [w for w in way if w[0] < d0 - 8 or w[0] > d1 + 8]
            way += [(d0 + (d1 - d0) * i / (len(ps) - 1), p, u) for i, (p, u) in enumerate(zip(ps, ups))]
            way.sort(key=lambda w: w[0])
        if low and way[0][1][1] - low[1] > 10:   # the stage's own path begins up there too
            way.insert(0, (d - 6, low, None))
        line = smooth([w[1] for w in way], 12.0)
        own = [(w[1], w[2]) for w in way if w[2]]
        ups = []
        for i, p in enumerate(line):
            t = unit([line[min(i + 1, len(line) - 1)][k] - line[max(i - 1, 0)][k] for k in range(3)])
            q = min(own, key=lambda o: math.dist(o[0], p)) if own else None
            if q and math.dist(q[0], p) < 20:
                u = q[1]
            else:
                u = (0.0, 1.0, 0.0) if abs(t[1]) < 0.94 else (ups[-1] if ups else (1.0, 0.0, 0.0))
            w = sum(u[k] * t[k] for k in range(3))
            ups.append(unit([u[k] - w * t[k] for k in range(3)]))
        out.append((line, ups))
    return out


def spring_rides(objects):
    """Zero Gravity's springs throw a racer to the next one of their chain (the second number): an arc each. The last
    one only ends the chain: it lets go of him above the road."""
    springs = [(pos, variant, par) for t, _, variant, pos, _, par in objects if t == 0x7EE]
    out = []
    for i, (pos, variant, par) in enumerate(springs):
        k = int(par[1])
        if variant or not (0 <= k < len(springs) and k != i and math.dist(pos, springs[k][0]) < 200):
            continue
        goal = springs[k][0]
        top = max(6.0, 0.25 * math.dist(pos, goal))
        line = [tuple(pos[j] + (goal[j] - pos[j]) * s / 12 + (4 * top * s / 12 * (1 - s / 12) if j == 1 else 0)
                      for j in range(3)) for s in range(13)]
        out.append((line, [(0.0, 1.0, 0.0)] * 13))
    return out


def nearest(ps, p):
    return min(range(len(ps)), key=lambda i: math.dist(ps[i], p))


def half_pipes(zg):
    """{number: (points, ups)} of the half-pipes: the lip's path (group 0x44F, Riders' 0xCB) whose up vectors point into
    the pipe. Those on walls and ceilings are left out: nothing turns Riders' gravity."""
    if not zg.get(0x44F) or not zg[0x44F][0]:
        return {}
    kerbs = {}
    for typ, flags, tris in zg_collision(zg[0x64][0]):
        if typ & 0xFF == RAMP and flags >> 24 == 3:
            kerbs.setdefault(flags >> 8 & 0xFF, []).extend(n for n in map(normal, tris) if n)
    out = {}
    for number, (ps, ups) in enumerate(path_points(riders_paths(zg[0x44F][0]))):
        ns = kerbs.get(number)
        if ns and abs(ups[len(ups) // 2][1]) < 0.6 and sum(n[1] for n in ns) / len(ns) > 0.15:
            out[number] = ps, ups
    return out


def pipe_ways(zg, ground):
    """The half-pipes' paths, bent in over the road at both ends and carried on: a jump that goes farther than the lip fell
    past the road's edge otherwise. extra_stages.c pipe_follow leads the racer along."""
    out = []
    for ps, ups in half_pipes(zg).values():
        ps, ups = list(ps), list(ups)
        whole = sum(math.dist(p, q) for p, q in zip(ps, ps[1:]))
        fine = [smooth(ps, 4.0), smooth(ups, 1.0)] if len(ps) > 3 else [ps, ups]
        line, ps = ps, [p for i, p in enumerate(fine[0]) if not i or math.dist(p, fine[0][i - 1]) > 0.5]
        ups = [ups[nearest(line, p)] for p in ps]
        for _ in range(2):                           # the end, then (turned round) the beginning
            e, u = ps[-1], unit((ups[-1][0], 0.0, ups[-1][2]))
            w = unit([e[k] - ps[-2][k] for k in range(3)])

            def floor(far, off):
                h = [y - e[1] for y in ground.heights(e[0] + w[0] * far + u[0] * off, e[2] + w[2] * far + u[2] * off)
                     if -25 < y - e[1] < 6]
                return max(h) if h else None
            first, off = next((h for h in (floor(0, m) for m in (8, 12, 16)) if h is not None), None), 3.0
            if first is not None and floor(8, 2) is None:           # nothing behind the kerb: already inside when it ends
                off, left, bend = 7.0, 0.0, min(22.0, 0.45 * whole)
                for i in range(len(ps) - 1, -1, -1):
                    left += math.dist(ps[i], ps[i + 1]) if i < len(ps) - 1 else 0.0
                    if left >= bend:
                        break
                    inside = off * (1 - left / bend) ** 2
                    ps[i] = tuple(ps[i][k] + u[k] * inside for k in range(3))
            for far, least in ((10, 4.0), (22, 8.0), (36, 10.0), (52, 12.0)):
                spots = [m for m in range(int(max(off, least)), int(off) + 15, 2)
                         if all(floor(far, m + d) is not None for d in (-3, 0, 3))]
                if first is None or not spots:
                    break
                off = float(spots[0])
                ps.append((e[0] + w[0] * far + u[0] * off, e[1] + floor(far, off) - first, e[2] + w[2] * far + u[2] * off))
                ups.append(ups[-1])
            ps.reverse()
            ups.reverse()
        out.append((ps, ups))
    return out


def path_file(ways):
    """Riders' plain path file: [(points, ups)]."""
    head = b"\x01\x02GC" + struct.pack(">2I", 0, len(ways))
    at, offs, body = (len(head) + 4 * len(ways) + 15) & ~15, [], bytearray()
    for ps, ups in ways:
        o, n = at + len(body), len(ps)
        offs.append(o)
        c = [(min(p[k] for p in ps) + max(p[k] for p in ps)) / 2 for k in range(3)]
        body += struct.pack(">3I4fH", o + 0x30, o + 0x30 + 28 * (n - 1), o + 0x30 + 40 * n - 28, *c,
                            max(math.dist(c, p) for p in ps), n) + b"\0\0PIPE" + bytes(12)
        body += b"".join(struct.pack(">7f", *p, *q, math.dist(p, q)) for p, q in zip(ps, ps[1:]))
        body += b"".join(struct.pack(">3f", *v) for v in list(ps) + list(ups))
        body += bytes(-len(body) % 16)
    out = head + struct.pack(">%dI" % len(ways), *offs)
    out += bytes(at - len(out)) + bytes(body)
    return out + bytes(-len(out) % 0x20)


def wall_rides(zg, ground, pts, segs, pipes=()):
    """The walls to ride on. A kerb (ramp mesh, kind 3) curves up to a wall, a path of group 0x450 runs along it, a jump
    (kind 5) ends it. Riders cannot stick to a wall, so each is a ride: from every 10 units of the kerb up onto the wall, along
    it, and down to the road the course line comes back to. Third value: the kerb is a half-pipe too."""
    if not zg.get(0x450) or not zg[0x450][0] or not zg.get(0x451) or not zg[0x451][0]:
        return []
    walls = [(smooth(p, 8.0), p, u) for p, u in path_points(riders_paths(zg[0x450][0])) if len(p) > 3]
    climbs = path_points(riders_paths(zg[0x451][0]))
    after = {}
    for q in segs:
        after.setdefault(q[0], []).append(q[1])

    def landing(end, way):
        """Where the line has ground under it again, behind a wall's end."""
        ahead = [i for i in range(len(pts)) if math.dist(pts[i], end) < 60
                 and sum((pts[i][k] - end[k]) * way[k] for k in range(3)) > -5]
        seen, todo = set(ahead), sorted(ahead, key=lambda i: math.dist(pts[i], end))
        while todo:
            i = todo.pop(0)
            p = pts[i]
            if math.dist(p, end) > 260:
                continue
            h = [y for y in ground.heights(p[0], p[2]) if -8 < p[1] - y < 12]
            if h and sum((p[k] - end[k]) * way[k] for k in range(3)) > 12:
                return p[0], max(h) + 1.0, p[2]
            for j in after.get(i, ()):
                if j not in seen:
                    seen.add(j)
                    todo.append(j)
        return None
    out, kerbs, named = [], [], set()
    for typ, flags, tris in zg_collision(zg[0x64][0]):
        if typ & 0xFF == RAMP:
            named.add(flags >> 16 & 0xFF)
            if flags >> 24 == 3:
                kerbs.append((flags >> 16 & 0xFF, tris, flags >> 8 & 0xFF in pipes))
    for number, (climb, tilt) in enumerate(climbs):  # a wall that begins at the road has the way up without a kerb
        if number not in named and tilt[0][1] > 0.7 and tilt[-1][1] < 0.5:
            kerbs.append((number, [climb], False))
    for number, tris, pipe in kerbs:
        if number >= len(climbs) or not walls:
            continue
        climb, tilt = climbs[number]
        if tilt[0][1] < 0.3:
            continue                                 # starts on a wall or a ceiling
        line, wall, ups = min(walls, key=lambda w: math.dist(w[0][nearest(w[0], climb[-1])], climb[-1]))
        n = nearest(line, climb[-1])
        if math.dist(line[n], climb[-1]) > 60 or n > len(line) - 8:
            continue
        way = unit([line[min(n + 2, len(line) - 1)][k] - line[max(n - 2, 0)][k] for k in range(3)])
        rise, u = unit([climb[-1][k] - climb[0][k] for k in range(3)]), tilt[len(tilt) // 2]
        drive = unit((u[1] * rise[2] - u[2] * rise[1], 0.0, u[0] * rise[1] - u[1] * rise[0]))   # along the kerb
        if sum(drive[k] * way[k] for k in range(3)) < 0:
            drive = tuple(-v for v in drive)
        spots = [sum((p[k] - climb[0][k]) * drive[k] for k in range(3)) for t in tris for p in t]
        lo, hi = min(spots), max(spots)
        for i in range(max(1, math.ceil((hi - lo) / 10))):
            d = lo + (hi - lo) * (i + 0.5) / max(1, math.ceil((hi - lo) / 10))
            foot = [tuple(p[k] + drive[k] * d for k in range(3)) for p in climb]
            first = [tuple(p[k] + drive[k] * 26.0 * j / (len(foot) - 1) for k in range(3)) for j, p in enumerate(foot)]
            lean, top = list(tilt), first[-1]
            m = nearest(line, top)
            gap = max(36.0, 1.6 * math.dist(top, line[m]))
            while m < len(line) - 6 and (math.dist(top, line[m]) < gap
                                         or sum((line[m][k] - top[k]) * drive[k] for k in range(3)) < 0):
                m += 1
            rest = line[m:]
            if len(rest) < 6 or math.dist(top, rest[0]) > 110:
                continue
            join, far = unit([rest[1][k] - rest[0][k] for k in range(3)]), math.dist(top, rest[0])
            goal, count = ups[nearest(wall, rest[0])], max(3, round(far / 8))
            for j in range(1, count):                # a curve from the kerb's direction into the wall's path
                t = j / count
                h = (2 * t ** 3 - 3 * t * t + 1, t ** 3 - 2 * t * t + t, 3 * t * t - 2 * t ** 3, t ** 3 - t * t)
                first.append(tuple(h[0] * top[k] + h[1] * far * drive[k] + h[2] * rest[0][k] + h[3] * far * join[k] for k in range(3)))
                lean.append(unit([tilt[-1][k] * (1 - t) + goal[k] * t for k in range(3)]))
            first += rest
            lean += [ups[nearest(wall, p)] for p in rest]
            end, back = first[-1], unit([first[-1][k] - first[-3][k] for k in range(3)])
            goal = landing(end, back)
            if goal:
                steps = max(4, round(math.dist(end, goal) / 10))
                top = max(5.0, 0.12 * math.dist(end, goal))
                for j in range(1, steps + 1):
                    f = j / steps
                    first.append(tuple(end[k] + (goal[k] - end[k]) * f + (4 * top * f * (1 - f) if k == 1 else 0) for k in range(3)))
                    u, g = side if j > 1 else lean[-1], min(1.0, 1.6 * f)
                    side = u
                    lean.append(unit([u[k] * (1 - g) + (g if k == 1 else 0) for k in range(3)]))
            ways = []
            for j, u in enumerate(lean):             # square to the way
                t = unit([first[min(j + 1, len(first) - 1)][k] - first[max(j - 1, 0)][k] for k in range(3)])
                w = sum(u[k] * t[k] for k in range(3))
                ways.append(unit([u[k] - w * t[k] for k in range(3)]))
            out.append((first, ways, pipe))
    return out


def ramp_jumps(zg_data, meshes):
    """The jump of every ramp, as text for the game (extra_stages.c): its middle and half its size, then the five strengths of
    eight numbers each that Riders' own ramp jump works with: speed, its change a step, the speed from the highest point on, its
    change, lift, gravity, gravity from the highest point on, steps. Zero Gravity has one such table for each ramp, in its
    program (Image2.cvm, _MAIN.REL, USA): a ramp mesh's flags are kind (top byte) and the table's number (low byte)."""
    path = os.path.join(zg_data, "files", "Image2.cvm")
    where = cvm_listing(path)["_MAIN.REL"]
    with open(path, "rb") as f:
        f.seek(where[0])
        rel = f.read(where[1])
    if where[1] != 4607704:
        print("another version of Zero Gravity: its ramps jump as Riders' own do")
        return ""
    word = lambda at: struct.unpack_from(">I", rel, at)[0]
    data = word(word(16) + 8 * 4) & ~1

    def rows(kind, table):
        if kind == 4:                            # steep jumps at one speed: speed, gravity, lift
            at = data + 0x142E8 + 84 * ((table or 5) - 1)
            return [(v, 0.0, v, 0.0, up, g, g, 130) for v, g, up in struct.iter_unpack(">3f", rel[at:at + 60])]
        many, first = (21, 0x13348) if kind == 1 else (16, 0x12948)
        table = table if table < many else 0
        at = data + first + 160 * table
        return [r for r in struct.iter_unpack(">7fI", rel[at:at + 160])]
    out = []
    for typ, flags, tris in meshes:
        kind = flags >> 24
        if typ & 0xFF != RAMP or kind not in (0, 1, 4, 7):
            continue
        ps = [p for t in tris for p in t]
        lo, hi = [min(p[k] for p in ps) for k in range(3)], [max(p[k] for p in ps) for k in range(3)]
        out.append(" ".join("%.1f" % v for v in [(a + b) / 2 for a, b in zip(lo, hi)] + [(b - a) / 2 for a, b in zip(lo, hi)])
                   + " " + " ".join("%.6g" % v for r in rows(kind, flags & 0xFF) for v in r))
    return "\n".join(out) + "\n"


def distances(pts, main):
    at, out = 0.0, []
    for s in main:
        at += math.dist(pts[s[0]], pts[s[1]])
        out.append(at)
    return out


def way_back(ground, pts, main, step=12.0):
    """Places on the main road along the lap, for the runtime to put a computer racer who is stuck."""
    out, d = [], 0.0
    total = distances(pts, main)[-1]
    while d < total:
        x, y, z = along(pts, main, d)
        h = [q for q in ground.heights(x, z) if -25 < q - y < 6]
        if h:
            out.append((x, max(h) + 1.0, z))
        d += step
    return out


def wait_table(waits, rising):
    """What the runtime moves (extra_stages.c): a head of 16 words each, then their rows of keys. The distances to the
    motion files and to the collision are filled in when the stage file is laid out (place_waits)."""
    head, body = bytearray(struct.pack(">2I", 0x4D4F5645, len(waits))), bytearray()
    at = 8 + 64 * len(waits)
    for number, (kind, pos, reach, a, b, fps, again, _files, tracks) in enumerate(waits):
        meshes = rising.get(number, [])[:3]
        rows, keys = bytearray(), bytearray()
        for which, where, angle, row in tracks:
            rows += struct.pack(">4I", which << 28 | where, angle, len(row), at + len(body) + 16 * len(tracks) + len(keys))
            for f, v in row:
                keys += struct.pack(">fi" if angle else ">ff", f, v)
        head += struct.pack(">I7f2I3I", kind, *pos, reach, a, b, fps, len(tracks), at + len(body), *(meshes + [0, 0, 0])[:3])
        head += struct.pack(">3I", again, 0, 0)
        body += rows + keys
    return bytes(head + body)


def place_waits(raw, waits, paths, coll):
    """Fills in how far each motion file and the collision is from the path file, in the finished stage file."""
    raw = bytearray(raw)
    home = raw.index(paths)
    table = raw.index(struct.pack(">2I", 0x4D4F5645, len(waits)), home)
    ground = raw.index(coll) - home
    for number, w in enumerate(waits):
        e = table + 8 + 64 * number
        n, rows = struct.unpack_from(">2I", raw, e + 32)
        for k in range(n):
            v = struct.unpack_from(">I", raw, table + rows + 16 * k)[0]
            struct.pack_into(">i", raw, table + rows + 16 * k, raw.index(w[7][v >> 28]) - home + (v & 0xFFFFFFF))
        for k in range(3):
            v = struct.unpack_from(">I", raw, e + 40 + 4 * k)[0]
            if v:
                struct.pack_into(">i", raw, e + 40 + 4 * k, ground + v)
    return bytes(raw)


def carried_ways(played, ground, pts, main):
    """[(points, ups, km/h, number of the thing that carries)]: from the ground onto each carrier's route and down again."""
    lap_at = [along(pts, main, d) for d in range(0, int(distances(pts, main)[-1]), 6)]
    out = []
    for (way, above, speed, _, stands), number in zip(played[3], played[2]) if played else ():
        line = [(p[0], p[1] + above, p[2]) for p in smooth(way, 10.0)]
        a = line[0]
        h = [q for q in ground.heights(a[0], a[2]) if -30 < q - a[1] < 1]
        if h and a[1] - max(h) > 4:                  # get on from the road below it
            line.insert(0, (a[0], max(h) + 1.0, a[2]))
        end, before = line[-1], line[-4]
        go = unit([end[k] - before[k] for k in range(3)])
        if not any(-10 < q - end[1] < 3 for q in ground.heights(end[0], end[2])):
            best = None                              # let go in the air: on to the road ahead
            for p in lap_at:
                q = [v for v in ground.heights(p[0], p[2]) if abs(v - p[1]) < 10]
                d = math.dist(p, end)
                if q and 8 < d < 130 and sum((p[k] - end[k]) * go[k] for k in (0, 2)) > -0.2 * d and (best is None or d < best[0]):
                    best = d, (p[0], max(q) + 1.0, p[2])
            if best:
                goal, n = best[1], max(3, round(best[0] / 10))
                line += [tuple(end[k] + (goal[k] - end[k]) * i / n + (0.4 * best[0] * i / n * (1 - i / n) if k == 1 else 0) for k in range(3))
                         for i in range(1, n + 1)]
        out.append((line, [(0.0, 1.0, 0.0)] * len(line), speed, number))
    return out


def actor_table(played):
    """What the runtime moves as a whole (extra_stages.c): 12 words each; the motion file's distance is filled in later."""
    out = bytearray(struct.pack(">2I", 0x41435452, len(played[1])))
    for (kind, _thing, pos, rot, _size, wide, high), first in played[1]:
        way, n = _thing[2:] if kind == motion.TRUCK else (0, 0)
        out += struct.pack(">I6f5I", kind, *pos, wide, high, rot[1], first[1], first[0], way, n, 0)
    out += struct.pack(">2I", 0x434F4E56, len(played[4]))             # the convoys: how many, where a gravity move takes them, their route
    for count, pos, rot, box, way, lift in played[4]:    # lift: 0, or the number of its path to ride along (ride_file)
        out += struct.pack(">I3f3f2fI", count | lift << 16, *pos, *box, rot[1], rot[2], len(way)) + b"".join(struct.pack(">3f", *p) for p in way)
    return bytes(out)


def place_actors(raw, played, paths):
    raw = bytearray(raw)
    home = raw.index(paths[:512])               # its end has the other table, filled in by now
    table = raw.index(struct.pack(">2I", 0x41435452, len(played[1])), home)
    motions = [raw.index(f) - home for f in played[0]]
    for i in range(len(played[1])):
        e = table + 8 + 48 * i + 28
        at, part = struct.unpack_from(">2I", raw, e)
        struct.pack_into(">iI", raw, e, motions[part] + at, 0)
    return bytes(raw)


def dive_ways(zg, ground, pts, segs, main):
    """Where a Gravity Dive goes other than along the main road: the stage's own paths for it (group 0x452, each piece with how
    far from it a racer may be) and the course line's side ways. [(points, ups, widths or None)]"""
    out = []
    if zg.get(0x452) and zg[0x452][0]:
        b = riders_paths(zg[0x452][0])
        for o, (ps, ups) in zip(struct.unpack_from(">%dI" % struct.unpack_from(">I", b, 8)[0], b, 12), path_points(b)):
            so = struct.unpack_from(">I", b, o)[0]
            out.append((ps, ups, [struct.unpack_from(">f", b, so + 28 * i + 24)[0] for i in range(len(ps) - 1)]))
    left = [s for s in segs if s not in main]
    ends = {s[0] for s in main} | {s[1] for s in main}
    while left:
        s = next((s for s in left if s[0] in ends), left[0])
        chain = [s]
        left.remove(s)
        while chain[-1][1] not in ends:
            t = next((t for t in left if t[0] == chain[-1][1]), None)
            if not t:
                break
            chain.append(t)
            left.remove(t)
        long = sum(math.dist(pts[t[0]], pts[t[1]]) for t in chain)
        if long < 80:
            continue
        ps = []
        for k in range(int(long // 12) + 1):
            x, y, z = along(pts, chain, 12.0 * k)
            h = [q for q in ground.heights(x, z) if -14 < q - y < 6]
            ps.append((x, max(h) + 1.0 if h else y, z))
        out.append((ps, [(0.0, 1.0, 0.0)] * len(ps), None))
    return out


def dive_line(zg):
    """The Gravity Dive's own line (group 0x456: the course line's layout, about 17 above the road, with a width for each piece),
    as text: 'p x y z' for each point, 's from to width' for each piece. A dive flies along its pieces' directions."""
    if not zg.get(0x456) or not zg[0x456][0]:
        return ""
    b = zg[0x456][0]
    po, so, eo = struct.unpack_from(">3I", b, 8)
    npts, nseg = struct.unpack_from(">H", b, 0x1E)[0], struct.unpack_from(">H", b, 0x22)[0]
    size = (eo - so) // nseg
    out = ["p %.3f %.3f %.3f" % struct.unpack_from(">3f", b, po + 12 * i) for i in range(npts)]
    for i in range(nseg):
        a, c = struct.unpack_from(">HH", b, so + size * i)
        out.append("s %d %d %.2f" % (a, c, struct.unpack_from(">f", b, so + size * i + 0x24)[0]))
    return "\n".join(out) + "\n"


ROOF = 8.9                                           # of a truck, over its route


def lift_ways(played, ground):
    """[(points of the roof, how far along there is road below for the last time)]"""
    ways = {}
    for _, _, _, _, way, lift in played[4] if played else ():
        ways[lift] = way
    out = []
    for k in sorted(ways):
        if not k:
            continue
        way, off, gone = ways[k], 0.0, 0.0
        for a, b in zip(way, way[1:]):
            long = math.dist(a, b)
            for i in range(int(long // 4) + 1):
                f = 4 * i / long
                x, y, z = (a[j] + (b[j] - a[j]) * f for j in range(3))
                if any(-45 < q - y < 4 for q in ground.heights(x, z)):
                    off = gone + 4 * i
            gone += long
        out.append(([(p[0], p[1] + ROOF, p[2]) for p in way], off))
    return out


def ride_file(rides, springs=(), walls=(), line=(), table=b"", carried=(), players=b"", driven=(), dives=(), lifts=()):
    """Riders' object paths (0xC9) with the rides and the springs (caught only close by) and
    the walls (close by and driving their way); the runtime (extra_stages.c) knows them by the mark in the tail."""
    small = len(rides)
    tight = small + len(springs)
    slow = {}                                        # carriers: their speed and number in the tail
    for k, (ps, ups, speed, number) in enumerate(carried):
        slow[tight + k] = 0x20000 | 18 | int(speed) << 20, number
    first_wall = tight + len(carried)                # above a half-pipe: only for who holds on to it (0x40000)
    held = {first_wall + k for k, w in enumerate(walls) if w[2]}
    rides = (list(rides) + list(springs) + [c[:2] for c in carried] + [w[:2] for w in walls])[:63]
    ways = len(rides)
    lifts = list(lifts)[:63 - ways]              # what goes on the trucks a racer gets on: 'LIFT', in the convoys' order
    dives = [(ps, [(0.0, 1.0, 0.0)] * len(ps), None) for ps, _ in lifts] + list(dives)[:63 - ways - len(lifts)]              # for the Gravity Dive only: before the last one, the main road
    rides += [d[:2] for d in dives]
    if len(line) > 8:
        rides.append((line, [(0.0, 1.0, 0.0)] * len(line)))
    head = b"\x01\x02GC" + struct.pack(">2I", 0, len(rides))
    at = (len(head) + 4 * len(rides) + 15) & ~15
    offs, body = [], bytearray()
    for number, (ps, ups) in enumerate(rides):
        o, n = at + len(body), len(ps)
        offs.append(o)
        so = o + 0x30
        po = so + 28 * (n - 1)
        uo = po + 12 * n
        c = [(min(p[k] for p in ps) + max(p[k] for p in ps)) / 2 for k in range(3)]
        body += struct.pack(">3I4fHH2I", so, po, uo, *c, max(math.dist(c, p) for p in ps), n, 0,
                            0x52494445 if number < ways else 0x4C494654 if number < ways + len(lifts) else 0x44495645 if number < ways + len(dives) else 0x4C494E45,
                            0 if number >= ways and number - ways >= len(dives) else (2 if dives[number - ways][2] else 1) if number >= ways
                            else 0 if number < small else 9 if number < tight else slow[number][0] if number in slow else 0x50007 if number in held else 0x10007)
        off = struct.unpack(">I", struct.pack(">f", lifts[number - ways][1]))[0] if ways <= number < ways + len(lifts) else 0
        body += struct.pack(">2I", slow[number][1] if number in slow else off, 0)
        wide = dives[number - ways][2] if ways <= number < ways + len(dives) else None
        for k, (p, q) in enumerate(zip(ps, ps[1:])):
            body += struct.pack(">7f", *p, *q, wide[k] if wide else 2.0)
        body += b"".join(struct.pack(">3f", *p) for p in ps) + b"".join(struct.pack(">3f", *u) for u in ups)
        body += bytes(-len(body) % 16)
    head += struct.pack(">%dI" % len(rides), *offs)
    out = bytearray(head + bytes(at - len(head)) + bytes(body))
    if table and len(rides) > ways + len(dives):                  # behind the last path, whose tail says where
        struct.pack_into(">I", out, offs[-1] + 0x24, len(out))
        out += table
    if players and len(rides) > ways + len(dives):
        out += bytes(-len(out) % 4)
        struct.pack_into(">I", out, offs[-1] + 0x28, len(out))
        out += players
    for number, on in enumerate(driven[:ways]):  # a byte a point: is there something to drive on (gravity_wall.c)
        if on:
            struct.pack_into(">I", out, offs[number] + 0x2C, len(out))
            out += on
    out = bytes(out)
    return out + bytes(-len(out) % 0x20)


# --------------------------------------------------------------------------------------------- areas and objects
def boxes(b, group_always=()):
    """Area boxes: the same record in both games; Zero Gravity's lower-case letters are the lower storey."""
    n = b[1]
    return [(b[8 + 28 * i:20 + 28 * i], chr(b[20 + 28 * i])) for i in range(n)]


def riders_boxes(bs, letters, around=0):
    """around: every box once more behind them all, so much larger: a camera that swings out of all of them (steep rides)
    still sees the nearest area instead of nothing."""
    if around:
        big = [struct.unpack(">6h", b) for b, _ in bs]
        bs = list(bs) + [(struct.pack(">6h", *[max(-32768, v - around) for v in b[:3]], *[min(32767, v + around) for v in b[3:]]), c)
                         for b, (_, c) in zip(big, bs)]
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


# What stands around: object type -> does its size come with it (par), or a fixed size. Zero Gravity's own numbers from
# 0x2000 up mean something else on every course: there anything with a model that is not known to move is taken.
STANDING = {0x80C: True, 0x816: True, 0x82D: True, 0x82E: True, 0x852: False, 0x8B6: True, 0x8B7: True,
            0x7EE: False, 0x870: False, 0x83E: False, 0x822: True, 0x82A: True, 0x82C: True, 0x834: True, 0x835: True, 0x836: True, 0x838: True}
DRIVING = {0x2AF8: (0x2AF8, 90.0), 0x2B20: (0x2AF8, 160.0),      # model of, spacing
           0x5244: (0x5244, 0), 0x42B8: (0x42B8, 0), 0x466E: (0x466E, 0), 0x4678: (0x4678, 0), 0x4664: (0x4664, 0),
           0x36D8: (0x36D8, 0), 0x2F26: (0x2F26, 0)}
BY_NUMBER = (0x2AF8, 0x5244, 0x42B8, 0x466E, 0x4678, 0x36D8, 0x2F26)  # the first number is the route (else the variant), the second the speed
TOWN = {0x466E: 0.0, 0x4678: 0.5, 0x4664: None}      # no speed of their own: a guess; the second kind half a round behind
WAYPOINTS = {0x6590: 20.0}                           # one flying thing, a copy for each place it comes by; this much higher
NOT_DRAWN = (0x2BCA,)                                # the air a turbulence of Zero Gravity is made of
WAITING = {0x429A: (motion.DOOR, 130.0), 0x870: (motion.FLY, 110.0), 0x83E: (motion.NEAR, 0.0),
           0x32FA: (motion.DOOR, 70.0), 0x2EE0: (motion.NEAR, 0.0), 0x4682: (motion.NEAR, 60.0)}    # opens / rises for racers
BACK = {0x4286: 60, 0x4287: 60, 0x426B: 75}          # turn over, rest, turn back
KNOCKED = (0x834, 0x835, 0x836, 0x838, 0x5A14, 0x65A4)      # fly away when somebody drives into them
# carry whoever gets on along a route: (route or None = the first number, km/h or None = the second, how far he is above it, model)
CARRIERS = {0x2B48: (None, None, 2.0, 0), 0x36B0: (None, None, 2.0, 0), 0x3EA8: (None, None, 2.5, 0),
            0x330E: (None, None, -7.0, 1), 0x4E48: (None, None, -7.0, 0)}
LIFTS = 0x2BD4                                       # the same trucks high over the road, fast: a racer in mid-air gets on one
CONVOY = 0x2BC0                                      # trucks one behind the other on a route, whenever a racer comes near
CLAW = 0x4682                                        # lifts him and lets go of him at the end of path 0x44C
MODELS_MOST = 26         # a stage's map models, by area and everywhere: with 27 the game crashed when it was loaded
LOOP = 1800                                          # the traffic's motion: 60 seconds


def object_model(files, variant):
    """(model, pictures) of an object's group: pairs of them, one pair per variant."""
    pairs = [(i, files[i], files[i + 1]) for i in range(len(files) - 1)
             if files[i][:4] == b"NGIF" and b"NGOB" in files[i][:0x400] and files[i + 1][:4] != b"NGIF" and files[i + 1]]
    if not pairs:
        return None
    return pairs[min(variant, len(pairs) - 1)][1:] if len(pairs) > 1 else pairs[0][1:]


JOINTS_MOST = 400                # in one moving map model (323 went well)


def add_scenery(zg, objects, stage_pictures, room):
    """([standing model, (driving model, motion)...], picture archive, what waits for racers, note)"""
    waits = []
    pics = scenery.pictures(stage_pictures)
    known, cache, cells, cars = {}, {}, {}, []
    routes = path_points(riders_paths(zg[0x44D][0])) if zg.get(0x44D) else []

    def load(gid, variant):
        if (gid, variant) in cache:
            return cache[gid, variant]
        found = object_model(zg.get(gid, []), variant)
        out = []
        if found:
            own = scenery.pictures(found[1])
            for kind, mat, pic, tris in scenery.parts(found[0]):
                if pic >= len(own):
                    continue
                key = own[pic]
                if key not in known:
                    known[key] = len(pics)
                    pics.append(key)
                out.append((kind, mat, known[key], tris))
        cache[gid, variant] = out
        return out
    moving, renumbered = {}, {}                  # {(first frame, last, a second): {(type, variant): places}}

    def moves(gid, variant):
        """The object's files if something about it moves."""
        found = [s for s in motion.sets(zg.get(gid, [])) if s[1]]
        if not found:
            return None
        k = min(variant, len(found) - 1)
        if not (found[k][2] or found[k][3]):
            return None
        return found[k], numbered(gid, k, found[k][1]), k

    def numbered(gid, k, pictures):
        if (gid, k) not in renumbered:
            own = scenery.pictures(pictures)
            for key in own:
                if key not in known:
                    known[key] = len(pics)
                    pics.append(key)
            renumbered[gid, k] = {i: known[key] for i, key in enumerate(own)}
        return renumbered[gid, k]
    stood, out_waits, actors, rides, convoys = {}, [], [], [], []
    for t, _, variant, pos, rot, par in objects:
        if t in (CONVOY, LIFTS):
            found = [q for q in motion.sets(zg.get(t, [])) if q[1]]
            found = found or [q for q in motion.sets(zg.get(CONVOY, [])) if q[1]]
            if found and variant < len(routes):
                lo, hi = motion.size(found[0][0])
                if t == CONVOY:
                    made = [(max(1, min(8, int(rot[0]))), pos, rot, par[:3], routes[variant][0], 0)]
                else:                                # so many groups of so many, one group for each racer who comes by
                    lift = 1 + sum(1 for q in convoys if q[5])
                    lift = next((q[5] for q in convoys if q[5] and q[4] is routes[variant][0]), lift)
                    made = [(max(1, min(8, int(rot[1]))), pos, (0.0, 0.0, rot[2]), (par[0], 20.0, par[1]), routes[variant][0], lift)] * max(1, min(2, int(rot[0])))
                for convoy in made:
                    convoys.append(convoy)
                    for k in range(convoy[0]):
                        actors.append((motion.TRUCK, (found[0], numbered(CONVOY, 0, found[0][1]), len(convoys), k), (pos[0], pos[1] - 9000.0, pos[2]),
                                       (0.0, 0.0, 0.0), (1.0, 1.0, 1.0), hi[0], hi[2]))
                        stood[t] = stood.get(t, 0) + 1
            continue
        if t in DRIVING:
            gid, gap = DRIVING[t]
            route = int(par[0]) if t in BY_NUMBER else variant + 6 if t == 0x4664 else variant
            speed = 100.0 if t in TOWN else par[1] if t in BY_NUMBER else par[0]
            look = variant if t in TOWN and t != 0x4664 or t == 0x36D8 else 0
            if route < len(routes) and speed > 0 and load(gid, look):
                way = routes[route][0]
                ln = sum(math.dist(a, b) for a, b in zip(way, way[1:]))
                n = max(1, min(5, int(ln / gap))) if gap else 1
                first = par[0] / 5 if t == 0x4664 else TOWN[t] if t in TOWN else pos[0] / ln if t in BY_NUMBER else 0.0
                for i in range(n):
                    cars.append((gid, way, speed, (first + i / n) % 1.0, look))
            continue
        if t in WAYPOINTS or t in NOT_DRAWN:
            continue
        sized = STANDING.get(t, None if t < 0x2000 else True)
        if sized is None:
            continue
        size = par[:3] if sized and all(0.05 < abs(v) < 20 for v in par[:3]) else (1.0, 1.0, 1.0)
        if t in CARRIERS:
            route, speed = int(par[0]), par[1]
            _r, _s, above, look = CARRIERS[t]
            found = [q for q in motion.sets(zg.get(t, [])) if q[1]]
            if route < len(routes) and speed > 0 and found:
                way, thing = routes[route][0], found[min(look, len(found) - 1)]
                numbers = numbered(t, 100 + look, thing[1])
                rides.append((way, above, speed, len(actors), pos))
                actors.append((motion.CARRY, (thing, numbers), way[0], (0.0, math.degrees(math.atan2(way[1][0] - way[0][0], way[1][2] - way[0][2])), 0.0),
                               size, 0.0, above))
                stood[t] = stood.get(t, 0) + 1
                continue
        if t in KNOCKED:
            found = [q for q in motion.sets(zg.get(t, [])) if q[1]]
            if found:
                look = min(variant, len(found) - 1)
                lo, hi = motion.size(found[look][0])
                wide = max(abs(v) * size[k] for q in (lo, hi) for k, v in ((0, q[0]), (2, q[2])))
                actors.append((motion.KNOCK, (found[look], numbered(t, look, found[look][1])), pos, rot, size,
                               min(wide, 12.0) + 2.0, max(hi[1] * size[1], 2.0)))
                stood[t] = stood.get(t, 0) + 1
                continue
        live = moves(t, variant)
        if live and t in BACK and live[0][2]:
            live = ((live[0][0], live[0][1], motion.there_and_back(live[0][2], BACK[t]), b""), live[1], live[2])
        if live and t in WAITING:
            kind, reach = WAITING[t]
            files, tracks = motion.waiting(live[0], live[1], pos, rot, size, len(waits))
            a, b, fps = motion.length(live[0][2])
            if kind == motion.FLY:                   # down, up, down again: only the way up
                keys = [f for tr in tracks for f, _ in tr[3]]
                a, b = min(keys), sorted(set(keys))[1]
            waits.append((kind, pos, reach or par[0], a, b, fps, struct.unpack_from(">I", live[0][2], 32 + struct.unpack_from(
                ">I", live[0][2], 40)[0])[0] & 0x40000 and 1, files, tracks))
            out_waits.append(files)
            stood[t] = stood.get(t, 0) + 1
            continue
        if live:
            when = motion.length(live[0][2] or live[0][3])
            moving.setdefault(when, {}).setdefault((t, live[2]), (live[0], live[1], []))[2].append((pos, rot, size))
            stood[t] = stood.get(t, 0) + 1
            continue
        got = load(t, variant)
        if not got:
            continue
        r = scenery.rotation(rot)
        cell = cells.setdefault(tuple(int(v // 160) for v in pos), [])
        for kind, mat, pic, tris in got:
            cell.append((kind, mat, pic, [tuple((scenery.placed(p, r, size, pos), c, q) for p, c, q in tri) for tri in tris]))
        stood[t] = stood.get(t, 0) + 1
    for t, up in WAYPOINTS.items():
        stops = sorted((variant, pos, par[1]) for q, _, variant, pos, _, par in objects if q == t)
        if len(stops) > 2 and load(t, 0):
            way = smooth([(p[0], p[1] + up, p[2]) for _, p, _ in stops + stops[:1]], 12.0)
            cars.append((t, way, sum(s for _, _, s in stops) / len(stops), 0.0, 0))
    out = []
    if cells:
        out.append((scenery.write_model([(None, c) for _, c in sorted(cells.items())]), b"", b""))
    if cars:
        tracks = [scenery.drive(way, speed, share, LOOP) for _, way, speed, share, _ in cars]
        model = scenery.write_model([(tr[0][1], load(car[0], car[4])) for car, tr in zip(cars, tracks)])
        out.append((model, scenery.write_motion(tracks, LOOP), b""))
    order, lots = {}, []                                 # the same model's places together, the table in that order
    for a in actors:
        order.setdefault(id(a[1][0][0]), []).append(a)
    for a in [a for v in order.values() for a in v]:
        n = motion.joints(a[1][0][0]) + 3
        if not lots or lots[-1][0] + n > JOINTS_MOST:
            lots.append([1, []])
        lots[-1][0] += n
        lots[-1][1].append(a)
    groups = motion.join({k: v.values() for k, v in moving.items()}, room - len(out) - len(waits) - len(lots))
    for when, things in sorted(groups.items()):
        out.append(motion.together(things, when))
    out += out_waits
    played = None
    if actors:
        files, table = [], []
        for part, (_, lot) in enumerate(lots):
            same = {}
            for a in lot:
                same.setdefault(id(a[1][0][0]), []).append(a)
            made, first = motion.actors([(v[0][1][0], v[0][1][1], [(a[2], a[3], a[4]) for a in v]) for v in same.values()], 77 + part)
            out.append(made)
            files.append(made[1])
            table += [(a, (part, f)) for a, f in zip(lot, first)]
        sorted_ = [a for a, _ in table]
        played = files, table, [next(i for i, a in enumerate(sorted_) if a is actors[q[3]]) for q in rides], rides, convoys
    return out, scenery.picture_archive(pics), waits, played, "%d things standing, %d waiting, %d to knock over or ride, %d moving in %d models, %d driving, %d pictures" % (
        sum(stood.values()), len(waits), len(actors), sum(len(v[2]) for m in moving.values() for v in m.values()), len(groups), len(cars), len(pics))


def start_line(objects, pts, main):
    """(place, direction in degrees) of the start line. Where Zero Gravity starts a race away from the lap (a ride down
    to the course first), the lap's own line."""
    a, b = pts[main[-1][0]], pts[main[0][0]]
    for t, _, _, pos, rot, _ in objects:
        if t == START_LINE and math.dist(pos, b) < 60:
            return pos, rot[1]
    return b, math.degrees(math.atan2(b[0] - a[0], b[2] - a[2]))


def start_grid(objects, line):
    """Zero Gravity's own start grid, where it stands before this line (not where a race begins on a ride down to the course)."""
    grid = [o for o in objects if o[0] == 0][:8]
    return grid if len(grid) == 8 and all(20 < math.dist(o[3], line) < 90 for o in grid) else []


OBJECT_LIMIT = 540        # the game's pool of object collisions holds 599


BREAKS = (0x820, 0x821)   # doors of the Power characters' short cuts


def breaking(zg, objects):
    """([group files], {(type, variant, size): number}) of what breaks, as Riders' own 0x824."""
    groups, known = [], {}
    for t, _, variant, _, _, par in objects:
        if t in BREAKS and object_model(zg.get(t, []), variant):
            key = t, variant, tuple(par[:3])
            if key not in known:
                known[key] = len(groups)
                size = par[:3] if all(0.05 < abs(v) < 20 for v in par[:3]) else (1.0, 1.0, 1.0)
                groups.append(scenery.breakable(*object_model(zg[t], variant), size))
    return groups, known


def riders_objects(base, objects, start, ground, breaks=()):
    """Riders' object file: its own start slots and start gate moved to the new start line, its light, then the new
    course's rings, item boxes, dash panels and dash rings."""
    n = struct.unpack_from(">H", base, 2)[0]
    old = [(base[8 + 48 * i:56 + 48 * i], base[8 + 48 * n + 2 * i:10 + 48 * n + 2 * i]) for i in range(n)]
    gate = next(struct.unpack_from(">3f", e, 12) for e, _ in old if e[:2] == b"\x07\xD0")
    line, yaw = start
    s, c = math.sin(math.radians(yaw)), math.cos(math.radians(yaw))
    out, count = [], {}
    grid = start_grid(objects, line)
    for e, tail in old:
        t = struct.unpack_from(">H", e)[0]
        if t == 0 and grid:
            _, _, _, at, turn, _ = grid.pop(0)
            h = [q for q in ground.heights(at[0], at[2]) if abs(q - at[1]) < 8]
            y = min(h, key=lambda q: abs(q - at[1])) + 0.2 if h else at[1]
            out.append((e[:12] + struct.pack(">6f", at[0], y, at[2], 0.0, turn[1], 0.0) + e[36:], tail))
        elif t in (0, 0x7D0):
            p = struct.unpack_from(">3f", e, 12)
            dx, dz = p[0] - gate[0], p[2] - gate[2]
            x, z = line[0] + dx * c + dz * s, line[2] - dx * s + dz * c
            h = [q for q in ground.heights(x, z) if abs(q - line[1]) < 40]
            y = min(h, key=lambda q: abs(q - line[1])) + 0.2 if h else line[1]
            e = e[:12] + struct.pack(">6f", x, y, z, 0.0, yaw, 0.0) + e[36:]
            out.append((e, tail))
        elif t == 0x3EB:
            out.append((e, tail))
    rings = sum(o[0] == 0x7D0 for o in objects)
    others = len(out) + sum(o[0] in (0x7DA, 0x7E4, 0x7F8) for o in objects)
    keep, seen = min(1.0, (OBJECT_LIMIT - others) / max(1, rings)), 0
    for t, letter, variant, pos, rot, par in objects:
        if t == 0x7D0:
            seen += 1
            if int(seen * keep) == int((seen - 1) * keep):
                continue
            new = (0x834, 0x1FCF, 0, rot, (-1.0, 0.0, 0.0))
        elif t == 0x7DA:
            new = (0x7DA, 0x0F, 11, rot, (0.1, 0.0, 0.0))
        elif t == 0x7E4:                         # also those on walls
            new = (0x83E, 0x807, 0, rot, (SPEED_PANEL + par[0], 0.0, 0.0))
        elif t == 0x7F8:
            new = (0x848, 0x8F, 0, rot, (par[1], 1.0, 0.0))
        elif (t, variant, tuple(par[:3])) in breaks:
            new = (0x824, 0x1FFF, breaks[t, variant, tuple(par[:3])], rot, (0.0, 0.0, 0.0))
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


# --------------------------------------------------------------------------------------------- course map and name
def map_frame(pts, segs):
    """The course map's frame (A, B, C, D) round the whole course: a place (x, z) is drawn at texel
    ((A - x) * 128 / B, (C - z) * 256 / D). The runtime puts it into the game's table (mod.ini, extra_stages.c)."""
    used = [pts[i] for s in segs for i in s[:2]]
    lo = [min(p[k] for p in used) for k in (0, 2)]
    hi = [max(p[k] for p in used) for k in (0, 2)]
    wide = max(hi[0] - lo[0], (hi[1] - lo[1]) / 2) * 1.12 + 20.0
    return (lo[0] + hi[0] + wide) / 2, wide, (lo[1] + hi[1]) / 2 + wide, 2 * wide


def draw_map(texture, frame, pts, segs):
    """A 128 x 256 C4 course map in the base picture's own 16 colours: grey road, white edge, cyan start line."""
    pal = []
    for v in struct.unpack_from(">16H", texture, 0):
        pal.append(((v >> 10 & 31) * 8, (v >> 5 & 31) * 8, (v & 31) * 8, 255) if v & 0x8000 else
                   ((v >> 8 & 15) * 17, (v >> 4 & 15) * 17, (v & 15) * 17, (v >> 12) * 36))

    def nearest(c):
        return min(range(16), key=lambda i: sum((pal[i][k] - c[k]) ** 2 for k in range(4)) if c[3] else pal[i][3])
    clear, road, edge, start = (nearest(c) for c in ((0, 0, 0, 0), (68, 68, 68, 145), (255, 255, 255, 255),
                                                     (8, 255, 246, 255)))
    a, b, c, d = frame
    at = [((a - p[0]) * 128 / b, (c - p[2]) * 256 / d) for p in pts]
    far = [[99.0] * 128 for _ in range(256)]
    for s in segs:
        (x0, y0), (x1, y1) = at[s[0]], at[s[1]]
        ln = (x1 - x0) ** 2 + (y1 - y0) ** 2 or 1e-9
        for y in range(max(0, int(min(y0, y1)) - 6), min(256, int(max(y0, y1)) + 7)):
            for x in range(max(0, int(min(x0, x1)) - 6), min(128, int(max(x0, x1)) + 7)):
                t = min(1.0, max(0.0, ((x - x0) * (x1 - x0) + (y - y0) * (y1 - y0)) / ln))
                q = math.hypot(x - x0 - t * (x1 - x0), y - y0 - t * (y1 - y0))
                if q < far[y][x]:
                    far[y][x] = q
    px = [[road if q < 2.7 else edge if q < 4.1 else clear for q in row] for row in far]
    s = lap(pts, segs)[0]
    (x0, y0), (x1, y1) = at[s[0]], at[s[1]]
    ln = math.hypot(x1 - x0, y1 - y0) or 1.0
    for i in range(-8, 9):
        for w in (0, 0.7):
            x = round(x0 - (y1 - y0) / ln * i * 0.45 + (x1 - x0) / ln * w)
            y = round(y0 + (x1 - x0) / ln * i * 0.45 + (y1 - y0) / ln * w)
            if 0 <= x < 128 and 0 <= y < 256:
                px[y][x] = start
    out = bytearray()
    for ty in range(0, 256, 8):
        for tx in range(0, 128, 8):
            for y in range(ty, ty + 8):
                out += bytes(px[y][x] << 4 | px[y][x + 1] for x in range(tx, tx + 8, 2))
    return texture[:32] + bytes(out)


def map_file(base, names, frame, pts, segs):
    """Riders' <track>TE / TJ (course map and name picture) with the new course's map and Zero Gravity's own name."""
    d = bytearray(unpack(base))
    m = d.index(b"GVRT")                        # the map: 32 bytes palette + 128 x 256 / 2
    d[m + 16:m + 16 + 32 + 16384] = draw_map(bytes(d[m + 16:m + 16 + 32 + 16384]), frame, pts, segs)
    name = d.index(b"GVRT", m + 4) - 16         # its block starts at the 16 bytes of 'GCIX'
    n = unpack(names)
    p = n.index(b"GVRT")
    while struct.unpack_from(">HH", n, p + 12) != (256, 64):
        p = n.index(b"GVRT", p + 4)
    d[name:] = n[p - 16:p + 8 + struct.unpack_from("<I", n, p + 4)[0]]
    return compress(bytes(d) + bytes(-len(d) % 0x20))


# --------------------------------------------------------------------------------------------- the stage file
def materials(model, sky=False):
    """A map or sky model with its materials as Riders draws them. Zero Gravity marks things that shine by themselves
    with flag 0x20 alone and no ambient light; Riders knows 0x20 only together with 0x100 and drew them black. Pieces
    lit by the scene (none of these flags: the platform signs of Megalo Station) were black too: Riders has no light for a map. A sky
    is always shown at full brightness."""
    d = bytearray(model)
    p = 0
    while d[p:p + 4] != b"NGOB":
        p += 8 + struct.unpack_from("<I", d, p + 4)[0]
    head = 32 + struct.unpack_from(">I", d, p + 8)[0]
    count, table = struct.unpack_from(">2I", d, head + 16)
    for i in range(count):
        at = 32 + struct.unpack_from(">I", d, 32 + table + 8 * i + 4)[0]
        flags = struct.unpack_from(">I", d, at)[0]
        if sky:
            struct.pack_into(">I", d, at, flags & 0xFFFF0000 | 0x101)
            struct.pack_into(">7f", d, at + 4, *[1.0] * 7)
        elif flags & 0x120 == 0x20 or flags & 0x1000121 == 0:
            struct.pack_into(">I", d, at, flags | 0x100)
    return bytes(d)


# what Metal City's own stage code draws whatever the map is: its light highway (it hung over the road after Megalo Station's first
# ramp) and its traffic
BASE_SCENERY = (0x1392, 0x13A6, 0x13A7, 0x13A9)


def nothing(model):
    """The model with every point in one place: nothing of it is drawn."""
    d = bytearray(model)
    p = 0
    while d[p:p + 4] != b"NGOB":
        p += 8 + struct.unpack_from("<I", d, p + 4)[0]
    lists, table = struct.unpack_from(">2I", d, 32 + struct.unpack_from(">I", d, p + 8)[0] + 24)
    for i in range(lists):
        at = 32 + struct.unpack_from(">I", d, 32 + table + 8 * i + 4)[0]
        kind, n, data = struct.unpack_from(">2HI", d, at)
        size = 12 if kind == 1 else 6
        d[32 + data:32 + data + size * n] = bytes(size * n)
    return bytes(d)


def no_sky(model):
    """The base stage's sky dome with every point in one place: the stage code needs a sky, nothing is drawn."""
    d = bytearray(model)
    p = 0
    while d[p:p + 4] != b"NGOB":
        p += 8 + struct.unpack_from("<I", d, p + 4)[0]
    lists, table = struct.unpack_from(">2I", d, 32 + struct.unpack_from(">I", d, p + 8)[0] + 24)
    for i in range(lists):
        at = 32 + struct.unpack_from(">I", d, 32 + table + 8 * i + 4)[0]
        kind, n, data = struct.unpack_from(">2HI", d, at)
        if kind != 1:
            raise ValueError("the base sky's points are not in floats")
        d[32 + data:32 + data + 12 * n] = struct.pack(">3f", 0, -3000.0, 0) * n
    return bytes(d)


def slots(files):
    """[(model, motion, material motion)] of a run of map files."""
    out = [tuple(files[i:i + 3]) for i in range(0, len(files), 3)]
    return [(materials(s[0]), motion.lighter(s[1])) + s[2:] for s in out if s[0]]


def build(args):
    zg_raw, base_raw, name = args
    zg, base = zg_groups(unpack(zg_raw)), riders_groups(unpack(base_raw))
    mapf = zg[0x64]
    area = boxes(mapf[2])
    chunks = slots(mapf[FIRST_CHUNK:])
    names = list(dict.fromkeys(ch for _, ch in area))     # one chunk per letter, in the boxes' order
    if len(chunks) < len(names):
        raise ValueError("%d map chunks but %d areas" % (len(chunks), len(names)))
    # Riders draws chunk 'A' + i with the areas before and after it; a lower storey (lower-case letter) would push the
    # next area out of that window, so it is drawn everywhere with the scenery and shares its storey's letter
    always, by_area, letters = slots(mapf[4:FIRST_CHUNK]) + chunks[len(names):], [], {}
    for ch, slot in zip(names, chunks):
        letters[ch] = ch.upper()
        (always if ch.islower() else by_area).append(slot)
    main_boxes = riders_boxes(area, letters, 80)
    pts, segs = zg_line(zg[0x457][0])
    things = list(zg_objects(zg[0x3E8][0]))
    surfaces = riders_surfaces(zg_collision(mapf[0]), (pts, segs), [o[3] for o in things if o[0] == 0],
                               [o[3] if o[0] in (0x870, 0x83E) else None for o in things if o[0] in WAITING], half_pipes(zg))
    ground = Ground(surfaces)
    main = lap(pts, segs)
    gaps = ground_gaps(ground, pts, main)
    rides = find_rides(zg, surfaces, pts, main, gaps, ground)
    surfaces[(ROAD, 0)].extend(surfaces.pop(TURN, ()))      # tubes, walls and ceilings with turned gravity
    steep = {t for typ, flags, tris in zg_collision(mapf[0]) if typ & 0xFF == RAMP and flags >> 24 == 4 for t in tris}
    for ps, _ in rides:                          # a jump ramp there would throw them aside before the ride has them
        at = [t for t in surfaces.get((RAMP, RAMP_KIND), ()) if min(math.dist(p, ps[0]) for p in t) < 45 and t not in steep]
        surfaces.setdefault((ROAD, 0), []).extend(at)
        if at:
            surfaces[(RAMP, RAMP_KIND)] = [t for t in surfaces[(RAMP, RAMP_KIND)] if t not in at]
    coll, nmesh, rising = write_collision({k: v for k, v in surfaces.items() if v}, line=(pts, segs, ramp_ways(zg)))
    course, length, nlines = riders_line(pts, segs)
    ai_pts, ai_segs = finer_corners(wide_corners(ground, between_storeys(ground, pts), main), segs, main)
    ai = riders_line(*keep_off_holes(ground, ai_pts, ai_segs, lap(ai_pts, ai_segs)), branches=False)[0]
    rails = riders_paths(zg[0x44E][0])
    parked = riders_paths(zg[0x44E][0], drop=3000.0)      # path groups must not be empty
    obj_boxes = boxes(zg[0x442][0])
    objects = list(zg_objects(zg[0x3E8][0]))
    springs = spring_rides(objects)
    walls = wall_rides(zg, ground, pts, segs, half_pipes(zg))
    sheets = Sheets(surfaces)
    driven = [driven_on(sheets, r[0], r[1]) for r in rides] + [b""] * len(springs)
    broken, breaks = breaking(zg, objects)
    extra, stage_pictures, waits, played, scenery_note = add_scenery(zg, objects, mapf[3], MODELS_MOST - len(by_area) - len(always))
    always += extra
    paths_file = ride_file(rides, springs, walls, way_back(ground, pts, main), wait_table(waits, rising) if waits else b"",
                           carried_ways(played, ground, pts, main), actor_table(played) if played else b"",
                           driven + [b""] * len(carried_ways(played, ground, pts, main)) + [driven_on(sheets, w[0], w[1]) for w in walls],
                           dive_ways(zg, ground, pts, segs, main), lift_ways(played, ground))
    split = any(g == 0xA2 for g, _ in base)               # split-screen files keep the map in 0xA0-0xA2
    g_always, g_second, g_map = (0xA0, 0xA1, 0xA2) if split else (0xA5, 0xA6, 0xA7)
    out, count = [], None
    for gid, files in base:
        if gid == g_second:
            continue
        if gid == g_always:
            files = [f for s in always for f in s]
        elif gid == g_map:
            files = [f for s in by_area for f in s] + [stage_pictures]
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
        elif gid == 0xC9:
            files = [paths_file]
        elif gid == 0xCB and half_pipes(zg):
            files = [path_file(pipe_ways(zg, ground))]
        elif gid in (0xC8, 0xCB, 0xCC):
            files = [parked]
        elif gid == 0xD2:
            files = [course]
        elif gid == 0xDC:
            files = [ai]
        elif gid == 0x82:
            if not zg.get(0xC8):                 # indoors, or the sky is part of the map
                out.append([gid, [no_sky(files[0])] + files[1:]])
                continue
            files = [materials(zg[0xC8][0], sky=True), zg[0xC8][1]]
        elif gid == 0x12E:
            files = intro_cameras(zg, files)
        elif gid == 0x131:
            made, count = riders_objects(files[0], objects, start_line(objects, pts, main), ground, breaks)
            files = [made] + files[1:]
        elif gid in BASE_SCENERY:
            files = [nothing(f) if f[:4] == b"NGIF" and b"NGOB" in f[:0x400] else f for f in files]
        look = zg.get(LOOKS.get(gid), ())
        if look and len(look) == len(files):
            files = [materials(f) if f[:4] == b"NGIF" and b"NGOB" in f[:0x400] else f for f in look]
        if gid == 0x83E:
            out += [[0x824, f] for f in broken]
        out.append([gid, files])
    raw = riders_archive(out)
    if waits:
        raw = place_waits(raw, waits, paths_file, coll)
    if played:
        raw = place_actors(raw, played, paths_file)
    note = "%s: %d map chunks + %d always, %d collision meshes, lap %.0f, %d lines, objects %s, %d bytes unpacked, no ground at %s, rides %s, wall rides %d, %s" % (
        name, len(by_area), len(always), nmesh, length, nlines,
        " ".join("%X:%d" % kv for kv in sorted(count.items())), len(raw),
        " ".join("%d+%d" % g for g in gaps) or "-",
        " ".join("%d" % sum(math.dist(p, q) for p, q in zip(r[0], r[0][1:])) for r in rides) or "-", len(walls), scenery_note)
    packed = compress(raw)
    if unpack(packed) != raw:
        raise ValueError("compression check failed")
    return name, packed, note


def camera_chunks(f):
    """Where the parts of a camera file begin."""
    at, out = 0, {}
    while at + 8 <= len(f):
        size = struct.unpack_from("<I", f, at + 4)[0]
        out.setdefault(f[at:at + 4], at)
        if not size:
            break
        at += 8 + size
    return out


def camera_moves(f):
    """A camera's motion as (last frame, function: frame -> (place, what it looks at)). Both kinds the games use: one that
    looks at a point, and one that is turned by angles."""
    at = camera_chunks(f)[b"NGMC"]
    kind, first, last, count, subs, _ = struct.unpack_from(">I2f2If", f, 0x20 + struct.unpack_from(">I", f, at + 8)[0])
    tracks = {}
    for i in range(count):
        what, _, _, _, _, _, _, keys, size, where = struct.unpack_from(">3I4f3I", f, 0x20 + subs + 40 * i)
        form = ">2f" if size == 8 else ">2h"
        tracks[what & ~0xFF] = [struct.unpack_from(form, f, 0x20 + where + size * k) for k in range(keys)]

    def value(what, t):
        keys = tracks[what]
        for (a, u), (b, v) in zip(keys, keys[1:]):
            if t <= b:
                return u + (v - u) * max(0.0, t - a) / (b - a)
        return keys[-1][1]

    def look(t):
        pos = [value(w, t) for w in (0x100, 0x200, 0x400)]
        if 0x40000 in tracks:
            return pos, [value(w, t) for w in (0x40000, 0x80000, 0x100000)]
        up, turn = (value(w, t) * math.pi / 32768 for w in (0x800, 0x1000))
        return pos, [pos[0] - 10 * math.sin(turn) * math.cos(up), pos[1] + 10 * math.sin(up),
                     pos[2] - 10 * math.cos(turn) * math.cos(up)]
    return last, look


CAMERA_STEPS, CAMERA_SPAN = 24, 60.0        # Zero Gravity shows each of them for two seconds: 60 frames of Riders' 30


def riders_camera(f, like):
    """A camera of Zero Gravity's course intro in the shape of one of Riders' own (`like`)."""
    last, look = camera_moves(f)
    angle = struct.unpack_from(">I", f, camera_chunks(f)[b"NGCA"] + 8 + 12)[0]
    keys = [(CAMERA_SPAN * k / CAMERA_STEPS, look(last * k / CAMERA_STEPS)) for k in range(CAMERA_STEPS + 1)]
    out = bytearray(like[:0x80])
    struct.pack_into(">I", out, 0x34, angle)
    struct.pack_into(">6f", out, 0x44, *keys[0][1][0], *keys[0][1][1])
    subs, end = [], (0.0, CAMERA_SPAN, 0.0, CAMERA_SPAN)
    for what, side, axis in ((0x101, 0, 0), (0x201, 0, 1), (0x401, 0, 2), (0x40001, 1, 0), (0x80001, 1, 1), (0x100001, 1, 2)):
        subs.append((what, 0x20002, *end, len(keys), 8, len(out) - 0x20))
        for t, pair in keys:
            out += struct.pack(">2f", t, pair[side][axis])
    for what, held in ((0x200012, 0), (0x10000012, angle)):
        subs.append((what, 0x20004, *end[:3], 0.0, 1, 4, len(out) - 0x20))
        out += struct.pack(">2H", 0, held)
    table = len(out)
    points = [0x44]
    for s in subs:
        points.append(len(out) - 0x20 + 36)
        out += struct.pack(">2I", *s[:2]) + bytes(4) + struct.pack(">4f3I", *s[2:])
    head = len(out)
    out += struct.pack(">I2f2If", 0x10010002, 0.0, CAMERA_SPAN, len(subs), table - 0x20, 30.0)
    points.append(head - 0x20 + 16)
    out += bytes(-len(out) % 32)
    struct.pack_into("<I", out, 0x74, len(out) - 0x78)
    struct.pack_into(">I", out, 0x78, head - 0x20)
    struct.pack_into(">2I", out, 0x10, len(out) - 0x20, len(out))
    old = camera_chunks(like)[b"NOF0"]
    tail = bytearray(like[old:])
    struct.pack_into(">I", tail, 8, len(points))
    struct.pack_into(">%dI" % len(points), tail, 16, *points)
    return bytes(out + tail)


def intro_cameras(zg, files):
    """The six cameras of the course intro. Riders and Zero Gravity do the same: two flights over the course, then one
    camera round the player (for each of two players; three and more get the course's third one, which stays Riders' kind)."""
    own = zg.get(0x12C, ())
    if len(own) != 3 or len(files) < 6:
        return files
    made = [riders_camera(f, files[0]) for f in own]
    return [made[0], made[1], made[1], made[1], made[2], made[2]] + files[6:]


def riders_song(b):
    """A song of Zero Gravity (ADX, header version 4) with the version 3 header of Riders' own: the sound is the same."""
    start = struct.unpack_from(">H", b, 2)[0]
    if b[:2] != b"\x80\0" or b[0x12] != 4:
        return b
    loop = struct.unpack_from(">2H5I", b, 0x20) if start > 0x3A else None
    out = bytearray(b)
    out[0x12] = 3
    out[0x14:start - 2] = bytes(start - 2 - 0x14)
    if loop and loop[2] == 1:
        struct.pack_into(">2H5I", out, 0x14, *loop)
    return bytes(out)


def song_file(zg_data, name):
    """A song from the disc's second part, or None when it is not there."""
    cvm = os.path.join(zg_data, "files", "Image2.cvm")
    where = cvm_listing(cvm) if os.path.exists(cvm) else {}
    if name not in where:
        return None
    with open(cvm, "rb") as f:
        f.seek(where[name][0])
        return riders_song(f.read(where[name][1]))


MENU_SONGS = {"B10_SELECT.ADX": "Zero Gravity menu.adx", "B11_OPTION.ADX": "Zero Gravity options.adx",
              "B20_WII_NET_RANK.ADX": "Zero Gravity rankings.adx"}


def menu_music(zg_data, out):
    """A music pack: Zero Gravity's menu songs, one at random at the title and in the menus instead of the game's own."""
    for menu in ("Title screen", "Main menu"):
        folder = os.path.join(out, "music", menu)
        os.makedirs(folder, exist_ok=True)
        for name, title in MENU_SONGS.items():
            song = song_file(zg_data, name)
            if song:
                with open(os.path.join(folder, title), "wb") as f:
                    f.write(song)
        with open(os.path.join(folder, "music.ini"), "w", encoding="utf-8", newline="\n") as f:
            f.write("shuffle = on\noriginal = off\n")
    folder = os.path.join(out, "stages")             # the stages' music in its versions (runtime/src/zg_song.c)
    os.makedirs(folder, exist_ok=True)
    for k in range(1, 9):
        for letter in "xabcdef":
            song = song_file(zg_data, "B%02d%s.ADX" % (k, letter.upper()))
            if song:
                with open(os.path.join(folder, "B%02d%s.adx" % (k, letter)), "wb") as f:
                    f.write(song)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("zg_data")
    ap.add_argument("riders_iso")
    ap.add_argument("out")
    ap.add_argument("--track", type=int, default=1, help="Zero Gravity course number (default 1)")
    ap.add_argument("--slot", type=int, default=1, help="Riders track it replaces (default 1)")
    ap.add_argument("--name", default="")
    ap.add_argument("--check", action="store_true", help="only the first stage file, and only its report")
    ap.add_argument("--menu-music", action="store_true", help="no course: a music pack with the menu songs")
    a = ap.parse_args()
    if a.menu_music:
        menu_music(a.zg_data, a.out)
        return
    cvm = os.path.join(a.zg_data, "files", "Image1.cvm")
    where = cvm_listing(cvm)

    def zg_file(name):
        off, size = where[name]
        with open(cvm, "rb") as f:
            f.seek(off)
            return f.read(size)
    zg_raw = zg_file("%02d_1V.P" % a.track)
    jobs = [(zg_raw, riders_file(a.riders_iso, "%d%s" % (a.slot, s)), "%d%s" % (a.slot, s)) for s in ("", "M", "V")]
    if a.check:
        print("course %d" % a.track, build(jobs[0])[2])
        return
    os.makedirs(os.path.join(a.out, "files"), exist_ok=True)
    with ProcessPoolExecutor(3) as ex:
        for name, packed, note in ex.map(build, jobs):
            with open(os.path.join(a.out, "files", name), "wb") as f:
                f.write(packed)
            print(note, "(%d packed)" % len(packed))
    pts, segs = zg_line(zg_groups(unpack(zg_raw))[0x457][0])
    frame = map_frame(pts, segs)
    for s in "EJ":
        with open(os.path.join(a.out, "files", "%dT%s" % (a.slot, s)), "wb") as f:
            f.write(map_file(riders_file(a.riders_iso, "%dT%s" % (a.slot, s)), zg_file("G2S%02d%s.P" % (a.track, s)),
                             frame, pts, segs))
    song = song_file(a.zg_data, "B%02dM.ADX" % ((a.track - 1) % 8 + 1))    # two courses share a song, as in Riders
    if song:
        with open(os.path.join(a.out, "song.adx"), "wb") as f:
            f.write(song)
    jumps = ramp_jumps(a.zg_data, zg_collision(zg_groups(unpack(zg_raw))[0x64][0]))
    if jumps:
        with open(os.path.join(a.out, "jumps.txt"), "w", encoding="utf-8", newline="\n") as f:
            f.write(jumps)
    dive = dive_line(zg_groups(unpack(zg_raw)))
    if dive:
        with open(os.path.join(a.out, "diveline.txt"), "w", encoding="utf-8", newline="\n") as f:
            f.write(dive)
    things = list(zg_objects(zg_groups(unpack(zg_raw))[0x3E8][0]))
    grid = start_grid(things, start_line(things, pts, lap(pts, segs))[0])
    grid = "grid = " + " ".join("%.1f %.1f %.1f" % (o[3][0], o[3][1] - 0.65, o[3][2]) for o in grid) + "\n" if grid else ""
    with open(os.path.join(a.out, "mod.ini"), "w", encoding="utf-8", newline="\n") as f:
        lowest = min(p[1] for typ, _, tris in zg_collision(zg_groups(unpack(zg_raw))[0x64][0]) for t in tris for p in t
                     if typ & 0xFF in (ROAD, ROUGH, RAMP))
        f.write("[mod]\nname = %s\ntype = stages\ngame = GXEE8P\nzg_course = %d\n%sfall_height = %.0f\n"
                "map_frame = %.2f %.2f %.2f %.2f\n%s" % (a.name or "Zero Gravity course %d" % a.track, a.track, ("jumps = jumps.txt\n" if jumps else "") + ("diveline = diveline.txt\n" if dive else "") + ("song = song.adx\n" if song else "") + "song_set = B%02d\n" % ((a.track - 1) % 8 + 1), lowest - 40, *frame, grid))


if __name__ == "__main__":
    main()
