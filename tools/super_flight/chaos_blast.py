"""Shadow's Chaos Blast from the user's own Shadow the Hedgehog disc image (GameCube, USA; only read):
    python chaos_blast.py <disc.iso> <chaos folder> [vgmstream-cli]        (numpy)
blast.rrflight  his own move sh_CB (character/shadow.one: SHADOW.MTP motion 37 on SH.BON), a row a step as convert.py's; it breaks loose near step 110
blast.rrblast   the pieces of the game's "ChaosBlast" effect (common/CommonEffect.one): two spheres, two bundles of lightning, their pictures
blast.wav       the game's own sound of it with his line (sng_jin_cblast_e.adx; needs vgmstream-cli)
Formats: .one = names, sizes, places, PRS packed; .BON / .MTP = nodes and keys (u16 step, half slope, half value; 12 channels a node: the parent's
scale undone, place, turn, scale; the first node has no first three); .DFF / .TXD = RenderWare."""
import math, os, struct, subprocess, sys, tempfile
import numpy as np

def disc(path, want):
    f = open(path, "rb"); h = f.read(0x440); assert h[:6] == b"GUPE8P", "not the USA disc of Shadow the Hedgehog"
    fo, fs = struct.unpack(">II", h[0x424:0x42C]); f.seek(fo); t = f.read(fs); n, = struct.unpack(">I", t[8:12]); names = n * 12
    for i in range(1, n):
        a, b, c = struct.unpack(">III", t[i * 12:i * 12 + 12]); s = names + (a & 0xFFFFFF)
        if not a >> 24 and t[s:t.index(b"\0", s)].decode("latin1").lower() == want.lower(): f.seek(b); return f.read(c)
    raise SystemExit(want + " is not on the disc")
def prs(d):
    o, p, bits, nb = bytearray(), 0, 0, 0
    def bit():
        nonlocal p, bits, nb
        if not nb: bits = d[p]; p += 1; nb = 8
        b = bits & 1; bits >>= 1; nb -= 1; return b
    while True:
        if bit(): o.append(d[p]); p += 1; continue
        if bit():
            v = d[p] | d[p + 1] << 8; p += 2
            if not v: return bytes(o)
            off = (v >> 3) - 8192; n = v & 7
            if n: n += 2
            else: n = d[p] + 1; p += 1
        else: n = bit() * 2; n += bit() + 2; off = d[p] - 256; p += 1
        for _ in range(n): o.append(o[off])
def one(d):
    w, q, out = 0x20 if b"0.50" in d[:0x20] else 0x2C, 0xB0, []
    while d[q] > 32 and b"." in d[q:q + w]: out.append((d[q:q + w].split(b"\0")[0].decode(), struct.unpack("<I", d[q + w + 4:q + w + 8])[0] + 12)); q += 0x38
    return {n: d[a:out[i + 1][1] if i + 1 < len(out) else len(d)] for i, (n, a) in enumerate(out)}
half = lambda h: float(np.frombuffer(struct.pack("<H", h), "<f2")[0])
def bones(b):
    r = [struct.unpack(">4I12f4I", b[0x30 + 0x70 * k:0x80 + 0x70 * k]) for k in range(30)]; par = [-1] * 30; ix = lambda o: (o - 0x30) // 0x70
    def walk(i, p):
        while i is not None:
            par[i] = p
            if r[i][18]: walk(ix(r[i][18]), i)
            i = ix(r[i][19]) if r[i][19] else None
    walk(0, -1); return [(v[4:7], v[8:11], v[12:15]) for v in r], par
def channels(m, idx):
    o = struct.unpack(">3I", m[0x14 + 12 * idx:0x20 + 12 * idx])[1]; p, end, out = o + 0x34, o + struct.unpack(">I", m[o + 8:o + 12])[0], []
    while p < end:
        s, n, _ = struct.unpack(">IHH", m[p:p + 8]); out.append([(a & 0x3FFF, half(b), half(c)) for a, b, c in (struct.unpack(">3H", m[p + 8 + 6 * i:p + 14 + 6 * i]) for i in range(n))]); p += s
    return out
def at(K, f):
    if f <= K[0][0]: return K[0][2]
    for a, b in zip(K, K[1:]):
        if f <= b[0]:
            d = b[0] - a[0] or 1; t = (f - a[0]) / d
            return (2 * t**3 - 3 * t * t + 1) * a[2] + (t**3 - 2 * t * t + t) * a[1] * d + (3 * t * t - 2 * t**3) * b[2] + (t**3 - t * t) * b[1] * d
    return K[-1][2]
def mat(p, r, s):
    (cx, cy, cz), (sx, sy, sz) = map(math.cos, r), map(math.sin, r); m = np.eye(4); m[:3, 3] = p
    m[:3, :3] = np.array([[cz, -sz, 0], [sz, cz, 0], [0, 0, 1]]) @ np.array([[cy, 0, sy], [0, 1, 0], [-sy, 0, cy]]) @ np.array([[1, 0, 0], [0, cx, -sx], [0, sx, cx]]); return m
def pose(rest, par, ch=None, f=0):
    W = []
    for i, r in enumerate(rest):
        m = mat(*r) if ch is None else mat(*[[at(ch[12 * i + 3 * g + k], f) for k in range(3)] for g in range(3)]); W.append(m if par[i] < 0 else W[par[i]] @ m)
    return W
def quat(m):
    u, _, v = np.linalg.svd(m); m = u @ v
    k = np.array([[m[0, 0] - m[1, 1] - m[2, 2], 0, 0, 0], [m[1, 0] + m[0, 1], m[1, 1] - m[0, 0] - m[2, 2], 0, 0], [m[2, 0] + m[0, 2], m[2, 1] + m[1, 2], m[2, 2] - m[0, 0] - m[1, 1], 0],
                  [m[2, 1] - m[1, 2], m[0, 2] - m[2, 0], m[1, 0] - m[0, 1], np.trace(m)]]) / 3
    return np.linalg.eigh(k)[1][:, 3]
PELVIS, CHEST, HEAD = 2, 11, 12; ARM = {"L": (22, 23, 24, 25), "R": (26, 27, 28, 29)}; LEG = {"L": (3, 4, 5, 6), "R": (7, 8, 9, 10)}   # his left = -x: he looks along -z there
def move(bon, mtp, steps=200):
    rest, par = bones(bon); ch = channels(mtp, 37); assert len(ch) == 9 + 29 * 12; T = np.diag([-1.0, 1, -1]); R = pose(rest, par); hip = R[PELVIS][1, 3]; rows, last = [], None
    for f in range(steps):
        W = pose(rest, par, ch, f); P = lambda i: T @ W[i][:3, 3]; q = lambda i: quat(T @ W[i][:3, :3] @ np.linalg.inv(R[i][:3, :3]) @ T); unit = lambda v: v / np.linalg.norm(v)
        qs = [q(i) for i in (PELVIS, CHEST, CHEST, HEAD, CHEST, ARM["L"][3], CHEST, ARM["R"][3])]
        if last: qs = [a if a @ b >= 0 else -a for a, b in zip(qs, last)]
        last = qs; r = [*(P(PELVIS) / hip)] + [x for a in qs for x in a]
        for s in "LR": a, b, c, d = ARM[s]; e = (P(b) + P(c)) / 2; r += [*unit(e - P(a)), *unit(P(d) - e)]
        for s in "LR": a, b, c, d = LEG[s]; r += [*unit(P(b) - P(a)), *unit(P(c) - P(b)), *unit(P(d) - P(c))]
        rows.append(r)
    a = np.array(rows, "<f4"); assert a.shape[1] == 65 and np.isfinite(a).all(); return b"RFL1" + struct.pack("<2I", 1, 65) + struct.pack("<If", len(a), 60.0) + a.tobytes()
def mesh(d):
    def find(o, e):
        while o + 12 <= e:
            t, s, _ = struct.unpack("<3I", d[o:o + 12])
            if t == 0xF: return o + 24
            r = find(o + 12, o + 12 + s) if t in (0x10, 0x1A) else None
            if r: return r
            o += 12 + s
    q = find(0, len(d)); fl, nt, nv, _ = struct.unpack("<4I", d[q:q + 16]); q += 16; col = np.full((nv, 4), 255, np.uint8)
    if fl & 8: col = np.frombuffer(d, np.uint8, 4 * nv, q).reshape(nv, 4); q += 4 * nv
    uv = np.frombuffer(d, "<f4", 2 * nv, q).reshape(nv, 2); q += 8 * nv * max(1, fl >> 16 & 255); tri = np.frombuffer(d, "<u2", 4 * nt, q).reshape(nt, 4); q += 8 * nt + 24
    v = np.frombuffer(d, "<f4", 3 * nv, q).reshape(nv, 3); return v, uv, col[:, 3] / 255.0, tri[:, [1, 0, 3]], tri[:, 2]
def pictures(d):
    out, p = {}, 24 + struct.unpack("<I", d[16:20])[0]
    while p < len(d):
        t, s, _ = struct.unpack("<3I", d[p:p + 12]); r = d[p + 24:p + 12 + s]; p += 12 + s
        if t != 0x15: continue
        fmt, w, h = struct.unpack(">IHH", r[0x58:0x60])
        if fmt >> 8 not in (0x22, 0x42): continue                       # palettes of 565 colours are all that is needed
        n = 256 if fmt & 0x2000 else 16; c = np.array(struct.unpack(f">{n}H", r[0x68:0x68 + 2 * n])); pal = np.stack([(c >> 11) * 255 // 31, (c >> 5 & 63) * 255 // 63, (c & 31) * 255 // 31, c * 0 + 255], 1).astype(np.uint8)
        b = r[0x6C + 2 * n:]; im = np.zeros((h, w, 4), np.uint8); th, k = (4, 0) if n == 256 else (8, 0)
        for y in range(0, h, th):
            for x in range(0, w, 8):
                for i in range(8 * th): im[y + i // 8, x + i % 8] = pal[b[k + i] if n == 256 else b[k + i // 2] >> (0 if i & 1 else 4) & 15]
                k += 8 * th * (2 if n == 256 else 1) // 2
        out[r[0x18:0x38].split(b"\0")[0].decode()] = im
    return out
def main(iso, out, vgm=None):
    s, c = one(disc(iso, "shadow.one")), one(disc(iso, "CommonEffect.one")); open(out + "/blast.rrflight", "wb").write(move(prs(s["SH.BON"]), prs(s["SHADOW.MTP"])))
    pic = pictures(prs(c["COMMONEFFECT.TXD"])); names = ["ef_chbl", "ef_exp", "ef_tnd00", "ef_tnd05", "ef_tnd03", "ef_gunf1"]
    blob = b"RRB1" + struct.pack("<I", len(names))
    for n in names: assert pic[n].shape == (64, 64, 4); blob += pic[n].tobytes()
    parts = []
    for n, texs in (("SPHEREA", [0]), ("SPHEREB", [1]), ("THUNDER", [2, 3]), ("THUNDERB", [4, 3])):
        v, uv, al, tri, m = mesh(prs(c[f"EFFCB{n}.DFF"])); size = np.abs(v).max()
        for k, t in enumerate(texs): parts.append((t, np.concatenate([v / size, uv, al[:, None]], 1)[tri[m == k].reshape(-1)].astype("<f4")))   # radius 1; three corners a triangle
    blob += struct.pack("<I", len(parts))
    for t, a in parts: blob += struct.pack("<2I", t, len(a)) + a.tobytes(); print("piece", t, len(a) // 3, "triangles")
    open(out + "/blast.rrblast", "wb").write(blob)
    if vgm:
        with tempfile.TemporaryDirectory() as d:
            open(d + "/a.adx", "wb").write(disc(iso, "sng_jin_cblast_e.adx")); subprocess.run([vgm, "-o", out + "/blast.wav", d + "/a.adx"], check=True, stdout=subprocess.DEVNULL)
if __name__ == "__main__": main(*sys.argv[1:])
