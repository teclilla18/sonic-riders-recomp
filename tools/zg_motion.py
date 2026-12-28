"""What moves by itself on a Zero Gravity course, as Riders map models (used by zg_build_track.py): machines, fans, gears,
running signs, doors that open and ramps that rise.

The models keep their own joints, motions and material motions. Every object of a stage goes into a few big models, one
per length of motion (a map model has one motion file): the shapes are there once, each place has only joints of its own.
Doors and ramps wait for the racers: a model of its own each, whose joints runtime/src/extra_stages.c sets every step from
a table (`moves`). Standard library only."""
import math
import struct

import zg_scenery as scenery

MOTION_FPS = 30.0
LOOP = 0x10040001                 # a motion that starts again at its end
JOINT = 0x00000188                # no box of its own to be left out by; see _flags
KNOCK, CARRY, TRUCK = 1, 2, 3               # what the runtime does with a thing of its own joint (actors)
DOOR, FLY, NEAR = 1, 2, 3         # opens for everyone and closes again; for Fly types; once for everyone near


def _chunk(f, tags):
    p = 0
    while f[p:p + 4] not in tags:
        p += 8 + struct.unpack_from("<I", f, p + 4)[0]
        if p >= len(f) or not f[p:p + 4].strip(b"\0"):
            return None
    return p


KINDS = (b"NGOB", b"NGMO", b"NGMA", b"NGMM", b"NGML", b"NGMC")


def holds(f):
    """What a file holds: its chunk's name (b"NGOB" = a model), or None."""
    at = _chunk(f, KINDS) if f[:4] == b"NGIF" else None
    return None if at is None else bytes(f[at:at + 4])


def sets(files):
    """[(model, pictures, motion, material motion)]: one per variant."""
    out, i = [], 0
    while i < len(files):
        if holds(files[i]) == b"NGOB":
            model, pics, move, shine = files[i], b"", b"", b""
            i += 1
            while i < len(files) and holds(files[i]) != b"NGOB":
                f = files[i]
                if f[:4] != b"NGIF":
                    if f and not pics:
                        pics = f
                elif holds(f) == b"NGMO" and not move:
                    move = f
                elif holds(f) == b"NGMA" and not shine:
                    shine = f
                i += 1
            out.append((model, pics, move, shine))
        else:
            i += 1
    return out


def length(f):
    """(first frame, last frame, frames a second) of a motion."""
    h = struct.unpack_from(">I", f, _chunk(f, (b"NGMO", b"NGMA")) + 8)[0]
    a, b, _, _, fps = struct.unpack_from(">2f2If", f, 32 + h + 4)
    return a, b, fps


def _body(f):
    """(everything the pointers count in, the places of the pointers) of a file."""
    size, at, _ = struct.unpack_from(">3I", f, 16)
    n = struct.unpack_from(">I", f, at + 8)[0]
    return f[32:32 + size], struct.unpack_from(">%dI" % n, f, at + 16)


def _take(w, f):
    """Copies a file's body into a writer; returns where it is."""
    body, places = _body(f)
    base = w.align(32)
    w.b += body
    for p in places:
        w.ptr(base + p, struct.unpack_from(">I", body, p)[0] + base)
    return base


def _u32(w, at, n=1):
    v = struct.unpack_from(">%dI" % n, w.b, at)
    return v if n > 1 else v[0]


def _flags(place, angles, size):
    """A joint's flags say what it does not do: 1 no place, 2 and 0x40 no angles, 4 no size. The game trusts them."""
    return JOINT | (0 if any(place) else 1) | (0 if any(angles) else 0x42) | (4 if tuple(size) == (1, 1, 1) else 0)


def _turns(rot, size):
    """[(place, angles in 1/65536, size)] of joints one in another, the innermost first: about Z, then X, then Y."""
    a = [int(round(v / 360 * 65536)) for v in rot]
    out = [((0, 0, a[2]), tuple(size))]
    if a[0] % 65536:
        out.append(((a[0], 0, 0), (1, 1, 1)))
    if a[1] % 65536:
        out.append(((0, a[1], 0), (1, 1, 1)))
    return out


def _again(w, s, times, frames):
    """A row of a motion in a writer, played `times` times over: a new row of keys behind the old ones."""
    s = bytearray(s)
    if times > 1:
        what = struct.unpack_from(">I", s, 0)[0]
        count, size, at = struct.unpack_from(">3I", s, 28)
        old, new = bytes(w.b[at:at + count * size]), bytearray()
        for k in range(times):
            for i in range(count):
                key = bytearray(old[size * i:size * (i + 1)])
                if what & 2:
                    struct.pack_into(">H", key, 0, struct.unpack_from(">H", key, 0)[0] + int(k * frames))
                else:
                    struct.pack_into(">f", key, 0, struct.unpack_from(">f", key, 0)[0] + k * frames)
                new += key
        struct.pack_into(">3I", s, 28, count * times, size, w.align(4))
        w.b += new
        struct.pack_into(">2f", s, 16, 0.0, times * frames)
        struct.pack_into(">f", s, 24, times * frames)
    return s


def join(groups, most):
    """{(first frame, last, a second): things} with at most `most` groups: two lengths go into one that both fit into."""
    rows, groups = groups, {}
    for (first, last, fps), v in rows.items():        # 1999 frames go as 2000 when there are too many: the last one stays for two
        even = 10 * math.ceil(last / 10)
        groups.setdefault((first, float(even) if len(rows) > most and last > 200 and even - last <= last / 500 else last, fps), []).extend(v)
    while len(groups) > max(1, most):
        best = None
        for a in groups:
            for b in groups:
                if a < b and a[0] == b[0] == 0 and a[2] == b[2] and a[1] == int(a[1]) and b[1] == int(b[1]):
                    n = math.lcm(int(a[1]), int(b[1]))
                    best = min(best or (1e9,), (n, a, b))
        if not best or best[0] > 7200:
            break
        n, a, b = best
        groups.setdefault((0.0, float(n), a[2]), [])
        for k in {a, b} - {(0.0, float(n), a[2])}:
            groups[0.0, float(n), a[2]] += groups.pop(k)
    return groups


def together(things, frames=None, clip=False, free=None):
    """things: [((model, pictures, motion, material motion), {picture number: number in the stage's}, [(place, degrees, size)])]
    -> (model, motion, material motion) files. frames = (first, last, a second) of all of them.
    free: a list that gets one joint for each place, on its own and without angles, for the runtime to move."""
    w = scenery.Writer()
    mo, ma = scenery.Writer(), scenery.Writer()
    mo.b[:4], ma.b[:4] = b"NGMO", b"NGMA"
    mats, lists, prims, joints, meshes, pics = [], [], [], [], {}, []
    turn, shine = [], []
    joints.append([JOINT | 0x47, -1, -1, -1, -1, (0, 0, 0), (0, 0, 0), (1, 1, 1), None, (0, 0, 0), 0.0, (0, 0, 0)])
    matrices = 0
    for (model, _, move, material), renumber, places in things:
        base = _take(w, model)
        # the head's place counts from the body's start like every pointer
        h = base + struct.unpack_from(">I", model, _chunk(model, (b"NGOB",)) + 8)[0]
        nmat, pmat, nvtx, pvtx, nprim, pprim, nnode, _depth, pnode, _nmtx, nsub, psub = _u32(w, h + 16, 12)
        m0, v0, p0 = len(mats), len(lists), len(prims)
        for i in range(nmat):
            kind, at = _u32(w, pmat + 8 * i, 2)
            mats.append((kind, at))
            if kind == 0x1FFFF:
                continue
            flags = _u32(w, at)
            struct.pack_into(">I", w.b, at, flags & 0xFFFFFFDF | 0x103 if flags & 0x20 or not flags & 0x100 else flags)
            for t in range(bin(kind >> 17).count("1")):
                old = _u32(w, at + 0x60 + 0x14 * t)
                struct.pack_into(">I", w.b, at + 0x60 + 0x14 * t, renumber.get(old, 0))
                pics.append(renumber.get(old, 0))
        lists += [_u32(w, pvtx + 8 * i, 2) for i in range(nvtx)]
        prims += [_u32(w, pprim + 8 * i, 2) for i in range(nprim)]
        own = []
        for i in range(nnode):
            o = pnode + 128 * i
            own.append((struct.unpack_from(">I4h", w.b, o), struct.unpack_from(">3f", w.b, o + 12), struct.unpack_from(">3i", w.b, o + 24),
                        struct.unpack_from(">3f", w.b, o + 36), bytes(w.b[o + 48:o + 96]), struct.unpack_from(">3f", w.b, o + 96),
                        struct.unpack_from(">f", w.b, o + 108)[0], struct.unpack_from(">3f", w.b, o + 116)))
        subs = []
        for i in range(nsub):
            kind, count, at = _u32(w, psub + 20 * i, 3)
            subs += [(kind, struct.unpack_from(">4f5I", w.b, at + 36 * k)) for k in range(count)]
        spread = max([1] + [int(n[0][1]) + 1 for n in own])
        motion = []
        if move:
            b0 = _take(mo, move)
            hm = b0 + struct.unpack_from(">I", move, _chunk(move, (b"NGMO",)) + 8)[0]
            n, at = _u32(mo, hm + 12, 2)
            own_length = length(move)[1]
            motion = [bytes(_again(mo, mo.b[at + 40 * k:at + 40 * k + 40], round(frames[1] / own_length), own_length)) for k in range(n)]
        if material:
            b0 = _take(ma, material)
            hm = b0 + struct.unpack_from(">I", material, _chunk(material, (b"NGMA",)) + 8)[0]
            n, at = _u32(ma, hm + 12, 2)
            done = set()
            for k in range(n):                       # a picture that changes: by its number in the stage's list, too
                sort = _u32(ma, at + 40 * k)
                keys, step, where = _u32(ma, at + 40 * k + 28, 3)
                if sort & 0x200000 and step == 8 and where not in done:
                    done.add(where)
                    for q in range(keys):
                        new = renumber.get(_u32(ma, where + 8 * q + 4), 0)
                        struct.pack_into(">I", ma.b, where + 8 * q + 4, new)
                        pics.append(new)
            for k in range(n):
                own_length = length(material)[1]
                s = _again(ma, ma.b[at + 40 * k:at + 40 * k + 40], round(frames[1] / own_length), own_length)
                struct.pack_into(">I", s, 8, struct.unpack_from(">I", s, 8)[0] + (m0 << 16))
                shine.append(bytes(s))
        for place, rot, size in places:
            chain = _turns(rot, size)
            first = len(joints)
            if free is not None:
                free.append(first)
                joints.append([JOINT | 4, -1, 0, -1, -1, place, (0, 0, 0), (1, 1, 1), None, (0, 0, 0), 0.0, (0, 0, 0)])
            for k, (angles, sized) in enumerate(reversed(chain)):
                at = place if k == 0 and free is None else (0, 0, 0)
                joints.append([_flags(at, angles, sized), -1, 0 if k == 0 and free is None else len(joints) - 1, -1, -1, at, angles, sized,
                               None, (0, 0, 0), 0.0, (0, 0, 0)])
            n0 = len(joints)
            for (flags, mtx, parent, _child, _next), t, r, s, inv, mid, rad, half in own:
                flags = flags | 0x100 if clip else flags & ~0x00200000
                joints.append([flags, mtx + matrices if mtx >= 0 else -1, n0 + parent if parent >= 0 else n0 - 1, -1, -1, t, r, s, inv,
                               mid, rad if clip else 0.0, half])
            for kind, (cx, cy, cz, rad, node, mtx, mat, vl, pl) in subs:
                meshes.setdefault(kind, []).append((cx, cy, cz, rad, n0 + node, mtx + matrices, m0 + mat, v0 + vl, p0 + pl))
            matrices += spread
            for s in motion:
                s = bytearray(s)
                struct.pack_into(">I", s, 8, struct.unpack_from(">I", s, 8)[0] + n0)
                turn.append(bytes(s))
            assert first
    last = {}
    for i, j in enumerate(joints):                   # children and sisters from the parents
        if j[2] >= 0:
            if j[2] in last:
                joints[last[j[2]]][4] = i
            else:
                joints[j[2]][3] = i
            last[j[2]] = i
    w.align(4)
    tables = []
    for items in (mats, lists, prims):
        tables.append(len(w.b))
        for kind, at in items:
            w.ptr(w.put("II", kind, 0) + 4, at)
    nodes = len(w.b)
    same = struct.pack(">12f", 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0)
    for flags, mtx, parent, child, sister, t, r, s, inv, mid, rad, half in joints:
        w.put("I4h", flags, mtx, parent, child, sister)
        w.put("3f3i3f", *t, *r, *s)
        w.b += inv or same
        w.put("4fI3f", *mid, rad, 0, *half)
    texs = len(w.b)
    used = sorted(set(pics))
    for p in used:
        w.put("I", p)
    done = []
    for kind in sorted(meshes, key=lambda q: (q & 0xF == 2, q)):
        done.append((kind, len(meshes[kind]), len(w.b)))
        for m in meshes[kind]:
            w.put("4f5I", *m)
    sub = len(w.b)
    for kind, n, at in done:
        e = w.put("5I", kind, n, 0, len(used), 0)
        w.ptr(e + 8, at)
        w.ptr(e + 16, texs)
    depth = 1
    for j in range(len(joints)):
        d, q = 1, joints[j][2]
        while q >= 0:
            d, q = d + 1, joints[q][2]
        depth = max(depth, d)
    where = [p[0] for _, _, ps in things for p in ps]
    mid = [(min(p[k] for p in where) + max(p[k] for p in where)) / 2 for k in range(3)]
    rad = max(math.dist(mid, p) for p in where) + 400
    head = w.put("4f15I", *mid, rad, len(mats), 0, len(lists), 0, len(prims), 0, len(joints), depth, 0, matrices, len(done), 0,
                 len(used), 0, 0)
    for off, target in ((0x14, tables[0]), (0x1C, tables[1]), (0x24, tables[2]), (0x30, nodes), (0x3C, sub)):
        w.ptr(head + off, target)
    struct.pack_into(">I", w.b, 8, head)
    out = [scenery.container(w, b"NGOB")]
    for q, own, kind in ((mo, turn, LOOP), (ma, shine, LOOP & ~1 | 0x10)):
        if not own:
            out.append(b"")
            continue
        q.align(4)
        at = len(q.b)
        for s in own:
            e = len(q.b)
            q.b += s
            q.ptrs.append(e + 36)
        head = q.put("I2f2If2I", kind, frames[0], frames[1], len(own), 0, frames[2], 0, 0)
        q.ptr(head + 16, at)
        struct.pack_into(">I", q.b, 8, head)
        out.append(scenery.container(q, bytes(q.b[:4])))
    return tuple(out)


def _fewer(keys, off):
    """The keys that are needed for straight lines between them to stay within `off`."""
    keep, todo = {0, len(keys) - 1}, [(0, len(keys) - 1)]
    while todo:
        a, b = todo.pop()
        if b - a < 2:
            continue
        (f0, v0), (f1, v1) = keys[a], keys[b]
        worst, at = off, None
        for i in range(a + 1, b):
            f, v = keys[i]
            d = abs(v - (v0 + (v1 - v0) * (f - f0) / (f1 - f0) if f1 > f0 else v0))
            if d > worst:
                worst, at = d, i
        if at is not None:
            keep.add(at)
            todo += [(a, at), (at, b)]
    return [keys[i] for i in sorted(keep)]


def lighter(f):
    """A joint motion with fewer keys (no visible difference) and every row of keys there only once. Game memory is short."""
    at = _chunk(f, (b"NGMO",)) if f[:4] == b"NGIF" else None
    if at is None or len(f) < 20000:
        return f
    h = struct.unpack_from(">I", f, at + 8)[0]
    kind, first, last, n, subs, fps = struct.unpack_from(">I2f2If", f, 32 + h)
    w, rows, out = scenery.Writer(), {}, []
    w.b[:4] = b"NGMO"
    for k in range(n):
        s = bytearray(f[32 + subs + 40 * k:32 + subs + 40 * k + 40])
        what, how, _node = struct.unpack_from(">3I", s, 0)
        count, size, keys = struct.unpack_from(">3I", s, 28)
        row = f[32 + keys:32 + keys + count * size]
        if how == 0x20002 and size == 8 and count > 2:
            angle = what & 0x3800
            q = [struct.unpack_from(">fi" if angle else ">ff", row, 8 * i) for i in range(count)]
            q = _fewer(q, 30 if angle else 0.02 if what & 0x700 else 0.004)
            row = b"".join(struct.pack(">fi" if angle else ">ff", *v) for v in q)
            count = len(q)
        if row not in rows:
            w.align(4)
            rows[row] = len(w.b)
            w.b += row
        struct.pack_into(">3I", s, 28, count, size, rows[row])
        out.append(bytes(s))
    w.align(4)
    table = len(w.b)
    for s in out:
        w.ptrs.append(len(w.b) + 36)
        w.b += s
    head = w.put("I2f2If2I", kind, first, last, n, 0, fps, 0, 0)
    w.ptr(head + 16, table)
    struct.pack_into(">I", w.b, 8, head)
    new = scenery.container(w, b"NGMO")
    return new if len(new) < len(f) else f


AXES = ((0x100, 0), (0x200, 0), (0x400, 0), (0x800, 1), (0x1000, 1), (0x2000, 1), (0x8000, 0), (0x10000, 0), (0x20000, 0))
WAIT = 1000.0                     # frames of the motion file of something that waits: both its keys always say the same


def _rows(f, tag):
    """[(kind, joint or material, is it an angle, [(frame, value)])]: one row per axis."""
    if not f:
        return []
    h = struct.unpack_from(">I", f, _chunk(f, (tag,)) + 8)[0]
    n, subs = struct.unpack_from(">2I", f, 32 + h + 12)
    out = []
    for k in range(n):
        what, how, node, _a, _b, _c, _d, count, size, at = struct.unpack_from(">3I4f3I", f, 32 + subs + 40 * k)
        at += 32
        if tag == b"NGMA":
            if size == 8:
                out.append((what, node, 0, [struct.unpack_from(">2f", f, at + 8 * i) for i in range(count)]))
            continue
        axes = [(bit, angle) for bit, angle in AXES if what & bit]
        short = axes[0][1] and what & 2
        for i, (bit, angle) in enumerate(axes):
            if how & 0x20:
                continue
            if short:
                row = [(float(struct.unpack_from(">H", f, at + size * j)[0]), struct.unpack_from(">h", f, at + size * j + 2 + 2 * i)[0])
                       for j in range(count)]
            else:
                row = [struct.unpack_from(">f" + ("i" if angle else "f"), f[at + size * j:at + size * j + 4] + f[at + size * j + 4 + 4 * i:at + size * j + 8 + 4 * i])
                       for j in range(count)]
            out.append((bit | (9 if angle else 1), node, angle, row))
    return out


def waiting(thing, renumber, place, rot, size, number):
    """An object that waits for the racers: ((model, motion, material motion), [(file 1 or 2, where its value is, angle, keys)]).
    `number` makes its files different from every other's, so they are found again in the stage file."""
    model = together([(thing[:2] + (b"", b""), renumber, [(place, rot, size)])])[0]
    first = 1 + len(_turns(rot, size))
    out, tracks = [model], []
    for which, (f, tag, kind) in enumerate(((thing[2], b"NGMO", LOOP), (thing[3], b"NGMA", LOOP & ~1 | 0x10)), 1):
        rows = _rows(f, tag)
        if not rows:
            out.append(b"")
            continue
        w = scenery.Writer()
        w.b[:4] = tag
        subs = []
        for what, node, angle, row in rows:
            at = w.put("fi" if angle else "ff", 0.0, row[0][1])
            w.put("fi" if angle else "ff", WAIT, row[0][1])
            tracks.append((which, 32 + at + 4, angle, row))
            subs.append((what, node + first if tag == b"NGMO" else node, at))
        table = len(w.b)
        for what, node, at in subs:
            e = w.put("3I4f3I", what, 0x20002, node, 0, WAIT, 0, WAIT, 2, 8, 0)
            w.ptr(e + 36, at)
        head = w.put("I2f2If2I", kind, 0.0, WAIT, len(subs), 0, MOTION_FPS, 0, 0)
        w.ptr(head + 16, table)
        struct.pack_into(">I", w.b, 8, head)
        w.put("4I", 0x5A474D56, number, which, 0)
        out.append(scenery.container(w, tag))
    return tuple(out), tracks


def actors(things, mark):
    """Things the runtime moves about as a whole: ((model, motion, material motion), [where each one's first value is in the
    motion file]). Every place has six rows (x, y, z and three angles) of two keys that say the same."""
    shining = [t[0][3] for t in things if t[0][3]]
    frames = length(shining[0]) if shining else (0.0, WAIT, MOTION_FPS)
    joints = []
    files = together([((t[0][0], t[0][1], b"", t[0][3] if t[0][3] and length(t[0][3]) == frames else b""), t[1], t[2]) for t in things],
                     frames, free=joints)
    w = scenery.Writer()
    w.b[:4] = b"NGMO"
    subs, first = [], []
    places = [p[0] for t in things for p in t[2]]
    for joint, place in zip(joints, places):
        first.append(32 + len(w.b) + 4)
        for k, what in enumerate((0x101, 0x201, 0x401, 0x809, 0x1009, 0x2009)):
            at = w.put("ff" if k < 3 else "fi", 0.0, place[k] if k < 3 else 0)
            w.put("ff" if k < 3 else "fi", WAIT, place[k] if k < 3 else 0)
            subs.append((what, joint, at))
    table = len(w.b)
    for what, node, at in subs:
        e = w.put("3I4f3I", what, 0x20002, node, 0, WAIT, 0, WAIT, 2, 8, 0)
        w.ptr(e + 36, at)
    head = w.put("I2f2If2I", LOOP, 0.0, WAIT, len(subs), 0, MOTION_FPS, 0, 0)
    w.ptr(head + 16, table)
    struct.pack_into(">I", w.b, 8, head)
    w.put("4I", 0x5A474D57, mark, 0, 0)
    return (files[0], scenery.container(w, b"NGMO"), files[2]), first


def joints(model):
    """How many joints a model has."""
    return struct.unpack_from(">I", model, 32 + struct.unpack_from(">I", model, _chunk(model, (b"NGOB",)) + 8)[0] + 0x28)[0]


def size(model):
    """(lowest corner, highest corner) of a model as it stands."""
    v = [q[0] for _, _, _, tris in scenery.parts(model) for t in tris for q in t]
    return [min(p[k] for p in v) for k in range(3)], [max(p[k] for p in v) for k in range(3)]


def there_and_back(f, hold):
    """A joint motion that ends elsewhere than it begins: forward, a rest of `hold` frames, backward, a rest."""
    a, b, fps = length(f)
    w, subs = scenery.Writer(), []
    w.b[:4] = b"NGMO"
    for what, node, angle, row in _rows(f, b"NGMO"):
        keys = [(t - a, v) for t, v in row]
        keys = [k for k in keys if k[0] >= 0] or [(0.0, row[0][1])]
        back = [(2 * (b - a) + hold - t, v) for t, v in reversed(keys)]
        keys = keys + back + [(2 * (b - a) + 2 * hold, back[-1][1])]
        at = len(w.b)
        for t, v in keys:
            w.put("fi" if angle else "ff", t, v)
        subs.append((what, node, len(keys), at))
    end, table = 2.0 * (b - a) + 2 * hold, len(w.b)
    for what, node, n, at in subs:
        e = w.put("3I4f3I", what, 0x20002, node, 0, end, 0, end, n, 8, 0)
        w.ptr(e + 36, at)
    head = w.put("I2f2If2I", LOOP, 0.0, end, len(subs), 0, fps, 0, 0)
    w.ptr(head + 16, table)
    struct.pack_into(">I", w.b, 8, head)
    return scenery.container(w, b"NGMO")
