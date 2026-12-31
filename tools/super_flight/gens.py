"""Sonic Generations files (Hedgehog Engine 1, Havok 2010.2, 32 bit, little endian packfiles) as numpy arrays: archives, models, skeletons, animations."""
import os, struct, sys, tempfile
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import hhmodel

def archive(path):
    b = open(path, "rb").read(); o = 16; r = {}
    while o + 20 <= len(b):
        z, n, s = struct.unpack_from("<3I", b, o)
        if not z: break
        r[b[o + 20:b.index(b"\0", o + 20)].decode("latin1")] = b[o + s:o + s + n]; o += z
    return r
def model(b):
    """hhmodel's (nodes, meshes); this engine's header has no sample chunk: the root stands at 24"""
    with tempfile.TemporaryDirectory() as t:
        p = os.path.join(t, "m"); open(p, "wb").write(b); return hhmodel.read(p, 24)

class Pack:                              # a Havok packfile: the data section, where its pointers go, its objects
    def __init__(s, b):
        sec = lambda i: struct.unpack_from("<7I", b, 0x40 + 0x30 * i + 20); cn, d = sec(0), sec(2); base = d[0]; s.d = b[base:base + d[1]]; s.p = {}; s.o = []
        for o in range(d[1], d[2] - 7, 8):
            a, c = struct.unpack_from("<2I", b, base + o)
            if a != 0xFFFFFFFF: s.p[a] = c
        for o in range(d[2], d[3] - 11, 12):
            a, _, c = struct.unpack_from("<3I", b, base + o)
            if a != 0xFFFFFFFF: s.p[a] = c
        for o in range(d[3], d[4] - 11, 12):
            a, _, c = struct.unpack_from("<3I", b, base + o)
            if a != 0xFFFFFFFF: q = cn[0] + c; s.o.append((a, b[q:b.index(b"\0", q)].decode()))
    def arr(s, o, t, n=1): c, = struct.unpack_from("<i", s.d, o + 4); return np.frombuffer(s.d, t, c * n, s.p[o]).reshape((c, n) if n > 1 else c) if c and o in s.p else np.zeros((0, n) if n > 1 else 0, t)
    def text(s, o): q = s.p.get(o); return None if q is None else s.d[q:s.d.index(b"\0", q)].decode("latin1")
def skeleton(b):
    """names, parents, the reference pose (x y z, x y z w, size)"""
    k = Pack(b); o = next(a for a, n in k.o if n == "hkaSkeleton"); n, = struct.unpack_from("<i", k.d, o + 28); q = k.p[o + 24]; r = k.arr(o + 36, "<f4", 12).astype(float)
    return [k.text(q + 8 * i) for i in range(n)], k.arr(o + 12, "<i2").astype(int), np.c_[r[:, :3], r[:, 4:8], r[:, 8:11]]

# ---- spline compressed animation
def spline(U, P, C, t):                  # degree, knots, control points at t
    n = len(C) - 1; k = n if t >= U[n + 1] else int(np.searchsorted(U, t, side="right")) - 1; k = min(max(k, P), n); d = [C[k - P + j].astype(float) for j in range(P + 1)]
    for r in range(1, P + 1):
        for j in range(P, r - 1, -1): i = j + k - P; w = U[i + P - r + 1] - U[i]; a = (t - U[i]) / w if w else 0.0; d[j] = (1 - a) * d[j - 1] + a * d[j]
    return d[P]
def q40(b):
    v = int.from_bytes(b[:5], "little"); f = [(v >> s & 4095) - 2047 for s in (0, 12, 24)]; x = np.array(f) * 0.000345436; w = np.sqrt(max(0, 1 - x @ x)); w = -w if v >> 38 & 1 else w; return np.insert(x, v >> 36 & 3, w)
def q48(b):
    v = struct.unpack("<3H", b[:6]); sh = (v[1] >> 14 & 2) | (v[0] >> 15 & 1); x = np.array([(k & 0x7FFF) - 16383 for k in v]) * 0.000043161; w = np.sqrt(max(0, 1 - x @ x)); w = -w if v[2] >> 15 else w; return np.insert(x, sh, w)
def q32(b):
    v, = struct.unpack("<I", b[:4]); R = 1 - ((v >> 18) / 1023.0) ** 2; pt = float(v & 0x3FFFF); phi = np.floor(np.sqrt(pt)); th = np.pi / 4 * (pt - phi * phi) / phi if phi > 0 else 0; phi = np.pi / 2 / 511 * phi
    m = np.sqrt(max(0, 1 - R * R)); q = np.array([np.sin(phi) * np.cos(th) * m, np.sin(phi) * np.sin(th) * m, np.cos(phi) * m, R]); return q * [1 - 2 * (v >> 28 & 1), 1 - 2 * (v >> 29 & 1), 1 - 2 * (v >> 30 & 1), 1 - 2 * (v >> 31 & 1)]
QUAT = {0: (q32, 4, 4), 1: (q40, 5, 1), 2: (q48, 6, 2), 5: (lambda b: np.frombuffer(b[:16], "<f4").astype(float), 16, 4)}
def animation(b):
    """seconds, the skeleton's name, bone of each track, frames x tracks x (x y z, x y z w, size)"""
    k = Pack(b); bones = np.zeros(0, int); rig = None; out = None
    for o, n in k.o:
        if n == "hkaAnimationBinding": rig = k.text(o + 8); bones = k.arr(o + 16, "<i2").astype(int)
        if n in ("hkaInterleavedUncompressedAnimation", "hkaSplineCompressedAnimation"): sec, nt = struct.unpack_from("<fi", k.d, o + 12)
        if n == "hkaInterleavedUncompressedAnimation": r = k.arr(o + 40, "<f4", 12).reshape(-1, nt, 12).astype(float); out = np.concatenate([r[..., :3], r[..., 4:8], r[..., 8:11]], 2)
        if n == "hkaSplineCompressedAnimation":
            nf, nb, per, mask = struct.unpack_from("<4i", k.d, o + 40); starts = k.arr(o + 68, "<u4"); D = k.arr(o + 116, "u1").tobytes(); out = np.zeros((nf, nt, 10)); out[..., 6:] = 1
            for i in range(nb):
                f0 = i * (per - 1); fs = range(f0, min(nf, f0 + per)); p = int(starts[i]); M = [struct.unpack_from("<4B", D, p + 4 * j) for j in range(nt)]; p += mask; base = int(starts[i]); al = lambda p, a: base + (p - base + a - 1) // a * a
                def knots(p): n, P = struct.unpack_from("<HB", D, p); return n, P, np.frombuffer(D, "u1", n + P + 2, p + 3).astype(float), p + 3 + n + P + 2
                for j, (q, mt, mr, ms) in enumerate(M):
                    for c0, m, qz, rest in ((0, mt, q & 3, 0.0), (7, ms, q >> 6 & 3, 1.0)):
                        def vec(p):
                            v = np.full((len(fs), 3), rest)
                            if m >> 4:
                                n, P, U, p = knots(p); p = al(p, 4); lo = np.zeros(3); hi = np.zeros(3); dyn = []
                                for a in range(3):
                                    if m >> 4 + a & 1: lo[a], hi[a] = struct.unpack_from("<2f", D, p); p += 8; dyn.append(a)
                                    elif m >> a & 1: v[:, a], = struct.unpack_from("<f", D, p); p += 4
                                t = "u1" if qz == 0 else "<u2"; w = 1 if qz == 0 else 2; C = np.frombuffer(D, t, (n + 1) * len(dyn), p).reshape(n + 1, -1) / (255.0 if w == 1 else 65535.0); p += (n + 1) * len(dyn) * w
                                S = np.array([spline(U, P, C, f - f0) for f in fs])
                                for x, a in enumerate(dyn): v[:, a] = lo[a] + S[:, x] * (hi[a] - lo[a])
                            else:
                                for a in range(3):
                                    if m >> a & 1: v[:, a], = struct.unpack_from("<f", D, p); p += 4
                            return v, al(p, 4)
                        if c0 == 7:      # the turn comes between place and size
                            fn, size, a = QUAT[q >> 2 & 15]
                            if mr >> 4: n, P, U, p = knots(p); p = al(p, a); C = np.array([fn(D[p + size * x:p + size * x + 16]) for x in range(n + 1)]); p += size * (n + 1); r = np.array([spline(U, P, C, f - f0) for f in fs])
                            elif mr & 15: p = al(p, a); r = np.tile(fn(D[p:p + 16]), (len(fs), 1)); p += size
                            else: r = np.tile([0, 0, 0, 1.0], (len(fs), 1))
                            p = al(p, 4); out[f0:f0 + len(fs), j, 3:7] = r / np.maximum(np.linalg.norm(r, axis=1, keepdims=True), 1e-9)
                        v, p = vec(p); out[f0:f0 + len(fs), j, c0:c0 + 3] = v
    return sec, rig, bones if len(bones) else np.arange(nt), out
def matrices(r):
    """rows of x y z, x y z w, size -> 4 x 4"""
    x, y, z, w = np.moveaxis(r[..., 3:7], -1, 0); m = np.zeros(r.shape[:-1] + (4, 4)); m[..., 3, 3] = 1; m[..., :3, 3] = r[..., :3]
    m[..., :3, :3] = np.stack([1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w), 2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w), 2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)], -1).reshape(x.shape + (3, 3)) * r[..., None, 7:]
    return m
def world(skl, anim=None):
    """every joint's place, a picture each (without a clip: the reference pose); clips made for another count of joints keep the rest as it stands"""
    names, par, ref = skl; L = matrices(ref)[None]
    if anim is not None:
        full = np.array(ref)[np.minimum(anim[2][:anim[3].shape[1]], len(names) - 1)]; a = matrices(np.where(np.isfinite(anim[3]).all(-1, keepdims=True), anim[3], full)); L = np.tile(L, (len(a), 1, 1, 1))
        for t, b in enumerate(anim[2][:a.shape[1]]):
            if b < len(names): L[:, b] = a[:, t]
    W = L.copy()
    for i, p in enumerate(par):
        if p >= 0: W[:, i] = W[:, p] @ L[:, i]
    return W
