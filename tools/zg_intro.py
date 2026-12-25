"""The walk-up before the countdown ("start" clip, animation 86) of an added character's riding sets.

A riding set (P<letter>O board, S skates, B bikes) holds one clip whose name ends in "_start": the 70 frames in front
of the camera. This puts another one in its place:
  other_start(set, donor set)   the same clip of another racer of the player's own game (all racers share one skeleton)
  own_start(set, glb, clip, pack)   the character's own from Zero Gravity (the converted character.glb), written as a
                                game clip for the re-fitted body `pack`: every joint takes the turn of its Zero
                                Gravity joint, the pelvis its place, the board (node 1) the place of the other game's.
Everything is built on the player's machine from their own discs; nothing of it belongs in this repository."""
import json, math, struct, sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from zg_refit_racer import FOLLOW, Model, archive_parts, unpack, write_archive

B = 0x20  # offsets in a clip count from behind its NGIF chunk


def _parts(d):
    return archive_parts(unpack(d) if d[:1] == b"\x80" else d)


def start_part(parts):
    for p in parts:
        if p[2] and p[2][:4] == b"NGIF" and p[2].find(b"_start.gnm") > 0:
            return p
    raise ValueError("no start clip in this set")


def other_start(riding_set, donor_set):
    parts = _parts(riding_set)
    start_part(parts)[2] = start_part(_parts(donor_set))[2]
    return write_archive(parts)


# --- small matrix helpers (3x4 rows) ---
def mul(a, b):
    return [[sum(a[r][k] * b[k][c] for k in range(3)) + (a[r][3] if c == 3 else 0) for c in range(4)] for r in range(3)]


def inv(m):
    (a, b, c, _), (d, e, f, _), (g, h, i, _) = m
    det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g)
    r = [[(e * i - f * h) / det, (c * h - b * i) / det, (b * f - c * e) / det],
         [(f * g - d * i) / det, (a * i - c * g) / det, (c * d - a * f) / det],
         [(d * h - e * g) / det, (b * g - a * h) / det, (a * e - b * d) / det]]
    return [r[k] + [-sum(r[k][q] * m[q][3] for q in range(3))] for k in range(3)]


def turn_only(m):
    """The matrix's turn without its size or place."""
    cols = []
    for c in range(3):
        v = [m[r][c] for r in range(3)]
        n = math.sqrt(sum(x * x for x in v)) or 1.0
        cols.append([x / n for x in v])
    return [[cols[c][r] for c in range(3)] + [0.0] for r in range(3)]


def euler(m, xzy):
    """Angles (x, y, z) of a turn: Rz Ry Rx, or Ry Rz Rx for the joints that turn in the order X, Z, Y."""
    if not xzy:
        y = math.asin(max(-1.0, min(1.0, -m[2][0])))
        if abs(m[2][0]) < 0.99999:
            return math.atan2(m[2][1], m[2][2]), y, math.atan2(m[1][0], m[0][0])
        return 0.0, y, math.atan2(-m[0][1], m[1][1])
    z = math.asin(max(-1.0, min(1.0, m[1][0])))
    if abs(m[1][0]) < 0.99999:
        return math.atan2(-m[1][2], m[1][1]), math.atan2(-m[2][0], m[0][0]), z
    return 0.0, math.atan2(m[0][2], m[2][2]), z


def from_euler(x, y, z, xzy):
    cx, sx, cy, sy, cz, sz = math.cos(x), math.sin(x), math.cos(y), math.sin(y), math.cos(z), math.sin(z)
    X = [[1, 0, 0, 0], [0, cx, -sx, 0], [0, sx, cx, 0]]
    Y = [[cy, 0, sy, 0], [0, 1, 0, 0], [-sy, 0, cy, 0]]
    Z = [[cz, -sz, 0, 0], [sz, cz, 0, 0], [0, 0, 1, 0]]
    return mul(Y, mul(Z, X)) if xzy else mul(Z, mul(Y, X))


class Glb:
    def __init__(self, path):
        b = open(path, "rb").read()
        n = struct.unpack_from("<I", b, 12)[0]
        self.j, self.b = json.loads(b[20:20 + n]), b[28 + n:]
        self.joints = self.j["skins"][0]["joints"]
        self.parent = {c: i for i, nd in enumerate(self.j["nodes"]) for c in nd.get("children", [])}
        ib = self.values(self.j["skins"][0]["inverseBindMatrices"])
        self.ib = [[[m[c * 4 + r] for c in range(4)] for r in range(3)] for m in ib]

    def values(self, a):
        A = self.j["accessors"][a]
        V = self.j["bufferViews"][A["bufferView"]]
        k = {"SCALAR": 1, "VEC3": 3, "VEC4": 4, "MAT4": 16}[A["type"]]
        o, st = V.get("byteOffset", 0) + A.get("byteOffset", 0), V.get("byteStride") or 4 * k
        return [struct.unpack_from("<%df" % k, self.b, o + st * i) for i in range(A["count"])]

    def clip(self, name):
        a = next((x for x in self.j["animations"] if x["name"] == name), None)
        if a is None:
            raise ValueError("%s has no clip %s" % (name, name))
        tr = {}
        for ch in a["channels"]:
            s = a["samplers"][ch["sampler"]]
            tr[(ch["target"]["node"], ch["target"]["path"])] = ([t[0] for t in self.values(s["input"])], self.values(s["output"]), s.get("interpolation", "LINEAR"))
        return tr

    def world(self, tr, t):
        """Every joint's place at time t."""
        done = {}

        def val(n, path, rest):
            k = tr.get((n, path))
            if not k:
                return rest
            times, v, how = k
            i = max([q for q in range(len(times)) if times[q] <= t + 1e-6], default=0)
            if i + 1 >= len(times) or how == "STEP":
                return v[i]
            u = max(0.0, min(1.0, (t - times[i]) / (times[i + 1] - times[i])))
            a, b = v[i], v[i + 1]
            if path == "rotation":
                if sum(p * q for p, q in zip(a, b)) < 0:
                    b = [-x for x in b]
                q = [p + (r - p) * u for p, r in zip(a, b)]
                n2 = math.sqrt(sum(x * x for x in q))
                return [x / n2 for x in q]
            return [p + (r - p) * u for p, r in zip(a, b)]

        def at(n):
            if n in done:
                return done[n]
            nd = self.j["nodes"][n]
            T = val(n, "translation", nd.get("translation", (0, 0, 0)))
            x, y, z, w = val(n, "rotation", nd.get("rotation", (0, 0, 0, 1)))
            S = val(n, "scale", nd.get("scale", (1, 1, 1)))
            R = [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                 [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                 [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]
            m = [[R[r][c] * S[c] for c in range(3)] + [T[r]] for r in range(3)]
            done[n] = mul(at(self.parent[n]), m) if n in self.parent else m
            return done[n]
        return [at(n) for n in self.joints]


def write_clip(template, tracks):
    """The template clip with its joint tracks replaced: tracks = [(node, flags, mode, [(frame, value) ...])]; what the
    template says about shown and hidden parts (hand shapes) stays."""
    be = struct.unpack_from
    head = B + be(">I", template, 0x28)[0]
    typ, first, last, count, table, rate = be(">IffIIf", template, head)
    subs = []
    for i in range(count):
        s = be(">10I", template, B + table + 40 * i)
        if not s[0] & 0x3FF00:
            subs.append((s, bytes(template[B + s[9]:B + s[9] + s[7] * s[8]])))
    for node, flags, mode, keys in tracks:
        raw = b"".join(struct.pack(">hhhh", int(f), *v) if flags & 0x3800 else struct.pack(">ff", f, v) for f, v in keys)
        s = [flags, mode, node, *be(">4I", struct.pack(">4f", first, last, first, last)), len(keys), 8, 0]
        subs.append((s, raw))
    # the game walks the joints and this list side by side: by joint, then place, turn, shown or hidden
    subs.sort(key=lambda e: (e[0][2], 0 if e[0][0] & 0x700 else 1 if e[0][0] & 0x3800 else 2, e[0][0]))
    body = bytearray(b"NGMO" + struct.pack("<I", 0) + struct.pack(">II", 0, 0))
    rows = []
    for s, raw in subs:
        rows.append(len(body))
        body += raw
    table = len(body)
    fix = []
    for (s, _), at in zip(subs, rows):
        fix.append(len(body) + 36)
        body += struct.pack(">10I", *s[:9], at)
    body += b"\0" * (-len(body) % 8)
    h = len(body)
    body += struct.pack(">IffIIf", typ, first, last, len(subs), table, rate)
    fix.append(h + 16)
    body += b"\0" * (-len(body) % 0x20)
    struct.pack_into("<I", body, 4, len(body) - 8)
    struct.pack_into(">I", body, 8, h)
    nof = struct.pack(">II", len(fix), 0) + b"".join(struct.pack(">I", x) for x in fix)
    nof += b"\0" * (-(len(nof) + 8) % 0x20)
    tail = template[template.find(b"NFN0"):]
    ngif = struct.pack(">4s", b"NGIF") + struct.pack("<I", 0x18) + struct.pack(">6I", 1, B, len(body), B + len(body), 8 + len(nof), 1)
    return ngif + bytes(body) + b"NOF0" + struct.pack("<I", len(nof)) + nof + tail


def own_start(riding_set, glb_path, clip, pack, base_binds=None, gear=True):
    parts = _parts(riding_set)
    part = start_part(parts)
    model = next(p[2] for p in _parts(pack) if p[0] == 0 and p[1] == 0)
    nodes = Model(model).nodes()
    N = len(nodes)
    flags = [struct.unpack_from(">I", n, 0)[0] for n in nodes]
    parent = [struct.unpack_from(">h", n, 6)[0] for n in nodes]
    T = [struct.unpack_from(">3f", n, 12) for n in nodes]
    A = [struct.unpack_from(">3i", n, 24) for n in nodes]
    unit = 2 * math.pi / 65536
    xzy = [(f & 0xF00) == 0x100 for f in flags]
    local = []
    for i in range(N):
        m = from_euler(*(x * unit for x in A[i]), xzy[i])
        local.append([m[r][:3] + [T[i][r]] for r in range(3)])
    rest = []
    for i in range(N):
        rest.append(mul(rest[parent[i]], local[i]) if parent[i] >= 0 else local[i])
    # where the parts hang at rest: the inverse bind matrices (a few joints' own angles say something else)
    hang = [rest[i] if flags[i] & 8 else inv([list(struct.unpack_from(">4f", nodes[i], 48 + 16 * q)) for q in range(3)]) for i in range(N)]
    glb = Glb(glb_path)
    anchor = {}
    for pair in FOLLOW.split():
        j, n = (int(x) for x in pair.split(":"))
        anchor.setdefault(n, j)
    for n in (0, 1, 2, 3):
        anchor.pop(n, None)
    tr = glb.clip(clip)
    be = struct.unpack_from
    head = B + be(">I", part[2], 0x28)[0]
    first, last = be(">ff", part[2], head + 4)
    end = max(k[0][-1] for k in tr.values())
    frames = int(last - first) + 1
    out_r = {n: [] for n in list(anchor) + ([1] if gear else [])}
    out_t = {4: [], **({1: []} if gear else {})}
    bind = [inv(m) for m in glb.ib]
    for f in range(frames):
        w = glb.world(tr, min(end, f / 30.0))
        skin = [mul(w[j], glb.ib[j]) for j in range(len(w))]
        M = [None] * N
        for i in range(N):
            up = M[parent[i]] if parent[i] >= 0 else [[1, 0, 0, 0], [0, 1, 0, 0], [0, 0, 1, 0]]
            here = mul(up, local[i])
            if i == 4:       # the body's place: where the other game's pelvis is, by the same height difference as at rest
                off = [rest[4][r][3] - bind[3][r][3] for r in range(3)]
                at = [w[3][r][3] + off[r] for r in range(3)]
                loc = mul(inv(up), [here[r][:3] + [at[r]] for r in range(3)])
                out_t[4].append((f, [loc[r][3] for r in range(3)]))
                here = [here[r][:3] + [at[r]] for r in range(3)]
            elif i == 1 and gear:   # the board's base: as Zero Gravity's board moves from its place under the feet
                here = [turn_only(skin[64])[r][:3] + [skin[64][r][3]] for r in range(3)]
                loc = mul(inv(up), here)
                out_t[1].append((f, [loc[r][3] for r in range(3)]))
                out_r[1].append((f, euler(turn_only(loc), xzy[1])))
            elif i in anchor:
                g = mul(turn_only(skin[anchor[i]]), turn_only(hang[i]))
                loc = mul(inv(turn_only(up)), g)
                out_r[i].append((f, euler(turn_only(loc), xzy[i])))
                here = [g[r][:3] + [here[r][3]] for r in range(3)]
            M[i] = here
    tracks = []
    for n in sorted(out_t):
        for a in range(3):
            v = [(float(f), p[a]) for f, p in out_t[n]]
            tracks.append((n, 0x101 << a if a == 0 else (0x100 << a) | 1, 0x20002, v))
    for n in sorted(out_r):
        keys = []
        for f, e in out_r[n]:
            keys.append((f, [((int(round(x / unit)) + 0x8000) & 0xFFFF) - 0x8000 for x in e]))
        tracks.append((n, 0x3812, 0x20200, keys))   # eased between its keys (0x20004 holds each)
    part[2] = write_clip(part[2], tracks)
    return write_archive(parts), rest


if __name__ == "__main__":
    # python tools/zg_intro.py <riding set> <character.glb> <clip name> <body pack> <out>   (tests)
    d, _ = own_start(open(sys.argv[1], "rb").read(), sys.argv[2], sys.argv[3], open(sys.argv[4], "rb").read())
    open(sys.argv[5], "wb").write(d)
    print(len(d), "bytes")
