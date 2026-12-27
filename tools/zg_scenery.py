"""The objects of a Zero Gravity course as Riders map models (used by zg_build_track.py): what stands there (lights at the
rails' ends, signs, lamps, furniture, parked cars) in one model, what drives a route in a second one with a motion.

Both games use the same Ninja model format (docs/notes/zg-tracks.md). A part keeps its material and pictures; its points
are written new, moved to the object's place. Standard library only."""
import math
import struct

NODE_PIECE = 0x002001C6                            # a loose piece of a broken object
NODE_MESH, NODE_ROOT = 0x002001C7, 0x000001CF       # clip box; the root carries no meshes
SPEED = 60.0 / 216.0                                # units a second for a speed of 1 km/h
MOTION_FPS = 30.0


def rotation(deg):
    """Row vectors: about Z, then X, then Y."""
    x, y, z = (math.radians(a) for a in deg)
    cx, sx, cy, sy, cz, sz = math.cos(x), math.sin(x), math.cos(y), math.sin(y), math.cos(z), math.sin(z)
    rz = ((cz, sz, 0), (-sz, cz, 0), (0, 0, 1))
    rx = ((1, 0, 0), (0, cx, sx), (0, -sx, cx))
    ry = ((cy, 0, -sy), (0, 1, 0), (sy, 0, cy))

    def mul(a, b):
        return tuple(tuple(sum(a[i][k] * b[k][j] for k in range(3)) for j in range(3)) for i in range(3))
    return mul(mul(rz, rx), ry)


def placed(p, rot, scale, pos):
    q = [p[i] * scale[i] for i in range(3)]
    return tuple(sum(q[k] * rot[k][j] for k in range(3)) + pos[j] for j in range(3))


def parts(model):
    """[(mesh set type, material 0x70 bytes, picture number, [((x, y, z), rgba, (u, v)) x 3 per triangle])]"""
    p = 0
    while model[p:p + 4] != b"NGOB":
        p += 8 + struct.unpack_from("<I", model, p + 4)[0]
    d = model[32:]

    def u32(o):
        return struct.unpack_from(">I", d, o)[0]
    head = struct.unpack_from(">I", model, p + 8)[0]
    nmat, pmat, _nv, pvtx, _np, pprim, _nn, _dep, _pn, _nm, nsub, psub = struct.unpack_from(">12I", d, head + 16)
    out = []
    for i in range(nsub):
        kind, count, sets = struct.unpack_from(">3I", d, psub + 20 * i)
        for k in range(count):
            _node, _mtx, mat, vl, pl = struct.unpack_from(">5I", d, sets + 36 * k + 16)
            mtype, m = struct.unpack_from(">2I", d, pmat + 8 * mat)
            if mtype == 0x1FFFF:
                continue                             # no picture
            if u32(pprim + 8 * pl) == 0:     # plain strips: u16 lengths, then u16 numbers for each list there is
                _flags, strips, lens, at = struct.unpack_from(">4I", d, u32(pprim + 8 * pl + 4))
                lists = [struct.unpack_from(">2HI", d, u32(pvtx + 8 * vl + 4) + 8 * s) for s in range(4)]
                have = [s for s in range(4) if lists[s][2]]
                tris = []
                if lists[0][0] == 1 and lists[3][0] in (0, 2):
                    for n in struct.unpack_from(">%dH" % strips, d, lens):
                        vs = []
                        for j in range(n):
                            e = dict(zip(have, struct.unpack_from(">%dH" % len(have), d, at)))
                            at += 2 * len(have)
                            c = lists[2][2] + 4 * e.get(2, 0)
                            vs.append((struct.unpack_from(">3f", d, lists[0][2] + 12 * e[0]),
                                       tuple(d[c:c + 4]) if 2 in e else (235, 235, 235, 255),
                                       tuple(v / 256.0 for v in struct.unpack_from(">2h", d, lists[3][2] + 4 * e[3])) if 3 in e
                                       else (0.0, 0.0)))
                        tris += [(vs[j], vs[j + 1], vs[j + 2]) if j % 2 == 0 else (vs[j + 1], vs[j], vs[j + 2])
                                 for j in range(n - 2)]
                out.append((kind, bytes(d[m:m + 0x70]), u32(m + 0x60), tris))
                continue
            _flags, dl, size = struct.unpack_from(">3I", d, u32(pprim + 8 * pl + 4))
            slots = [struct.unpack_from(">2HI", d, u32(pvtx + 8 * vl + 4) + 8 * s) for s in range(4)]
            lo, hi = struct.unpack_from(">I", d, dl + 2)[0], struct.unpack_from(">I", d, dl + 8)[0]
            attrs = [(s, lo >> b & 3) for s, b in ((0, 9), (1, 11), (2, 13)) if lo >> b & 3]
            attrs += [(3 + t, hi >> 2 * t & 3) for t in range(4) if hi >> 2 * t & 3]

            def corner(e):
                f, _, at = slots[0]
                if f == 1:
                    pos = struct.unpack_from(">3f", d, at + 12 * e[0])
                else:
                    pos = tuple(v / 4.0 ** (f - 2) for v in struct.unpack_from(">3h", d, at + 6 * e[0]))
                col = tuple(d[slots[2][2] + 4 * e[2]:slots[2][2] + 4 * e[2] + 4]) if 2 in e and slots[2][2] else \
                    (235, 235, 235, 255)
                uv = (0.0, 0.0)
                if 3 in e and slots[3][2]:
                    uv = tuple(v / 256.0 for v in struct.unpack_from(">2h", d, slots[3][2] + 4 * e[3])) \
                        if slots[3][0] == 2 else struct.unpack_from(">2f", d, slots[3][2] + 8 * e[3])
                return pos, col, uv
            o, tris = dl + 21, []
            while o < dl + size and d[o] & 0xF8 in (0x90, 0x98):
                op, n = d[o] & 0xF8, struct.unpack_from(">H", d, o + 1)[0]
                o += 3
                vs = []
                for _ in range(n):
                    e = {}
                    for s, w in attrs:
                        e[s] = struct.unpack_from(">H", d, o)[0] if w == 3 else d[o]
                        o += 2 if w == 3 else 1
                    vs.append(corner(e))
                if op == 0x90:
                    tris += [tuple(vs[j:j + 3]) for j in range(0, n - 2, 3)]
                else:
                    tris += [(vs[j], vs[j + 1], vs[j + 2]) if j % 2 == 0 else (vs[j + 1], vs[j], vs[j + 2])
                             for j in range(n - 2)]
            out.append((kind, bytes(d[m:m + 0x70]), u32(m + 0x60), tris))
    return out


def pictures(b):
    """[(name, blob)] of a picture archive."""
    n = struct.unpack_from(">H", b, 0)[0]
    offs = struct.unpack_from(">%dI" % n, b, 4)
    p = 4 + 4 * n + (n if b[3] else 0)
    names = b[p:min(offs)].split(b"\0")[:n]
    out = []
    for i, o in enumerate(offs):
        q = b.index(b"GVRT", o)
        out.append((names[i], bytes(b[q - 16:q + 8 + struct.unpack_from("<I", b, q + 4)[0]])))
    return out


def picture_archive(items):
    head = struct.pack(">HBB", len(items), 0, 1) + bytes(4 * len(items)) + b"\x11" * len(items)
    out = bytearray(head + b"".join(n + b"\0" for n, _ in items))
    for i, (_, blob) in enumerate(items):
        out += bytes(-len(out) % 32)
        struct.pack_into(">I", out, 4 + 4 * i, len(out))
        out += blob
    return bytes(out) + bytes(-len(out) % 32)


class Writer:
    def __init__(self):
        self.b, self.ptrs = bytearray(b"NGOB" + bytes(12)), []

    def align(self, n):
        self.b += bytes(-len(self.b) % n)
        return len(self.b)

    def put(self, fmt, *v):
        at = len(self.b)
        self.b += struct.pack(">" + fmt, *v)
        return at

    def ptr(self, at, target):
        """A pointer field at `at`: relative to the chunk's start, noted in the list of pointers."""
        struct.pack_into(">I", self.b, at, target)
        self.ptrs.append(at)


def write_model(nodes, names=None, pieces=False, ball=None):
    """nodes: [(place or None, [(kind, material, picture, tris)])]; place = where a moving node starts (its points are
    around its own origin). names: the picture names of an object's own model; pieces: every node is thrown about by
    the game; ball: (middle, radius) in the head instead of the real ones. Returns the model file."""
    w, meshes, at_node = Writer(), [], []
    for k, (_, ps) in enumerate(nodes):
        joined = {}
        for kind, mat, pic, tris in ps:              # the same material in one mesh
            joined.setdefault((kind, mat, pic), []).extend(tris)
        for key, tris in joined.items():
            for i in range(0, len(tris), 9000):
                meshes.append((k, *key, tris[i:i + 9000]))
    lists, prims, info = [], [], []
    for k, kind, mat, pic, tris in meshes:
        pos, col, uv, idx = {}, {}, {}, []
        for t in tris:
            for p, c, q in t:
                kq = tuple(max(-32768, min(32767, round(v * 256))) for v in q)
                idx.append((pos.setdefault(tuple(round(v, 3) for v in p), len(pos)), col.setdefault(c, len(col)),
                            uv.setdefault(kq, len(uv))))
        w.align(32)
        a = [len(w.b)]
        for p in pos:
            w.put("3f", *p)
        a.append(len(w.b))
        for c in col:
            w.put("4B", *c)
        a.append(len(w.b))
        for q in uv:
            w.put("2h", *q)
        dl = w.align(32)
        w.b += bytes.fromhex("085000006600086000000003100000100800000011")
        w.put("BH", 0x91, len(idx))
        for e in idx:
            w.put("3H", *e)
        w.align(32)
        size = len(w.b) - dl
        s = w.put("HHI", 1, len(pos), 0)
        w.ptr(s + 4, a[0])
        w.put("HHI", 0, 0, 0)
        c = w.put("HHI", 1, len(col), 0)
        w.ptr(c + 4, a[1])
        c = w.put("HHI", 2, len(uv), 0)
        w.ptr(c + 4, a[2])
        w.b += bytes(24)
        lists.append(s)
        s = w.put("4I", 0x00E1002A, 0, size, 0)
        w.ptr(s + 4, dl)
        prims.append(s)
        lo = [min(p[i] for p in pos) for i in range(3)]
        hi = [max(p[i] for p in pos) for i in range(3)]
        mid = [(lo[i] + hi[i]) / 2 for i in range(3)]
        info.append((mid, max(math.dist(mid, p) for p in pos), lo, hi))
        at_node.append(k)
    mats = []
    for _, _, mat, pic, _ in meshes:
        m = bytearray(mat)
        struct.pack_into(">I", m, 0, struct.unpack_from(">I", m, 0)[0] & 0xFFFFFFDF | 0x103)
        struct.pack_into(">I", m, 0x60, pic)
        mats.append(len(w.b))
        w.b += m
    tables = []
    for kind, items in ((0x3FFFF, mats), (1, lists), (4, prims)):
        tables.append(len(w.b))
        for i in items:
            e = w.put("II", kind, 0)
            w.ptr(e + 4, i)
    lo = [min(i[2][k] + (nodes[n][0] or (0, 0, 0))[k] for i, n in zip(info, at_node)) for k in range(3)]
    hi = [max(i[3][k] + (nodes[n][0] or (0, 0, 0))[k] for i, n in zip(info, at_node)) for k in range(3)]
    mid = [(lo[k] + hi[k]) / 2 for k in range(3)]
    rad = math.dist(lo, hi) / 2 + 1
    node_at = len(w.b)

    def node(flags, mtx, parent, child, sibling, t, c, r, half):
        w.put("I4h", flags, mtx, parent, child, sibling)
        w.put("3f3i3f", *t, 0, 0, 0, 1, 1, 1)
        w.put("12f", 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0)
        w.put("4fI3f", *c, r, 0, *half)
    node(NODE_ROOT, -1, -1, 1, -1, (0, 0, 0), mid, rad, [(hi[k] - lo[k]) / 2 for k in range(3)])
    for n, (place, _) in enumerate(nodes):
        own = [i for i, k in zip(info, at_node) if k == n]
        a = [min(i[2][k] for i in own) for k in range(3)]
        b = [max(i[3][k] for i in own) for k in range(3)]
        c = [(a[k] + b[k]) / 2 for k in range(3)]
        moving = place is not None                   # never clipped: the box would stay where it started
        node(NODE_PIECE if pieces else NODE_ROOT if moving else NODE_MESH, n, 0, -1, n + 2 if n + 1 < len(nodes) else -1, place or (0, 0, 0), c,
             0.0 if moving else math.dist(a, b) / 2 + 0.5, [(b[k] - a[k]) / 2 + 0.5 for k in range(3)])
    sets = []
    for kind in sorted({m[1] for m in meshes}, key=lambda q: (q & 0xF == 2, q)):
        own = [i for i, m in enumerate(meshes) if m[1] == kind]
        s = len(w.b)
        for i in own:
            w.put("4f5I", *info[i][0], info[i][1], at_node[i] + 1, at_node[i], i, i, i)
        t = len(w.b)
        for i in own:
            w.put("I", meshes[i][3])
        sets.append((kind, len(own), s, t))
    sub_at = len(w.b)
    for kind, n, s, t in sets:
        e = w.put("5I", kind, n, 0, n, 0)
        w.ptr(e + 8, s)
        w.ptr(e + 16, t)
    n = len(meshes)
    if ball:
        mid, rad = ball
    head = w.put("4f15I", *mid, rad, n, 0, n, 0, n, 0, len(nodes) + 1, 2, 0, len(nodes), len(sets), 0,
                 len({m[3] for m in meshes}), 0, 0)
    for off, target in ((0x14, tables[0]), (0x1C, tables[1]), (0x24, tables[2]), (0x30, node_at), (0x3C, sub_at)):
        w.ptr(head + off, target)
    struct.pack_into(">I", w.b, 8, head)
    return container(w, b"NGOB", names)


def container(w, tag, names=None):
    w.align(32)
    struct.pack_into("<I", w.b, 4, len(w.b) - 8)
    first, ptrs = b"", list(w.ptrs)
    if names is not None:                            # an object's model names its pictures itself
        n, text, at = len(names), b"", 0x10 + 20 * len(names) + 8
        body = bytearray()
        for k, name in enumerate(names):
            body += struct.pack(">IIIII", 0, at + len(text), 0x00050001, 0, 0)
            text += name + b".gvr\0"
        body = struct.pack(">II", 0x10 + 20 * n, 0) + body + struct.pack(">II", n, 0x10) + text
        body += bytes(-(len(body) + 8) % 32)
        first = b"NGTL" + struct.pack("<I", len(body)) + body
        for p in ptrs + [8]:                         # everything after it moves back
            struct.pack_into(">I", w.b, p, struct.unpack_from(">I", w.b, p)[0] + len(first))
        ptrs = [0x14 + 20 * k for k in range(n)] + [0x14 + 20 * n] + [p + len(first) for p in ptrs]
    nof = b"NOF0" + bytes(4) + struct.pack(">II", len(ptrs), 0) + b"".join(struct.pack(">I", p) for p in sorted(ptrs))
    nof = bytearray(nof + bytes(-len(nof) % 32))
    struct.pack_into("<I", nof, 4, len(nof) - 8)
    end = b"NEND" + struct.pack("<I", 24) + bytes(24)
    size = len(first) + len(w.b)
    head = b"NGIF" + struct.pack("<I", 24) + struct.pack(">6I", 2 if first else 1, 0x20, size, 0x20 + size, len(nof), 1)
    return head + first + bytes(w.b) + bytes(nof) + end


def cut(tris, axis, at):
    """(below, above): triangles cut along a plane, their colours and picture places in between."""
    low, high = [], []
    for t in tris:
        for keep, out in ((lambda v: v <= at, low), (lambda v: v >= at, high)):
            poly = []
            for a, b in zip(t, t[1:] + t[:1]):
                u, v = a[0][axis], b[0][axis]
                if keep(u):
                    poly.append(a)
                if (u < at < v) or (v < at < u):
                    f = (at - u) / (v - u)
                    poly.append(tuple(tuple(p + (q - p) * f for p, q in zip(x, y)) for x, y in zip(a, b)))
            poly = [(p, tuple(int(round(k)) for k in c), q) for p, c, q in poly]
            out += [[poly[0], poly[i], poly[i + 1]] for i in range(1, len(poly) - 1)]
    return low, high


# The game's own ball in front of a breaking thing comes from the model's: its radius x 0.4 and 5.5 lower on Metal City's
# place (table 819EF800, one row per track). Ice Factory's door, 21 wide, has one of 10.
BALL_SCALE, BALL_LOWER = 0.4, 5.5


def breakable(model, pictures_file, size, across=8, up=4):
    """An object of Riders that breaks: [whole model, pictures, model in pieces, pictures]."""
    names = [n for n, _ in pictures(pictures_file)]
    ps = [(kind, mat, pic, [[(tuple(p[i] * size[i] for i in range(3)), c, q) for p, c, q in t] for t in tris])
          for kind, mat, pic, tris in parts(model)]
    every = [v[0] for p in ps for t in p[3] for v in t]
    lo, hi = ([f(v[i] for v in every) for i in range(3)] for f in (min, max))
    pieces, rest = [], ps
    for i in range(across):
        column, later = [], []
        for kind, mat, pic, tris in rest:
            a, b = cut(tris, 0, lo[0] + (hi[0] - lo[0]) * (i + 1) / across) if i < across - 1 else (tris, [])
            column.append((kind, mat, pic, a))
            later.append((kind, mat, pic, b))
        rest = later
        for j in range(up):
            cell, later = [], []
            for kind, mat, pic, tris in column:
                a, b = cut(tris, 1, lo[1] + (hi[1] - lo[1]) * (j + 1) / up) if j < up - 1 else (tris, [])
                cell.append((kind, mat, pic, a))
                later.append((kind, mat, pic, b))
            column = later
            own = [v[0] for p in cell for t in p[3] for v in t]
            if own:
                mid = tuple((min(v[k] for v in own) + max(v[k] for v in own)) / 2 for k in range(3))
                pieces.append((mid, [(kind, mat, pic, [[(tuple(p[k] - mid[k] for k in range(3)), c, q) for p, c, q in t]
                                                       for t in tris]) for kind, mat, pic, tris in cell if tris]))
    # a ball that stands 6 out in the middle of the front (+Z) and still 2 at the edges, so nobody slips past
    half = (hi[0] - lo[0]) / 2
    r = min(26.0, max(half, (half * half + 16) / 8))
    ball = ((lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2 - r / 4 + BALL_LOWER, (lo[2] + hi[2]) / 2 - (r - 6)), r / BALL_SCALE
    return [write_model([(None, ps)], names, ball=ball), pictures_file, write_model(pieces, names, pieces=True), pictures_file]


def write_motion(tracks, frames):
    """tracks: per node [(frame, (x, y, z), yaw in degrees)] -> a looping motion."""
    w = Writer()
    w.b = bytearray(b"NGMO" + bytes(12))
    subs = []
    for n, keys in enumerate(tracks):
        for axis, kind in enumerate((0x101, 0x201, 0x401)):
            at = len(w.b)
            for f, p, _ in keys:
                w.put("ff", f, p[axis])
            subs.append((kind, n + 1, len(keys), 8, at))
        at = len(w.b)
        for f, _, yaw in keys:
            w.put("Hh", int(f), int(yaw / 360 * 65536 + 32768) % 65536 - 32768)
        subs.append((0x1012, n + 1, len(keys), 4, at))
    first = len(w.b)
    for kind, node, n, size, at in subs:
        e = w.put("3I4f3I", kind, 0x20002, node, 0, frames, 0, frames, n, size, 0)
        w.ptr(e + 36, at)
    head = w.put("I2f2If2I", 0x10040001, 0, frames, len(subs), 0, MOTION_FPS, 0, 0)
    w.ptr(head + 16, first)
    struct.pack_into(">I", w.b, 8, head)
    return container(w, b"NGMO")


def drive(path, speed, share, frames):
    """Keys of one vehicle on a route: `share` (0-1) of the way ahead at the start, the route again and again."""
    legs = [math.dist(a, b) for a, b in zip(path, path[1:])]
    length = sum(legs)
    laps = max(1, round(frames / MOTION_FPS * speed * SPEED / length))

    def at(d):
        d = min(max(d, 0.0), length)
        for a, b, ln in zip(path, path[1:], legs):
            if d <= ln:
                t = d / ln if ln else 0
                return tuple(a[k] + (b[k] - a[k]) * t for k in range(3)), math.degrees(math.atan2(b[0] - a[0], b[2] - a[2]))
            d -= ln
        a, b = path[-2:]
        return tuple(b), math.degrees(math.atan2(b[0] - a[0], b[2] - a[2]))
    keys, f, step = [], 0, max(2, int(frames / max(12, laps * length / 14)))
    while f <= frames:
        turn = (share + laps * f / frames) % 1.0
        nxt = (share + laps * min(f + step, frames) / frames) % 1.0
        keys.append((f, *at(turn * length)))
        if nxt < turn and f + step < frames:         # the end of the route: on from its beginning, within a frame
            g = f + int((1 - turn) / laps * frames)
            if f < g < f + step - 1:
                keys.append((g, *at(length)))
                keys.append((g + 1, *at(0)))
        f += step
    if keys[-1][0] < frames:
        keys.append((frames, *at(((share + laps) % 1.0) * length)))
    out, last = [], None                             # turns the short way round
    for f, p, yaw in keys:
        if last is not None:
            while yaw - last > 180:
                yaw -= 360
            while yaw - last < -180:
                yaw += 360
        out.append((f, p, yaw))
        last = yaw
    return out
