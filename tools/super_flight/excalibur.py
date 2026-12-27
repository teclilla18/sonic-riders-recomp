#!/usr/bin/env python3
"""Excalibur Sonic and his sword from rockymodsepik's "Black Knight Sonic" (Sonic Frontiers mod), on Riders' own 71-joint racer:
    python excalibur.py <unpacked supersonic.pac (pac.py)> <bind.bin> <out folder>       (numpy, Pillow)
bind.bin: the racer's inverse bind matrices as the game has them (per joint i32 parent, 12 f32). Both rigs stand in a T, so every
joint is moved to its Riders place, turned and stretched along its limb. Out: body.rrbody, sword.rrbody ("RSB1", as super_body.py)
and ability-card.png (the sword)."""
import math, os, struct, sys
import numpy as np
from PIL import Image, ImageFilter
import hhmodel

src, bind, out = sys.argv[1:4]
B = np.fromfile(bind, "<i4").reshape(-1, 13)
J = []
for r in B:
    m = np.eye(4); m[:3] = r[1:].copy().view("<f4").reshape(3, 4); J.append(np.linalg.inv(m)[:3, 3])
J = np.array(J)
nodes, meshes = hhmodel.read(os.path.join(src, "chr_supersonic.model"))
U = .01                                                              # the mod's model is in centimetres
F = {n: np.linalg.inv(m)[:3, 3] * U for n, _, m in nodes}
S = 1.12                                                             # Riders' Sonic against Frontiers', across the limbs

def limb(f0, f1, j, r1, wide):  # Frontiers segment f0 -> f1 onto Riders' joint j -> point r1
    a, b = F[f1] - F[f0], r1 - J[j]; la, lb = np.linalg.norm(a), np.linalg.norm(b); a, b = a / la, b / lb
    v, c = np.cross(a, b), a @ b; K = np.array([[0, -v[2], v[1]], [v[2], 0, -v[0]], [-v[1], v[0], 0]]); R = np.eye(3) + K + K @ K / (1 + c)
    M = R @ (wide * np.eye(3) + (lb / la - wide) * np.outer(a, a))
    return j, M, J[j] - M @ F[f0]
def place(f0, j, s, at=None): return j, s * np.eye(3), (J[j] if at is None else at) - s * F[f0]
LIFT = .68                                                         # the metal's shine is painted dark in the mod's pictures
HEAD, HAND, FOOT = 1.0, 1.2, 1.2
T = {"Hips": limb("Hips", "Spine1", 5, J[7], S), "Spine": limb("Hips", "Spine1", 6, J[7], S), "Spine1": limb("Spine1", "Neck", 7, J[8], S),
     "Head": place("Head", 9, HEAD)}
T["Hips"] = (5, T["Hips"][1], J[5] - T["Hips"][1] @ F["Hips"]); T["Spine"] = (6, T["Hips"][1], T["Hips"][2])
T["Pelvis"] = T["Tail"] = T["Hips"]; T["Neck"] = T["Spine1"]
for s, arm, leg in (("L", 30, 60), ("R", 40, 65)):
    T["Shoulder_" + s] = (arm,) + T["Spine1"][1:]
    T["UpperArm_" + s] = limb("UpperArm_" + s, "ForeArm_" + s, arm + 1, J[arm + 2], S)
    T["ForeArm_" + s] = limb("ForeArm_" + s, "Hand_" + s, arm + 2, J[arm + 3], S)
    T["Hand_" + s] = place("Hand_" + s, arm + 3, HAND)
    for f in ("Index", "Middle", "Ring", "Pinky"):  # the fingers on two joints of Riders' hand shapes, which the armour does not use: rr_anim.c curls them
        T[f + "1_" + s] = (arm + 4,) + T["Hand_" + s][1:]; T[f + "2_" + s] = (arm + 5,) + T["Hand_" + s][1:]
    T["Thigh_" + s] = limb("Thigh_" + s, "Calf_" + s, leg, J[leg + 1], S)
    T["Calf_" + s] = limb("Calf_" + s, "Foot_" + s, leg + 1, J[leg + 2], S)
    sole = J[leg + 2].copy(); sole[1] = J[70][1] + FOOT * F["Foot_" + s][1]
    T["Foot_" + s] = place("Foot_" + s, leg + 2, FOOT, sole)
    T["Toe_" + s] = (leg + 3,) + T["Foot_" + s][1:]
parent = {n: (nodes[p][0] if p >= 0 else None) for n, p, _ in nodes}
def of(n):
    while n not in T: n = parent[n]
    return n

def corners(m):
    P = m[(0, 0)] * U; N = m[(3, 0)]; W = m[(1, 0)]; I = m[(2, 0)].astype(int); nb = len(m["bones"])
    name = [of(nodes[b][0]) for b in m["bones"]]
    p, n, w, j = np.zeros_like(P), np.zeros_like(P), np.zeros((len(P), 4)), np.zeros((len(P), 4), "u1")
    for v in range(len(P)):
        g = {}
        for k in range(4):
            if W[v, k] > 0: g[name[min(I[v, k], nb - 1)]] = g.get(name[min(I[v, k], nb - 1)], 0) + W[v, k]
        s = sum(g.values()); acc = {}
        for b, a in g.items():
            t, M, o = T[b]; p[v] += a / s * (M @ P[v] + o); n[v] += a / s * (np.linalg.inv(M).T @ N[v]); acc[t] = acc.get(t, 0) + a / s
        for k, (t, a) in enumerate(sorted(acc.items(), key=lambda x: -x[1])[:4]): w[v, k], j[v, k] = a, t
        w[v] /= w[v].sum(); n[v] /= np.linalg.norm(n[v]) or 1
    uv = m[(5, 0)]; r = []
    for t in m["tri"]:
        lo = np.floor(uv[t].min(0) + 1e-4)
        for v in t: r.append(struct.pack("<12f4B", *p[v], *n[v], *(uv[v] - lo), *w[v], *map(int, j[v])))
    return b"".join(r), p
def picture(name, most):
    im = Image.open(os.path.join(src, name)).convert("RGBA")
    if max(im.size) > most: im = im.resize([max(1, a * most // max(im.size)) for a in im.size], Image.LANCZOS)
    a = np.array(im); a[..., 3] = 255; a[..., :3] = np.clip(255 * 1.08 * (a[..., :3] / 255.) ** LIFT, 0, 255)
    return a
def write(path, parts):  # "RSB1", u32 textures, u32 vertices; per texture u32 w h first count, RGBA; the vertices
    blob, first, data = b"", 0, b""
    for px, v in parts:
        n = len(v) // 52; blob += struct.pack("<4I", px.shape[1], px.shape[0], first, n) + px.tobytes(); first += n; data += v
    open(path, "wb").write(b"RSB1" + struct.pack("<2I", len(parts), first) + blob + data); print(path, len(parts), "textures", first // 3, "triangles")

os.makedirs(out, exist_ok=True)
by = {m["material"]: m for m in meshes}; body = []
for mat, tex in (("bodyd", "CH_EXSO_BODY_DIF_M3.dds"), ("bodyagain", "CH_EXSO_BODY02_DIF.dds"), ("helm", "CH_EXSO_HELM_DIF_M3.dds")):
    v, p = corners(by[mat]); body.append((picture(tex, 512), v)); print(mat, p.min(0).round(3), p.max(0).round(3))
write(os.path.join(out, "body.rrbody"), body)
grip = F["Eff_Hand_R"] if "Eff_Hand_R" in F else F["Hand_R"] + np.array([-.081, -.03, 0])
SWORD = 1.08; T["Hand_R"] = (43, SWORD * np.eye(3), J[43] + HAND * (grip - F["Hand_R"]) - SWORD * grip)
v, p = corners(by["swordo"]); sword = picture("CH_EXSO_SWD_DIF_M3.dds", 512); write(os.path.join(out, "sword.rrbody"), [(sword, v)]); print("sword", p.min(0).round(3), p.max(0).round(3), "hand", J[43].round(3))

# the ability list's picture: the sword from its flat side, point up to the right
m = by["swordo"]; P = m[(0, 0)] * U; N = m[(3, 0)]; uv = m[(5, 0)]; tri = m["tri"]; C = P.mean(0); w, V = np.linalg.eigh(np.cov((P - C).T))
ax = V[:, 2] * np.sign(V[2, 2]); wide = V[:, 1]; thin = np.cross(ax, wide); a = math.radians(48)
X = (P - C) @ ax; Y = (P - C) @ wide; mid = (X.max() + X.min()) / 2; X = X - mid; Z = (P - C) @ thin
SS = 128 * 6; k = 118 * 6 / (X.max() - X.min()) / 1.0; sx = SS / 2 + k * (X * math.cos(a) - Y * math.sin(a)); sy = SS * .52 - k * (X * math.sin(a) + Y * math.cos(a))
img = np.zeros((SS, SS, 4)); z = np.full((SS, SS), -1e9); th, tw = sword.shape[:2]
NN = np.stack([N @ ax, N @ wide, N @ thin], 1); L = np.array([.3, .45, .84])
for t in tri:
    x, y = sx[t], sy[t]; d = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0])
    x0, x1, y0, y1 = int(max(0, x.min())), int(min(SS - 1, x.max() + 1)), int(max(0, y.min())), int(min(SS - 1, y.max() + 1))
    if abs(d) < 1e-6 or x1 < x0 or y1 < y0: continue
    gx, gy = np.meshgrid(np.arange(x0, x1 + 1), np.arange(y0, y1 + 1))
    w1 = ((gx - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (gy - y[0])) / d; w2 = ((x[1] - x[0]) * (gy - y[0]) - (gx - x[0]) * (y[1] - y[0])) / d; w0 = 1 - w1 - w2
    zz = w0 * Z[t[0]] + w1 * Z[t[1]] + w2 * Z[t[2]]; ok = (w0 >= -.002) & (w1 >= -.002) & (w2 >= -.002) & (zz > z[y0:y1 + 1, x0:x1 + 1])
    q = w0[..., None] * uv[t[0]] + w1[..., None] * uv[t[1]] + w2[..., None] * uv[t[2]]
    c = sword[(q[..., 1] % 1 * th).astype(int) % th, (q[..., 0] % 1 * tw).astype(int) % tw, :3] / 255.
    nn = w0[..., None] * NN[t[0]] + w1[..., None] * NN[t[1]] + w2[..., None] * NN[t[2]]; lit = .75 + .6 * np.abs(nn @ L)[..., None]
    z[y0:y1 + 1, x0:x1 + 1][ok] = zz[ok]; img[y0:y1 + 1, x0:x1 + 1][ok] = np.concatenate([np.clip(c * lit * 1.15, 0, 1), np.ones(c.shape[:2] + (1,))], 2)[ok]
im = Image.fromarray((img * 255).astype("uint8"), "RGBA"); al = im.split()[3]; edge = Image.new("RGBA", im.size, (24, 34, 80, 255))
edge.putalpha(al.filter(ImageFilter.MaxFilter(9))); edge.alpha_composite(im); edge.resize((128, 128), Image.LANCZOS).save(os.path.join(out, "ability-card.png"), optimize=True)
