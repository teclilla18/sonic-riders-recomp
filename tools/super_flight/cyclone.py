"""Tails' Cyclone for gear/Cyclone/, from the player's own Sonic Frontiers:
    python cyclone.py <Sonic Frontiers>/image/x64/raw <acl_dump> <unpacked PT42 of the rider> <work folder> <gear folder>
(numpy, Pillow, lz4; the rider's file: SR_UNPACK="disc:PT42>pt42.bin"). Writes
  gear.glb      the machine as it stands, one material a part
  machine.rrmech  "RMC1", counts, the part of each material, each part's own place, then the clips MOTIONS: rows of (place 3, turn 4) a part, the last
                part = the seat (mech_pose.h reads it)
  ride.rrbike, parts.txt   as tools/bike_dark_rider.py writes them: Tails in the seat; eight clips
The machine folds onto its wheels for the race (boost_power_*) and stands on its feet at rest (ring_max_*); the walk is made here."""
import io, json, os, struct, subprocess, sys
import numpy as np
from PIL import Image
H = os.path.dirname(os.path.abspath(__file__)); sys.path[:0] = [H, os.path.dirname(H)]
import hhmodel, ntsp, pac, pxd
from bike_dark_rider import bend, quat, rider, unit
S, LOW, RAISE, BACK = 0.80, 0.035, 0.03, 0.0      # one of theirs; the wheels above the racer's own ground; the rider in the seat, up and back
FIST = 0.13
MOTIONS = ("fold", "drive", "drive_l", "drive_r", "stand", "shot", "walk")
RIDES = ("boost_power_loop", "boost_power_l_loop", "boost_power_r_loop", "boost_power_l_loop", "boost_power_r_loop", "ring_max_charge_loop", "boost_power_loop", "ring_max_shot_loop")
JOINTS = ("Body", "LaserBlaster", "Pelvis", "Pelvis_L", "Thigh_L", "Calf_L", "Foot_L", "Pelvis_R", "Thigh_R", "Calf_R", "Foot_R")
def rx(a): c, s = np.cos(a), np.sin(a); m = np.eye(4); m[1, 1] = m[2, 2] = c; m[1, 2] = -s; m[2, 1] = s; return m
def main(raw, dump, pack, work, out):
    os.makedirs(work, exist_ok=True); os.makedirs(out, exist_ok=True); A = pac.load(raw + "/character/tailsP.pac")
    def skel(n): open(work + "/s", "wb").write(A[(n, "skl.pxd")]); return pxd.skeleton(work + "/s")
    def clip(n, c, sk):
        open(work + "/a", "wb").write(A[(f"{n}@{c}", "anm.pxd")]); run = lambda k: subprocess.run([dump, work + "/a", work + "/f", str(k)], check=True, stdout=subprocess.DEVNULL); run(2)
        run(round(struct.unpack_from("<f", open(work + "/f", "rb").read(), 8)[0] * 60) + 1); return pxd.clip(work + "/f", sk)[1]
    sk = skel("chr_cyclone"); at = {n: i for i, n in enumerate(sk[0])}; R0 = pxd.rest(sk); st = skel("chr_tailsP"); ta = {n: i for i, n in enumerate(st[0])}; T0 = pxd.rest(st)
    open(work + "/m", "wb").write(A[("chr_cyclone", "model")]); nodes, meshes = hhmodel.read_near(work + "/m"); names = [n[0] for n in nodes]
    P, N, U, J, tris, b = [], [], [], [], [], 0
    for m in meshes:
        if "canopy" in m["material"]: continue
        v = m[(0, 0)][:, :3]; pal = m["bones2"] if m["bones2"].max() < len(nodes) else m["bones"]; w = m[(1, 0)]
        P.append(v); N.append(m[(3, 0)][:, :3]); U.append(m[(5, 0)][:, :2]); J.append(pal[m[(2, 0)].astype(int)[np.arange(len(v)), w.argmax(1)]]); tris.append((m["tri"] + b, "eye" in m["material"])); b += len(v)
    P, N, U, J = map(np.concatenate, (P, N, U, J)); part = np.array([JOINTS.index(names[j]) for j in J])
    key = {}; weld = np.array([key.setdefault(tuple(p.round(4)), len(key)) for p in P]); up = list(range(len(key)))
    def root(a):
        while up[a] != a: up[a] = up[up[a]]; a = up[a]
        return a
    for t, _ in tris:
        for x, y, z in weld[t]: up[root(x)] = root(y); up[root(y)] = root(z)
    piece = np.array([root(k) for k in weld]); wheels = []
    for side in "LR":                                      # a wheel: round, thin, on the calf
        j = JOINTS.index("Calf_" + side)
        for c in sorted(set(piece[part == j])):
            q = P[piece == c]; e = np.ptp(q, 0)
            if 0.3 < e[1] < 0.42 and abs(e[1] - e[2]) < 0.02 and e[0] < 0.2: part[piece == c] = 11 + len(wheels); wheels.append(((q.max(0) + q.min(0)) / 2, e[1] / 2)); break
    assert len(wheels) == 2; joint = [at[n] for n in JOINTS] + [at["Calf_L"], at["Calf_R"]]
    pivot = np.array([R0[j][:3, 3] for j in joint[:11]] + [w[0] for w in wheels]); idx = []; tri = np.concatenate([t for t, _ in tris]); eye = np.concatenate([np.full(len(t), e) for t, e in tris])
    for k in range(13): idx.append(tri[(part[tri[:, 0]] == k) & ~eye])
    idx.append(tri[eye]); owner = list(range(13)) + [1]
    def ground(W):                                         # its lowest point on the road
        lo = min(((P[part == k] @ (G := W[joint[k]] @ np.linalg.inv(R0[joint[k]]))[:3, :3].T)[:, 1] + G[1, 3]).min() for k in (6, 10, 11, 12)); W = W.copy(); W[:, 1, 3] -= lo; return W
    def walk(n=60, reach=0.46 / S, lift=0.30 / S, land=0.25, off=0.80, tall=0.22 / S, mid=0.06 / S, sink=0.055 / S):
        """From its own stand. A foot is down from `land` to `off` of the cycle and goes back, then swings ahead in the air. Steps as long and
        as high as the legs allow, and it sinks a little on each foot that lands: heavy (user, 2026-12-30: not tiny and quick). bike_gear.c mech_step has the pace. `tall`: legs straighter than in the stand, or the wheels on the calves scrape. Its knees point to the back: thigh and calf are worked out from where the foot has to be."""
        W0 = clip("chr_cyclone", cy["stand"], sk)[0]; loc = [np.linalg.inv(W0[p]) @ W0[i] if p >= 0 else W0[i] for i, p in enumerate(sk[1])]; r = []
        turn = lambda M, o: (lambda t: t @ rx(o) @ np.linalg.inv(t) @ M)(np.block([[np.eye(3), M[:3, 3:]], [np.zeros((1, 3)), np.ones((1, 1))]]))
        roll = lambda M, o: (lambda t, q: t @ q @ np.linalg.inv(t) @ M)(np.block([[np.eye(3), M[:3, 3:]], [np.zeros((1, 3)), np.ones((1, 1))]]), np.array([[np.cos(o), -np.sin(o), 0, 0], [np.sin(o), np.cos(o), 0, 0], [0, 0, 1, 0], [0, 0, 0, 1.0]]))
        ang = lambda v: np.arctan2(v[1], v[0]); yz = lambda M: np.asarray(M)[1:3, 3]
        for f in range(n):
            W = [None] * len(sk[0]); leg = {}
            for i, p in enumerate(sk[1]):
                W[i] = loc[i] if p < 0 else W[p] @ loc[i]; nm = sk[0][i]; d = nm[-1]
                if nm == "Hips": W[i] = W[i].copy(); W[i][1, 3] -= sink * np.cos(4 * np.pi * (f / n - 0.32))
                elif nm == "Body": a = 0.075 * np.sin(2 * np.pi * (f / n - 0.28)); W[i] = roll(turn(W[i], 0.04 + 0.035 * np.cos(4 * np.pi * (f / n - 0.36))), a)
                elif nm in ("Thigh_L", "Thigh_R"):
                    q = (f / n + (0.5 if d == "R" else 0)) % 1; h, k0, a0 = yz(W0[i]), yz(W0[at["Calf_" + d]]), yz(W0[at["Foot_" + d]])
                    if land <= q < off: y, z = 0.0, reach * (1 - 2 * (q - land) / (off - land))
                    else: u = ((q - off) % 1) / (1 - off + land); y, z = lift * np.sin(np.pi * u) ** 0.8, -reach * np.cos(np.pi * u)
                    H = yz(W[i]); t = np.array([a0[0] - tall + y, a0[1] + mid + z]) - H; l1, l2 = np.hypot(*(k0 - h)), np.hypot(*(a0 - k0))
                    D = min(np.hypot(*t), 0.995 * (l1 + l2)); bend = np.arccos(np.clip((l1 * l1 + D * D - l2 * l2) / (2 * l1 * D), -1, 1))
                    side = np.sign((lambda a, b: a[0] * b[1] - a[1] * b[0])(a0 - h, k0 - h)); a1 = ang(t) + side * bend; knee = l1 * np.array([np.cos(a1), np.sin(a1)])
                    o1 = a1 - ang(k0 - h); o2 = ang(t * D / np.hypot(*t) - knee) - ang(a0 - k0); leg[d] = (o1, o2, 0.35 * np.sin(np.pi * (y / lift)) if y else 0.0); W[i] = turn(W[i], o1)
                elif nm in ("Calf_L", "Calf_R"): W[i] = turn(W[i], leg[d][1] - leg[d][0])
                elif nm in ("Foot_L", "Foot_R"): W[i] = turn(W[i], -leg[d][1] + leg[d][2] * 0.5)
            r.append(np.array(W))
        return r + r[:1]
    cy = {"drive": "boost_power_loop", "drive_l": "boost_power_l_loop", "drive_r": "boost_power_r_loop", "stand": "ring_max_charge_loop", "shot": "ring_max_shot_loop", "fold": "boost_power_start"}
    mo = {k: [ground(W) for W in (walk() if k == "walk" else clip("chr_cyclone", cy[k], sk))] for k in MOTIONS}
    seat0 = mo["drive"][0][at["Cos_Tails"]]; seated = lambda W: W[at["Body"]] @ np.linalg.inv(mo["drive"][0][at["Body"]]) @ seat0    # he is a part of the cockpit
    big = lambda v: np.asarray(v) * S + (0, LOW, 0); blob = b"RMC1" + struct.pack("<4I", 14, 13, len(MOTIONS), 0) + struct.pack("<14I", *owner) + struct.pack("<f", wheels[0][1] * S)
    blob += np.array([big(p) for p in pivot] + [big(seat0[:3, 3])], "<f4").tobytes(); last = None
    for k in MOTIONS:
        a = []
        for W in mo[k]:
            r = []
            for q in range(13): G = W[joint[q]] @ np.linalg.inv(R0[joint[q]]); r.append([*big(G[:3, :3] @ pivot[q] + G[:3, 3]), *quat(G[:3, :3])])
            G = seated(W); r.append([*big(G[:3, 3]), *quat(G[:3, :3] @ seat0[:3, :3].T)]); r = np.array(r)
            if last is not None: r[(r[:, 3:] * last[:, 3:]).sum(1) < 0, 3:] *= -1
            last = r; a.append(r)
        a = np.array(a, "<f4"); blob += struct.pack("<I", len(a)) + a.tobytes(); print(k, len(a), "seat %.2f to %.2f high" % (a[:, 13, 1].min(), a[:, 13, 1].max()))
    open(out + "/machine.rrmech", "wb").write(blob)
    R = rider(pack); place = lambda v: big(seat0[:3, :3] @ v + seat0[:3, 3])
    def row(M):
        D = lambda n: seat0[:3, :3] @ M[ta[n]][:3, :3] @ T0[ta[n]][:3, :3].T; F = lambda n: place(M[ta[n]][:3, 3]); pel = F("Hips") + (0, RAISE, -BACK); hip, sp = D("Hips"), D("Spine1"); V = []
        ch = pel + hip @ (R[6] - R[4]) + sp @ (R[8] - R[6]); qs = [quat(D(n)) for n in ("Hips", "Spine1", "Spine1", "Head", "Shoulder_L", "Hand_L", "Shoulder_R", "Hand_R")]
        for s, c in (("_L", 30), ("_R", 40)):
            sh = ch + sp @ (R[c] - R[8]) + D("Shoulder" + s) @ (R[c + 1] - R[c]); h = unit(F("Middle1" + s) - F("Hand" + s)); wrist = F("Middle1" + s) - FIST * h
            V += [x for v in bend(sh, wrist, np.linalg.norm(R[c + 2] - R[c + 1]), np.linalg.norm(R[c + 3] - R[c + 2]), F("ForeArm" + s) - (F("UpperArm" + s) + F("Hand" + s)) / 2) for x in v]
        for s, c in (("_L", 60), ("_R", 65)):
            V += [x for v in bend(pel + hip @ (R[c] - R[4]), F("Foot" + s), np.linalg.norm(R[c + 1] - R[c]), np.linalg.norm(R[c + 2] - R[c + 1]), F("Calf" + s) - (F("Thigh" + s) + F("Foot" + s)) / 2) for x in v]
            V += [*unit(F("Toe" + s) - F("Foot" + s))]
        return [*(pel / R[4][1]), *[x for q in qs for x in q], *V, 0, 0, 0, 0, 0, 0, 1, 0]
    blob = b"RBK1" + struct.pack("<2I", len(RIDES), 73); done = {}
    for n in RIDES:
        if n not in done:
            a = np.array([row(M) for M in clip("chr_tailsP", n, st)][:-1], "<f4")
            for q in [3 + 4 * i for i in range(8)]:
                for i in range(1, len(a)):
                    if a[i, q:q + 4] @ a[i - 1, q:q + 4] < 0: a[i, q:q + 4] *= -1
            assert a.shape[1] == 73 and np.isfinite(a).all(); done[n] = a
        blob += struct.pack("<If", len(done[n]), 60.0) + done[n].tobytes()
    open(out + "/ride.rrbike", "wb").write(blob)
    open(out + "/parts.txt", "w").write("radius %.5f\nnative 0 %.3f 0\nrest %.5f %.5f %.5f\nhips %.5f %.5f %.5f\npipe 0 %.5f %.5f\n" % (wheels[0][1] * S, LOW, *R[2], *(done[RIDES[0]][0][:3] * R[4][1]), *(big(R0[at['Eff_Jet']][:3, 3])[1:] + (0, -0.10))))
    pic = lambda n: ntsp.load(n, A[(n, "dds")], raw + "/texture_streaming"); x = pic("chr_cyclone_body_abd")[..., :3] / 255.0; shade = pic("chr_cyclone_body_prm")[..., 3:4] / 255.0
    x = np.clip(x * (0.35 + 0.65 * shade) * 1.08, 0, 1); png = []
    for v, k in ((x, 1024), (pic("chr_cyclone_eye_ems")[..., :3] / 255.0, 128)): f = io.BytesIO(); Image.fromarray((v * 255).astype("u1")).resize((k, k), Image.LANCZOS).save(f, "PNG", optimize=True); png.append(f.getvalue())
    P0 = P * S + (0, LOW, 0); P0[:, 1] -= P0[:, 1].min() - LOW; bv, acc, prims, buf = [], [], [], b""
    def put(d, **a):
        nonlocal buf
        bv.append(dict(buffer=0, byteOffset=len(buf), byteLength=len(d))); buf += d + b"\0" * (-len(d) % 4)
        if a: acc.append(dict(bufferView=len(bv) - 1, **a))
    P0 = P * S + (0, LOW, 0); f3 = dict(componentType=5126, type="VEC3", count=len(P0)); put(P0.astype("<f4").tobytes(), min=P0.min(0).tolist(), max=P0.max(0).tolist(), **f3); put((N / np.maximum(np.linalg.norm(N, axis=1, keepdims=True), 1e-6)).astype("<f4").tobytes(), **f3)
    put(U.astype("<f4").tobytes(), componentType=5126, type="VEC2", count=len(U))
    for m, t in enumerate(idx): t = t.astype("<u4"); put(t.tobytes(), componentType=5125, type="SCALAR", count=t.size); prims.append(dict(attributes=dict(POSITION=0, NORMAL=1, TEXCOORD_0=2), indices=3 + m, material=m))
    for p in png: put(p)
    mats = [dict(name=n, pbrMetallicRoughness=dict(baseColorTexture=dict(index=int(i == 13)), metallicFactor=0), **({"extensions": {"KHR_materials_unlit": {}}} if i == 13 else {})) for i, n in enumerate([*JOINTS, "Wheel_L", "Wheel_R", "Eye"])]
    g = dict(asset=dict(version="2.0"), extensionsUsed=["KHR_materials_unlit"], scene=0, scenes=[dict(nodes=[0])], nodes=[dict(mesh=0)], meshes=[dict(primitives=prims)], textures=[dict(source=0), dict(source=1)], images=[dict(bufferView=len(bv) - 2 + i, mimeType="image/png") for i in range(2)], materials=mats, accessors=acc, bufferViews=bv, buffers=[dict(byteLength=len(buf))])
    j = json.dumps(g).encode(); j += b" " * (-len(j) % 4); open(out + "/gear.glb", "wb").write(struct.pack("<4s2I", b"glTF", 2, 28 + len(j) + len(buf)) + struct.pack("<I4s", len(j), b"JSON") + j + struct.pack("<I4s", len(buf), b"BIN\0") + buf)
    print("machine", P0.min(0).round(2), P0.max(0).round(2), sum(map(len, idx)), "triangles", {n: (np.array(big(R0[at[n]][:3, 3])) - 0).round(3).tolist() for n in ("Eff_Jet", "Eff_LaserBlaster", "Eff_MainCannon", "Eff_SubCannon")})
    return P0, U, idx, owner
if __name__ == "__main__":
    if len(sys.argv) != 6: raise SystemExit(__doc__)
    main(*sys.argv[1:])
