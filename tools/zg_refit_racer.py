#!/usr/bin/env python3
"""Re-fit a Zero Gravity character body onto a Sonic Riders racer's skeleton, as a native racer pack.

    python tools/zg_refit_racer.py <body folder> <base racer pack> <out pack> [--drop-sets 0,26]

<body folder>: model.gno and its .gvr textures, as tools/zg_build_characters.py carves them from the player's own
Zero Gravity disc. <base racer pack>: a racer's board file from the player's own Sonic Riders disc (P<letter>00,
packed or unpacked). Both games use the same model format, and the body's vertices are stored in the model's bind
pose, so nothing is re-modelled: the body's bone table is replaced by the base racer's (same bones, same order, so
every animation of the game fits), each body part is hung on the base bone it belongs to, and that bone's bind
matrix is shifted so the part sits where the base's joint is. The out pack is what character.ini `pack =` takes
(runtime/src/char_slots.c): the game then draws, lights and animates the character itself.

Everything read and written is the player's own data. Standard library only.
"""
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from zg_build_characters import unpack  # noqa: E402

# Zero Gravity body joint -> Riders racer node (both games' bodies share their own fixed layouts)
FOLLOW = ("0:0 1:1 2:3 3:5 4:6 5:7 6:8 7:9 " + " ".join("%d:9" % j for j in range(8, 27)) +
          " 27:31 28:32 29:33 36:41 37:42 38:43 45:8"
          " 46:60 47:61 48:62 49:63 50:65 51:66 52:67 53:68 54:50 55:52 56:53 57:54 58:55 59:56 60:57 61:58 62:59 63:5")
HEAD_ALONE_DROP = 0.05   # further down when only the head is kept (shoes-head.pack)
HEAD_DROP = 0.05     # how far the head part is set down onto the body (model units)
GEAR_JOINT = 64      # the body's own board hangs here: left out (the base racer's gear is added per gear later)
HIDDEN = 0x00400000  # node flag: not shown at first (the other hand shapes)
GROUP = 0x00200000   # node flag: one of a group of which one shows
NODE = 128


def be32(d, o): return struct.unpack_from(">I", d, o)[0]
def le32(d, o): return struct.unpack_from("<I", d, o)[0]


class Model:
    def __init__(self, d):
        if d[:4] != b"NGIF":
            raise ValueError("not a Ninja model")
        self.d = bytearray(d)
        self.base = 8 + le32(d, 4)
        p = 0
        self.chunk = {}
        while p + 8 <= len(d):
            tag, size = bytes(d[p:p + 4]), le32(d, p + 4)
            self.chunk.setdefault(tag, p)
            if tag == b"NEND":
                break
            p += 8 + size
        for need in (b"NGTL", b"NGOB", b"NOF0"):
            if need not in self.chunk:
                raise ValueError("the model has no %s chunk" % need.decode())
        self.obj = be32(d, self.chunk[b"NGOB"] + 8)

    def at(self, off): return self.base + off
    def rd(self, off): return be32(self.d, self.base + off)
    def wr(self, off, v): struct.pack_into(">I", self.d, self.base + off, v & 0xFFFFFFFF)
    def head(self, k): return self.rd(self.obj + 0x10 + 4 * k)

    def nodes(self):
        n, p = self.head(6), self.head(8)
        return [bytes(self.d[self.at(p) + NODE * i:self.at(p) + NODE * (i + 1)]) for i in range(n)]

    def texture_names(self):
        lst = be32(self.d, self.chunk[b"NGTL"] + 8)
        cnt, ents = self.rd(lst), self.rd(lst + 4)
        out = []
        for i in range(cnt):
            s = self.at(self.rd(ents + 0x14 * i + 4))
            out.append(bytes(self.d[s:self.d.index(b"\0", s)]).decode("latin1"))
        return out


def node_bind(node):
    """(rotation rows, translation, bind position) of a node's inverse bind matrix."""
    m = struct.unpack_from(">12f", node, 48)
    R = [m[0:3], m[4:7], m[8:11]]
    t = (m[3], m[7], m[11])
    a, b, c = R
    co = [[b[1] * c[2] - b[2] * c[1], b[2] * c[0] - b[0] * c[2], b[0] * c[1] - b[1] * c[0]],
          [c[1] * a[2] - c[2] * a[1], c[2] * a[0] - c[0] * a[2], c[0] * a[1] - c[1] * a[0]],
          [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]]
    det = a[0] * co[0][0] + a[1] * co[0][1] + a[2] * co[0][2]
    pos = [-(co[0][r] * t[0] + co[1][r] * t[1] + co[2][r] * t[2]) / det if abs(det) > 1e-12 else 0.0 for r in range(3)]
    return R, t, pos


def archive_parts(f):
    groups = be32(f, 0)
    if not groups or groups > 64:
        raise ValueError("not a racer pack")
    index = (groups + 7) & ~3
    counts = [f[4 + g] for g in range(groups)]
    total = sum(counts)
    offs = index + 4 * groups
    all_offs = [be32(f, offs + 4 * i) for i in range(total)]
    parts = []
    for g in range(groups):
        first, kind = struct.unpack_from(">H", f, index + 2 * g)[0], struct.unpack_from(">H", f, index + 2 * (groups + g))[0]
        for s in range(counts[g]):
            o = all_offs[first + s]
            end = min([e for e in all_offs if e > o] + [len(f)])
            parts.append([kind, s, bytes(f[o:end]) if o else None])
    return parts


def write_archive(parts):
    kinds = []
    for k, _, _ in parts:
        if k not in kinds:
            kinds.append(k)
    index = (len(kinds) + 7) & ~3
    out = bytearray(index + 4 * len(kinds) + 4 * len(parts))
    struct.pack_into(">I", out, 0, len(kinds))
    first = n = 0
    for g, k in enumerate(kinds):
        mine = [p for p in parts if p[0] == k]
        out[4 + g] = len(mine)
        struct.pack_into(">H", out, index + 2 * g, first)
        struct.pack_into(">H", out, index + 2 * (len(kinds) + g), k)
        first += len(mine)
        for p in mine:
            out += b"\0" * (-len(out) % 0x20)
            struct.pack_into(">I", out, index + 4 * len(kinds) + 4 * n, len(out) if p[2] is not None else 0)
            n += 1
            out += p[2] or b""
    return bytes(out)


def texture_archive(names, folder):
    out = bytearray(4 + 4 * len(names))
    struct.pack_into(">H", out, 0, len(names))
    for n in names:
        out += n.encode("latin1") + b"\0"
    for i, n in enumerate(names):
        path = os.path.join(folder, n)
        if not os.path.isfile(path):
            raise ValueError("texture %s is missing" % n)
        blob = bytearray(open(path, "rb").read())
        out += b"\0" * (-len(out) % 0x20)
        struct.pack_into(">I", out, 4 + 4 * i, len(out))
        if blob[:4] == b"GCIX":
            struct.pack_into(">I", blob, 8, i)
        out += blob
    return bytes(out)


def read_texture_archive(t):
    """[(name, blob)] of a texture archive."""
    count, flags = struct.unpack_from(">HH", t, 0)
    offs = [be32(t, 4 + 4 * i) for i in range(count)] + [len(t)]
    p = 4 + 4 * count + (count if flags else 0)
    out = []
    for i in range(count):
        e = t.index(b"\0", p)
        out.append((t[p:e].decode("latin1"), bytes(t[offs[i]:offs[i + 1]])))
        p = e + 1
    return out


def write_texture_archive(entries):
    out = bytearray(4 + 4 * len(entries))
    struct.pack_into(">H", out, 0, len(entries))
    for n, _ in entries:
        out += n.encode("latin1") + b"\0"
    for i, (_, blob) in enumerate(entries):
        blob = bytearray(blob)
        out += b"\0" * (-len(out) % 0x20)
        struct.pack_into(">I", out, 4 + 4 * i, len(out))
        if blob[:4] == b"GCIX":
            struct.pack_into(">I", blob, 8, i)
        out += blob
    return bytes(out)


def tint_texture(blob, rgb):
    """A 16-bit (RGB5A3) GVR effect texture in another colour: each texel keeps its brightness and its alpha, takes the
    colour rgb (0..1) and goes to white where it was brightest. Any other format is returned as it is."""
    g = blob.find(b"GVRT")
    if g < 0 or blob[g + 11] != 5:
        return blob
    out = bytearray(blob)
    for o in range(g + 16, len(out) - 1, 2):
        val = out[o] << 8 | out[o + 1]
        if val & 0x8000:
            c = [(val >> 10 & 31) / 31, (val >> 5 & 31) / 31, (val & 31) / 31]
        else:
            c = [(val >> 8 & 15) / 15, (val >> 4 & 15) / 15, (val & 15) / 15]
        lum = max(c)
        white = max(0.0, lum - 0.75) / 0.25 * 0.7
        n = [min(1.0, lum * (rgb[k] + (1 - rgb[k]) * white)) for k in range(3)]
        if val & 0x8000:
            val = 0x8000 | int(n[0] * 31 + 0.5) << 10 | int(n[1] * 31 + 0.5) << 5 | int(n[2] * 31 + 0.5)
        else:
            val = (val & 0x7000) | int(n[0] * 15 + 0.5) << 8 | int(n[1] * 15 + 0.5) << 4 | int(n[2] * 15 + 0.5)
        out[o], out[o + 1] = val >> 8, val & 255
    return bytes(out)


def fire_texture(blob, flames_only=False, kind=None):
    """A 16-bit (RGB5A3) GVR texture's picture replaced by bright fire: a hot yellow-white field with orange licks.

    The size and layout stay the blob's own; any other format is returned as it is.
    """
    g = blob.find(b"GVRT")
    if g < 0 or blob[g + 11] != 5:
        return None
    w, h = struct.unpack_from(">HH", blob, g + 12)
    out = bytearray(blob)
    import math
    o = g + 16
    for by in range(0, h, 4):  # 4 x 4 tiles, row by row
        for bx in range(0, w, 4):
            for y in range(by, by + 4):
                for x in range(bx, bx + 4):
                    u, v = x / w * 6.2832, y / h * 6.2832
                    n = (math.sin(u * 3 + math.sin(v * 2) * 1.7) + math.sin(v * 5 + math.sin(u * 4) * 1.3) +
                         math.sin((u + v) * 7)) / 3.0
                    heat = 0.72 + 0.28 * n  # 0.44 .. 1
                    r, gr, b = 1.0, min(1.0, 0.42 + heat * 0.62), max(0.0, (heat - 0.62) * 1.9)
                    val = 0x8000 | int(r * 31) << 10 | int(gr * 31) << 5 | int(b * 31)
                    if o + 1 < len(out):
                        out[o], out[o + 1] = val >> 8, val & 255
                    o += 2
    # the mark the game's renderer knows a fire picture by (gx_texture.c fire_texture_check): the first four texels
    # magenta, green, magenta, green. A marked picture is repainted every frame with moving flames.
    # (flames_only: magenta, green, green, magenta: the prop's solid shape is not drawn at all, only flames in its place)
    # (kind 3: green, magenta, magenta, green: a small ball of blue flames where a hit effect was)
    marks = (0x83E0, 0xFC1F, 0xFC1F, 0x83E0) if kind == 3 else (0xFC1F, 0x83E0, 0x83E0, 0xFC1F) if flames_only else (0xFC1F, 0x83E0, 0xFC1F, 0x83E0)
    for i, val in enumerate(marks):
        out[g + 16 + 2 * i], out[g + 17 + 2 * i] = val >> 8, val & 255
    return bytes(out)


def model_sets(m):
    """[(sub-object offset, record offset)] of every mesh set, in order."""
    out = []
    for k in range(m.head(10)):
        sub = m.head(11) + 0x14 * k
        for i in range(m.rd(sub + 4)):
            out.append((sub, m.rd(sub + 8) + 0x24 * i))
    return out


def set_texture(m, rec):
    data = m.rd(m.head(1) + 8 * struct.unpack_from(">I", m.d, m.at(rec + 24))[0] + 4)
    for k in range(28):
        if m.rd(data + 4 * k) == 0x400C0101:
            return struct.unpack_from(">i", m.d, m.at(data + 4 * k + 4))[0]
    return -1


def keep_sets(m, keep):
    """Cut every sub-object's set list down to the records `keep` says yes to (in place, same order)."""
    for k in range(m.head(10)):
        sub = m.head(11) + 0x14 * k
        count, sets = m.rd(sub + 4), m.rd(sub + 8)
        w = 0
        for i in range(count):
            rec = sets + 0x24 * i
            if keep(rec):
                if w != i:
                    m.d[m.at(sets + 0x24 * w):m.at(sets + 0x24 * (w + 1))] = m.d[m.at(rec):m.at(rec + 0x24)]
                w += 1
        m.wr(sub + 4, w)


def principal_axes(pts):
    """Centre and three unit axes (longest spread first) of a point cloud; plain Jacobi on the 3 x 3 covariance."""
    n = float(len(pts))
    c = [sum(q[a] for q in pts) / n for a in range(3)]
    m = [[sum((q[a] - c[a]) * (q[b] - c[b]) for q in pts) / n for b in range(3)] for a in range(3)]
    v = [[1.0, 0.0, 0.0], [0.0, 1.0, 0.0], [0.0, 0.0, 1.0]]
    import math
    for _ in range(24):
        p, q = max(((0, 1), (0, 2), (1, 2)), key=lambda ij: abs(m[ij[0]][ij[1]]))
        if abs(m[p][q]) < 1e-12:
            break
        th = 0.5 * math.atan2(2 * m[p][q], m[q][q] - m[p][p])
        cs, sn = math.cos(th), math.sin(th)
        for k in range(3):
            m[k][p], m[k][q] = cs * m[k][p] - sn * m[k][q], sn * m[k][p] + cs * m[k][q]
        for k in range(3):
            m[p][k], m[q][k] = cs * m[p][k] - sn * m[q][k], sn * m[p][k] + cs * m[q][k]
        for k in range(3):
            v[k][p], v[k][q] = cs * v[k][p] - sn * v[k][q], sn * v[k][p] + cs * v[k][q]
    order = sorted(range(3), key=lambda k: -m[k][k])
    return c, [[v[r][k] for r in range(3)] for k in order]


def blade_points(pts, hand=None):
    """A long tool's points re-formed into a flat sword: thin grip, a guard, a blade that tapers to a point.

    Along its longest spread. `hand` is where the hand holds the tool (the prop's joint, in the points' own space):
    the narrower end (the tool's handle) becomes the grip, and the grip's middle is put on the hand.
    """
    c, (ax, bx, cx) = principal_axes(pts)
    co = [[sum((q[k] - c[k]) * axis[k] for k in range(3)) for axis in (ax, bx, cx)] for q in pts]
    lo, hi = min(q[0] for q in co), max(q[0] for q in co)
    length = (hi - lo) or 1.0
    bmax = max(abs(q[1]) for q in co) or 1.0
    ends = [[abs(q[1]) for q in co if (q[0] - lo) / length < 0.3], [abs(q[1]) for q in co if (q[0] - lo) / length > 0.7]]
    flip = (sum(ends[0]) / max(1, len(ends[0]))) > (sum(ends[1]) / max(1, len(ends[1])))  # the handle is the narrow end
    # Measured in the running game (SR_FXLOG, 2026-12-22): the hand is about a sixth of the tool's length from its
    # narrow end in every model of the tool, also in the one whose joint sits at the tool's middle.
    h = 1.0 - 0.165 if flip else 0.165
    if hand is not None:
        hj = (sum((hand[k] - c[k]) * ax[k] for k in range(3)) - lo) / length
        if (hj > 0.7) == flip and (hj < 0.3 or hj > 0.7):
            h = hj   # the joint is at the handle: the hand itself
    held = lo + h * length
    half = 0.075 * length
    blade = 0.72 * length  # a sword is shorter than the tool it replaces
    sign = -1.0 if flip else 1.0

    # the tool's own cross-section is not kept (a wrench's jaw would stay a fork): only on which side of the middle a
    # point lies, in the blade's width and in its thickness
    def ref(k):
        v = sorted(abs(q[k]) for q in co if abs(q[k]) > 1e-5)
        return v[len(v) // 3] if v else 1.0
    bref, cref = ref(1), ref(2)
    # A tool is a bare handle and a head with most of its points. The handle's free end becomes the pommel, the
    # place where the head begins the end of the grip, and the head is drawn out into the guard and the blade.
    ts = sorted(((q[0] - lo) / length if not flip else 1.0 - (q[0] - lo) / length) for q in co)
    gap = max(range(1, len(ts)), key=lambda i: ts[i] - ts[i - 1]) if len(ts) > 1 else 0
    end_a, start_b = (ts[gap - 1], ts[gap]) if gap and ts[gap] - ts[gap - 1] > 0.2 else (0.12, 0.2)
    out = []
    for a, b, cc in co:
        t = (a - lo) / length
        if flip:
            t = 1.0 - t
        if t <= end_a:                       # the handle's end: the pommel
            pos, w = -0.085 + 0.03 * (t / end_a if end_a > 0 else 0.0), 0.22
        else:
            u = max(0.0, (t - start_b) / (1.0 - start_b)) if start_b < 1.0 else 0.0
            if u < 0.05:                     # where the head begins: the end of the grip
                pos, w = 0.085, 0.22
            elif u < 0.15:                   # the guard
                pos, w = 0.10, 1.0
            else:                            # the blade, to its point
                v = (u - 0.15) / 0.85
                pos, w = 0.115 + 0.80 * v, 0.03 + 0.50 * (1.0 - v) ** 0.8
        nb = max(-1.0, min(1.0, b / bref)) * w * half
        nc = max(-1.0, min(1.0, cc / cref)) * 0.022 * length * (1.0 if w > 0.6 or pos < 0.09 else 0.6)
        na = held + sign * pos * blade
        out.append(tuple(c[k] + na * ax[k] + nb * bx[k] + nc * cx[k] for k in range(3)))
    return out


def propless_pack(base_set):
    """A riding set with the meshes of every model in it taken out: the motion clips stay, nothing of the base racer's
    attack (figures, weapons, effects) is drawn. For a character that only runs on its Running Shoes."""
    parts = archive_parts(unpack(base_set) if base_set[:1] == b"\x80" else base_set)
    for p in parts:
        if p[2] is None or p[2][:4] != b"NGIF" or b"NGOB" not in p[2][:0x4000]:
            continue
        m = Model(p[2])
        keep_sets(m, lambda rec: False)
        p[2] = bytes(m.d)
    return write_archive(parts)


def attack_pack(base_set, body_textures, ball_texture=None, blade_texture=None, hit_textures=(), hide_textures=(), tint=None):
    """A riding set (board, skates, bike) of the base racer, made fit for a re-fitted character.

    A riding set carries the base racer's attack props: besides weapons and effects, figures of the base racer itself
    (its body spinning, say), which the game draws over the racer in the stronger attacks. Every mesh set textured
    with one of the base racer's own body textures (`body_textures`, the names in its racer file) is taken out, so
    the character's own body stays. With `blade_texture` a hand tool is re-formed into a flat sword with the fire
    picture. With `ball_texture` (a prop's texture name) that prop becomes a ball of fire of
    about its size: its vertices are moved onto a sphere around their middle (same mesh, same texture coordinates)
    and its texture is replaced by fire, where it can be (a prop without a 16-bit effect texture beside it keeps its
    own picture).
    """
    parts = archive_parts(unpack(base_set) if base_set[:1] == b"\x80" else base_set)
    body = {n.lower() for n in body_textures}
    fire_blob = ball_blob = hit_blob = None
    if tint:  # (texture names, colour): the base's attack effects in the character's own colour
        want = {t.lower().replace(".gvr", "") for t in tint[0]}
        for q in parts:
            if q[2] is None or q[2][:4] == b"NGIF":
                continue
            try:
                tex = read_texture_archive(q[2])
            except (struct.error, ValueError, IndexError):
                continue
            if any(n.lower().replace(".gvr", "") in want for n, _ in tex):
                q[2] = write_texture_archive([(n, tint_texture(b, tint[1]) if n.lower().replace(".gvr", "") in want else b)
                                              for n, b in tex])
    for p in parts:  # a 16-bit effect texture of this set, as the fire's carrier (64 x 64 or larger)
        if p[2] is None or p[2][:4] == b"NGIF":
            continue
        try:
            for _, blob in read_texture_archive(p[2]):
                g = blob.find(b"GVRT")
                if g >= 0 and blob[g + 11] == 5 and struct.unpack_from(">H", blob, g + 12)[0] >= 64 and fire_blob is None:
                    fire_blob = fire_texture(blob)
                    ball_blob = fire_texture(blob, True)
                    hit_blob = fire_texture(blob, True, 3)
        except (struct.error, ValueError, IndexError):
            pass
    if hide_textures and fire_blob:
        # pictures that are not to show at all (a fuse's little fire beside the ball): every texel clear
        g = fire_blob.find(b"GVRT")
        clear = bytearray(fire_blob)
        clear[g + 16:] = bytes(len(clear) - g - 16)
        gone = {t.lower() for t in hide_textures} | {t.lower().replace(".gvr", "") for t in hide_textures}
        for q in parts:
            if q[2] is None or q[2][:4] == b"NGIF":
                continue
            try:
                tex = read_texture_archive(q[2])
            except (struct.error, ValueError, IndexError):
                continue
            if any(n.lower() in gone for n, _ in tex):
                q[2] = write_texture_archive([(n, bytes(clear) if n.lower() in gone else b) for n, b in tex])
    if hit_textures and hit_blob:
        # the effect shown on the racer that is hit (sparks, say): its pictures become the mark of a small ball of flames
        want = {t.lower() for t in hit_textures} | {t.lower().replace(".gvr", "") for t in hit_textures}
        for q in parts:
            if q[2] is None or q[2][:4] == b"NGIF":
                continue
            try:
                tex = read_texture_archive(q[2])
            except (struct.error, ValueError, IndexError):
                continue
            if any(n.lower() in want for n, _ in tex):
                q[2] = write_texture_archive([(n, hit_blob if n.lower() in want else b) for n, b in tex])
    for k, p in enumerate(parts):
        if p[2] is None or p[2][:4] != b"NGIF" or b"NGTL" not in p[2][:0x4000] or b"NGOB" not in p[2][:0x4000]:
            continue
        m = Model(p[2])
        names = [n.lower() for n in m.texture_names()]
        keep_sets(m, lambda rec: not (0 <= set_texture(m, rec) < len(names) and names[set_texture(m, rec)] in body))
        if blade_texture and blade_texture.lower() in names:
            # a hand tool becomes a blade of fire: every vertex list of the prop re-formed, its picture the fire
            lists, done = m.head(3), set()
            for v in range(m.head(2)):
                kind, arrays = m.rd(lists + 8 * v), m.rd(lists + 8 * v + 4)
                if kind == 0x10000 or arrays in done:
                    continue
                done.add(arrays)
                kind_p, count = struct.unpack_from(">HH", m.d, m.at(arrays))
                ptr = m.rd(arrays + 4)
                if kind_p != 1 or count < 8:
                    continue
                pts = [struct.unpack_from(">3f", m.d, m.at(ptr + 12 * i)) for i in range(count)]
                node0 = bytes(m.d[m.at(m.head(8)):m.at(m.head(8)) + 128]) if m.head(6) else None
                hand = node_bind(node0)[2] if node0 else None
                for i, q in enumerate(blade_points(pts, hand)):
                    struct.pack_into(">3f", m.d, m.at(ptr + 12 * i), *q)
            for q in parts[k + 1:]:
                if q[2] is None or q[2][:4] == b"NGIF":
                    continue
                try:
                    tex = read_texture_archive(q[2])
                except (struct.error, ValueError, IndexError):
                    break
                if fire_blob:
                    q[2] = write_texture_archive([(n, fire_blob if n.lower() in (blade_texture.lower(), blade_texture.lower().replace(".gvr", ""))
                                                   else b) for n, b in tex])
                break
        if ball_texture and ball_texture.lower() in names:
            # the prop's largest set stays, as a ball; its small parts go
            sets = model_sets(m)
            if sets:
                big = max(sets, key=lambda sr: struct.unpack_from(">f", m.d, m.at(sr[1] + 12))[0])[1]
                big_rec = bytes(m.d[m.at(big):m.at(big + 0x24)])
                keep_sets(m, lambda rec: bytes(m.d[m.at(rec):m.at(rec + 0x24)]) == big_rec)
                lists = m.head(3)
                vl = struct.unpack_from(">I", big_rec, 28)[0]
                kind, arrays = m.rd(lists + 8 * vl), m.rd(lists + 8 * vl + 4)
                kind_p, count = struct.unpack_from(">HH", m.d, m.at(arrays))
                ptr = m.rd(arrays + 4)
                if kind != 0x10000 and kind_p == 1 and count:
                    pts = [struct.unpack_from(">3f", m.d, m.at(ptr + 12 * v)) for v in range(count)]
                    lo = [min(q[a] for q in pts) for a in range(3)]
                    hi = [max(q[a] for q in pts) for a in range(3)]
                    c = [(lo[a] + hi[a]) / 2 for a in range(3)]
                    r = sum(hi[a] - lo[a] for a in range(3)) / 6.0 * 0.85  # a little under the mean half extent
                    for v, q in enumerate(pts):
                        d = [q[a] - c[a] for a in range(3)]
                        ln = (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) ** 0.5 or 1.0
                        struct.pack_into(">3f", m.d, m.at(ptr + 12 * v), *[c[a] + d[a] / ln * r for a in range(3)])
                    sets = model_sets(m)
                    if sets:
                        struct.pack_into(">4f", m.d, m.at(sets[0][1]), c[0], c[1], c[2], r)
                # its texture: the fire, in the next texture list after the model
                for q in parts[k + 1:]:
                    if q[2] is None or q[2][:4] == b"NGIF":
                        continue
                    try:
                        tex = read_texture_archive(q[2])
                    except (struct.error, ValueError, IndexError):
                        break
                    if fire_blob:
                        q[2] = write_texture_archive([(n, ball_blob if n.lower() == ball_texture.lower().replace(".gvr", "") or
                                                      n.lower() == ball_texture.lower() else b) for n, b in tex])
                    break
        p[2] = bytes(m.d)
    return write_archive(parts)


def subset_model(body_dir, out_dir, joints):
    """A copy of a carved body (model.gno and its textures) that keeps only the mesh sets hung on `joints` (the body's
    own joint numbers): a part of the character as a model of its own (its boots for a picture)."""
    import shutil
    m = Model(open(os.path.join(body_dir, "model.gno"), "rb").read())
    slot_joint = {}
    for j, n in enumerate(m.nodes()):
        s = struct.unpack_from(">h", n, 4)[0]
        if s >= 0:
            slot_joint[s] = j

    def keep(rec):
        node, bone = struct.unpack_from(">ii", m.d, m.at(rec + 16))
        return (slot_joint.get(bone, node) if bone >= 0 else node) in joints
    keep_sets(m, keep)
    os.makedirs(out_dir, exist_ok=True)
    for fn in os.listdir(body_dir):
        if fn != "model.gno" and os.path.isfile(os.path.join(body_dir, fn)):
            shutil.copyfile(os.path.join(body_dir, fn), os.path.join(out_dir, fn))
    with open(os.path.join(out_dir, "model.gno"), "wb") as f:
        f.write(bytes(m.d))


def riders_light(m, b):
    """Light the body as the game lights its own racers. The other game's materials carry less ambient colour than
    diffuse (some none at all), so the unlit side came out nearly black; the game's own racers have ambient = diffuse
    and one shine. Every visible material gets that convention, with the shine of the base racer's body material."""
    shine = None
    for i in range(b.head(0)):
        data = b.rd(b.head(1) + 8 * i + 4)
        if b.rd(b.head(1) + 8 * i) >> 16 == 3 and b.rd(data + 4 * 8):
            shine = [b.rd(data + 4 * k) for k in range(8, 13)]
            break
    changed = 0
    for i in range(m.head(0)):
        data = m.rd(m.head(1) + 8 * i + 4)
        diffuse = [m.rd(data + 4 * k) for k in (1, 2, 3)]
        if not any(diffuse) or not m.rd(data + 4 * 4):   # a glow (ambient only) or not drawn (alpha 0): as it is
            continue
        for k in range(3):
            m.wr(data + 4 * (5 + k), diffuse[k])
        for k in range(5 if shine else 0):
            m.wr(data + 4 * (8 + k), shine[k])
        changed += 1
    return changed


def shift_parts(m, shifts):
    """Move the body parts that hang on some bones: shifts = {bone: (x, y, z)} in model units, in the bind pose (y up).
    Feet with thicker soles than the base racer's stand in the floor otherwise; a tail may run through what the base
    carries on its back."""
    p = m.head(8)
    for n, d in shifts.items():
        if n >= m.head(6):
            continue
        o = m.at(p) + NODE * n
        R, t, _ = node_bind(bytes(m.d[o:o + NODE]))
        for r in range(3):
            struct.pack_into(">f", m.d, o + 48 + 4 * (4 * r + 3), t[r] + R[r][0] * d[0] + R[r][1] * d[1] + R[r][2] * d[2])


def shift_pack(pack, shifts):
    """shift_parts for a body pack that is already built."""
    parts = archive_parts(unpack(pack) if pack[:1] == b"\x80" else pack)
    for q in parts:
        if q[0] == 0 and q[1] == 0:
            m = Model(q[2])
            shift_parts(m, shifts)
            q[2] = bytes(m.d)
    return write_archive(parts)


def relight_pack(pack, base_pack):
    """riders_light for a body pack that is already built."""
    parts = archive_parts(unpack(pack) if pack[:1] == b"\x80" else pack)
    base = archive_parts(unpack(base_pack) if base_pack[:1] == b"\x80" else base_pack)
    b = Model(next(p[2] for p in base if p[0] == 0 and p[1] == 0))
    n = 0
    for p in parts:
        if p[0] == 0 and p[1] == 0:
            m = Model(p[2])
            n = riders_light(m, b)
            p[2] = bytes(m.d)
    return write_archive(parts), n


def refit(body_dir, base_pack, drop_sets=(), drop_joints=(), keep_nodes=None, shoes_on_toes=False, tail_droop=None,
          hand_shapes=False):
    # keep_nodes: only the parts that end up on those base nodes are kept (9: the head alone)
    # shoes_on_toes: the footwear follows the base's toe bones (63, 68) instead of its ankles (62, 67), from where it
    # sits now. The base's stance on its toes bends at the toe joint; a stiff shoe on the ankle went into the floor.
    # tail_droop = (the body's tail root joint, degrees): the tail hangs down by that much instead of pointing straight
    # back, where the base racer carries its board when it stands.
    # hand_shapes: all six hand shapes of each wrist are kept, each on the base's hand-shape bone of the same number
    # (the bones after the wrist), so the base's own animations switch them (a fist on a bike's handles, an open hand
    # in a trick). Without it one shape per wrist is kept, on the wrist: for bodies moved by clips that do not switch.
    m = Model(open(os.path.join(body_dir, "model.gno"), "rb").read())
    parts = archive_parts(unpack(base_pack) if base_pack[:1] == b"\x80" else base_pack)
    base_model = next(p[2] for p in parts if p[0] == 0 and p[1] == 0)
    b = Model(base_model)
    own, std = m.nodes(), b.nodes()
    follow = {}
    for pair in FOLLOW.split():
        j, n = pair.split(":")
        follow[int(j)] = int(n)
    if shoes_on_toes:
        for j in follow:
            if follow[j] in (62, 67):
                follow[j] += 1
    parent = [struct.unpack_from(">h", n, 6)[0] for n in own]
    hand_joints = set()
    if hand_shapes:
        by_wrist = {}
        for j, n in enumerate(own):
            if be32(n, 0) & GROUP and parent[j] >= 0:
                by_wrist.setdefault(parent[j], []).append(j)
        for wrist_joint, members in by_wrist.items():
            wrist = follow.get(wrist_joint)
            if (len(members) == 6 and members[-1] - members[0] == 5 and wrist is not None and wrist + 6 < len(std)
                    and all(be32(std[wrist + 1 + i], 0) & GROUP for i in range(6))):
                for i, j in enumerate(members):
                    follow[j] = wrist + 1 + i
                hand_joints.update(members)
    if tail_droop:
        # the whole tail hangs on its root's bone, stiff: on the base's own chain each bone bent it about a point the
        # turned tail no longer passed through, and it came out of the body's front
        tail = {tail_droop[0]}
        for j in range(len(own)):
            if parent[j] in tail:
                tail.add(j)
        for j in tail:
            if j in follow:
                follow[j] = follow[tail_droop[0]]

    def target(j):
        while j >= 0 and j not in follow:
            j = parent[j]
        return follow.get(j, 0)

    # the base's bone table; a bone that carries body parts gets its bind matrix shifted onto the body's joint
    nodes = [bytearray(n) for n in std]
    refit.base_binds = b"".join(bytes(n[48:96]) for n in std)  # the base's own inverse bind matrices, as they were
    anchor = {}
    for j in sorted(follow):
        anchor.setdefault(follow[j], j)
    for n, j in anchor.items():
        R, t, bpos = node_bind(nodes[n])
        if shoes_on_toes and n in (63, 68):
            bpos = node_bind(nodes[n - 1])[2]   # where the ankle is: the shoe stays where it sat
        _, _, opos = node_bind(own[j])
        d = [bpos[k] - opos[k] for k in range(3)]
        if n == 9:
            d[1] -= HEAD_DROP   # the head sat a little above the neck
            if keep_nodes is not None:
                d[1] -= HEAD_ALONE_DROP   # the head alone, on another body's neck: its own neck is not there
        for r in range(3):
            struct.pack_into(">f", nodes[n], 48 + 4 * (4 * r + 3), t[r] + R[r][0] * d[0] + R[r][1] * d[1] + R[r][2] * d[2])
    if tail_droop:
        import math
        root, degrees = tail_droop
        pivot = node_bind(own[root])[2]
        c, sn = math.cos(math.radians(degrees)), math.sin(math.radians(degrees))
        Q = [[1, 0, 0], [0, c, -sn], [0, sn, c]]   # about the body's side-to-side axis
        moved = [pivot[k] - sum(Q[k][i] * pivot[i] for i in range(3)) for k in range(3)]
        for n in sorted({follow[j] for j in tail if j in follow}):
            R, t, _ = node_bind(nodes[n])
            for r in range(3):
                row = [sum(R[r][i] * Q[i][k] for i in range(3)) for k in range(3)]
                struct.pack_into(">4f", nodes[n], 48 + 16 * r, row[0], row[1], row[2],
                                 t[r] + sum(R[r][i] * moved[i] for i in range(3)))
    # matrix slots: the body's slot -> its joint -> the base bone -> that bone's slot (a new one where it had none)
    npal = b.head(9)
    slot_of = {}

    def slot(n):
        nonlocal npal
        s = struct.unpack_from(">h", nodes[n], 4)[0]
        if s < 0:
            s = npal
            npal += 1
            struct.pack_into(">h", nodes[n], 4, s)
        return s

    own_slot_joint = {}
    for j, n in enumerate(own):
        s = struct.unpack_from(">h", n, 4)[0]
        if s >= 0:
            own_slot_joint[s] = j
    for s, j in own_slot_joint.items():
        slot_of[s] = slot(target(j))
    # mesh sets: dropped ones (the board, parts hidden at first, the ones named), the rest re-hung
    hidden = [bool(be32(n, 0) & HIDDEN) for n in own]
    # hand shapes: six sibling nodes per wrist, one meant to show. Some bodies mark several as shown: keep one (the
    # only one shown if there is exactly one, else the third, the open hand of the bind pose)
    groups = {}
    for j, n in enumerate(own):
        if be32(n, 0) & GROUP and parent[j] >= 0:
            groups.setdefault(parent[j], []).append(j)
    for members in groups.values():
        shown = [j for j in members if not hidden[j]]
        if members[0] in hand_joints:
            for j in members:
                hidden[j] = False   # all six stay: the base's bones show one at a time
        elif len(members) == 6 and members[-1] - members[0] == 5 and len(shown) != 1:
            for j in members:
                hidden[j] = j != members[2]
    index = kept = 0
    for k in range(m.head(10)):
        sub = m.head(11) + 0x14 * k
        count, sets = m.rd(sub + 4), m.rd(sub + 8)
        w = 0
        for i in range(count):
            rec = bytes(m.d[m.at(sets + 0x24 * i):m.at(sets + 0x24 * (i + 1))])
            node, bone = struct.unpack_from(">ii", rec, 16)
            joint = own_slot_joint.get(bone, node) if bone >= 0 else node
            # (a skinned set, bone < 0, is kept whole here: its points off the kept nodes are folded away below)
            drop = index in drop_sets or joint in drop_joints or (keep_nodes is not None and bone >= 0 and target(joint) not in keep_nodes) or node == GEAR_JOINT or joint == GEAR_JOINT or (0 <= node < len(hidden) and hidden[node])
            index += 1
            if drop:
                continue
            rec = bytearray(rec)
            struct.pack_into(">i", rec, 16, target(node))
            if bone >= 0:
                struct.pack_into(">i", rec, 20, slot_of.get(bone, slot(target(node))))
            m.d[m.at(sets + 0x24 * w):m.at(sets + 0x24 * (w + 1))] = rec
            w += 1
        m.wr(sub + 4, w)
        kept += w
    # keep_nodes: in a skinned mesh (one set for coat, hair, tail ...) the points that mostly follow another node are
    # all put on one kept point: their triangles have no area and do not show, and the set itself stays (cutting the
    # set out left the hair in the wrong place: 2026-12-23)
    def kept_slot(sl):
        return sl in own_slot_joint and target(own_slot_joint[sl]) in keep_nodes

    def fold(positions, stride, owner):
        """owner[v] = the slot a point mostly follows; the others' position bytes become a kept point's"""
        keep_v = [v for v, sl in enumerate(owner) if sl is not None and kept_slot(sl)]
        if not keep_v:
            return 0
        a = m.at(positions + stride * keep_v[0])
        anchor = bytes(m.d[a:a + min(stride, 12)])
        n = 0
        for v, sl in enumerate(owner):
            if sl is not None and not kept_slot(sl):
                o = m.at(positions + stride * v)
                m.d[o:o + len(anchor)] = anchor
                n += 1
        return n

    refit.folded = 0
    if keep_nodes is not None:
        lists, seen = m.head(3), set()
        for k in range(m.head(2)):
            kind, arrays = m.rd(lists + 8 * k), m.rd(lists + 8 * k + 4)
            if arrays in seen:
                continue
            seen.add(arrays)
            if kind == 0x10000:
                for a in range(4):
                    desc = arrays + 16 * a
                    if m.rd(desc) == 1025 and m.rd(desc + 8) == 24:
                        base_p, owner = m.rd(desc + 12), []
                        for v in range(m.rd(desc + 4)):
                            w = struct.unpack_from(">f", m.d, m.at(base_p + 24 * v + 20))[0]
                            owner.append(m.rd(base_p + 24 * v + (12 if w >= 0.5 else 16)))
                        refit.folded += fold(base_p, 24, owner)
                continue
            kind_p, count_p = struct.unpack_from(">HH", m.d, m.at(arrays))
            kind_w, count_w = struct.unpack_from(">HH", m.d, m.at(arrays + 40))
            if not kind_w or not kind_p:
                continue
            stride = 12 if kind_p == 1 else 6
            wp = m.rd(arrays + 44)
            owner = [None] * count_p
            if kind_w == 8:
                nr, rp = struct.unpack_from(">H", m.d, m.at(arrays + 50))[0], m.rd(arrays + 52)
                for v in range(min(nr, count_p)):
                    cnt, first = struct.unpack_from(">HH", m.d, m.at(rp + 4 * v))
                    best = max((struct.unpack_from(">HH", m.d, m.at(wp + 4 * (first + i))) for i in range(cnt)), key=lambda e: e[1], default=None)
                    owner[v] = best[0] if best else None
            elif kind_w == 1:
                for v in range(min(count_w, count_p)):
                    o = m.at(wp + 4 * v)
                    owner[v] = m.d[o] if struct.unpack_from(">H", m.d, o + 2)[0] >= 8192 else m.d[o + 1]
            refit.folded += fold(m.rd(arrays + 4), stride, owner)
    # skin weights name matrix slots too
    lists, done = m.head(3), set()
    for k in range(m.head(2)):
        kind, arrays = m.rd(lists + 8 * k), m.rd(lists + 8 * k + 4)
        if arrays in done:
            continue
        done.add(arrays)
        if kind == 0x10000:
            for a in range(4):
                desc = arrays + 16 * a
                if m.rd(desc) == 1025 and m.rd(desc + 8) == 24:
                    for v in range(m.rd(desc + 4)):
                        for c in (12, 16):
                            o = m.rd(desc + 12) + 24 * v + c
                            if m.rd(o) in slot_of:
                                m.wr(o, slot_of[m.rd(o)])
            continue
        kind_w, count = struct.unpack_from(">HH", m.d, m.at(arrays + 40))
        ptr = m.rd(arrays + 44)
        for v in range(count):
            o = m.at(ptr + 4 * v)
            if kind_w == 8:
                s = struct.unpack_from(">H", m.d, o)[0]
                if s in slot_of:
                    struct.pack_into(">H", m.d, o, slot_of[s])
            elif kind_w == 1:
                for c in (0, 1):
                    if m.d[o + c] in slot_of:
                        m.d[o + c] = slot_of[m.d[o + c]]
            elif kind_w:
                raise ValueError("skin weights of kind %d are not handled" % kind_w)
    # the new bone table goes at the end of the model's data; the object header points at it
    nof0 = m.chunk[b"NOF0"]
    table = b"".join(bytes(n) for n in nodes)
    pad = -(nof0 - m.base) % 0x20
    at = nof0 - m.base + pad
    add = b"\0" * pad + table
    add += b"\0" * (-len(add) % 0x20)
    riders_light(m, b)
    m.wr(m.obj + 0x10 + 4 * 6, len(nodes))
    m.wr(m.obj + 0x10 + 4 * 7, b.head(7))
    m.wr(m.obj + 0x10 + 4 * 8, at)
    m.wr(m.obj + 0x10 + 4 * 9, npal)
    d = bytearray(m.d[:nof0]) + add + m.d[nof0:]
    ngob = m.chunk[b"NGOB"]
    struct.pack_into("<I", d, ngob + 4, le32(d, ngob + 4) + len(add))
    nof0 += len(add)
    struct.pack_into(">I", d, 16, nof0 - m.base)
    struct.pack_into(">I", d, 20, nof0)
    names = m.texture_names()
    for p in parts:
        if p[0] == 0 and p[1] == 0:
            p[2] = bytes(d)
        if p[0] == 0 and p[1] == 1:
            p[2] = texture_archive(names, body_dir)
    return write_archive(parts), kept, len(names), npal


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("body")
    ap.add_argument("base")
    ap.add_argument("out")
    ap.add_argument("--drop-sets", default="", help="mesh sets left out, by number (parts the character does not show)")
    a = ap.parse_args()
    drop = {int(x) for x in a.drop_sets.replace(",", " ").split()}
    try:
        pack, kept, ntex, npal = refit(a.body, open(a.base, "rb").read(), drop)
    except (ValueError, OSError, StopIteration, struct.error) as e:
        sys.exit("ERROR %s" % e)
    os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
    with open(a.out, "wb") as f:
        f.write(pack)
    print("DONE %d mesh sets, %d textures, %d matrix slots" % (kept, ntex, npal))


if __name__ == "__main__":
    main()
