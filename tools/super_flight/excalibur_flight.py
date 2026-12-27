"""Excalibur Sonic's flying poses from "Black Knight Sonic" by Limitless Possibilites (Sonic Frontiers mod), decoded with acl_dump:
    python excalibur_flight.py <folder with chr_supersonic.skl.pxd and <clip>.bin> <flight.rrflight>       (numpy)
    python excalibur_flight.py <folder A> <attack.rrflight> attack <folder B>     his ten sword attacks (each folder: chr_sonic.skl.pxd and
<clip>.bin, 41 samples): three from A, "Black Knight Sonic" by rockymodsepik, seven from B, the one by Limitless Possibilites
Clips: ahead, left, right (the sword trails at his side), boost ahead, left, right (it points forward), floating. Rows as convert.py's."""
import struct, sys
import numpy as np
import pxd
src, out = sys.argv[1:3]; attack = len(sys.argv) > 3; sk = pxd.skeleton(src + ("/chr_sonic.skl.pxd" if attack else "/chr_supersonic.skl.pxd")); I = sk[0].index; R = pxd.rest(sk)
def quat(m):
    u, _, v = np.linalg.svd(m); m = u @ v  # the moves stretch the hands
    w = np.sqrt(max(0, 1 + m[0, 0] + m[1, 1] + m[2, 2])) / 2
    if w > .1: q = [(m[2, 1] - m[1, 2]) / 4 / w, (m[0, 2] - m[2, 0]) / 4 / w, (m[1, 0] - m[0, 1]) / 4 / w, w]
    else:
        i = int(np.argmax(np.diag(m))); j, k = (i + 1) % 3, (i + 2) % 3; s = np.sqrt(max(1e-9, 1 + m[i, i] - m[j, j] - m[k, k])) * 2; q = [0] * 4
        q[i] = s / 4; q[j] = (m[j, i] + m[i, j]) / s; q[k] = (m[k, i] + m[i, k]) / s; q[3] = (m[k, j] - m[j, k]) / s
    return np.array(q) / np.linalg.norm(q)
hip = R[I("Hips")][1, 3]; blob = b""
CLIPS = ("dash_loop", "dash_l_loop", "dash_r_loop", "boost_loop", "boost_l_loop", "boost_r_loop", "idle_fly_loop")
if attack: CLIPS = ("combo_accel_kick01", "combo_accel_punch01", "combo_accel_kick04", "combo_accel_punch02", "combo_accel_punch05", "skill_combo_finish01_d",
                    "skill_combo_finish01_l", "combo_behind_finish", "combo_tornado", "combo_accel_kick05")
for k, c in enumerate(CLIPS):
    if attack and k == 3 and len(sys.argv) < 5: CLIPS = CLIPS[:3]; break  # the three from A alone
    if attack and k == 3: src = sys.argv[4]; sk = pxd.skeleton(src + "/chr_sonic.skl.pxd"); I = sk[0].index; R = pxd.rest(sk); hip = R[I("Hips")][1, 3]
    dur, W = pxd.clip(f"{src}/{c}.bin", sk); W = W if attack else W[:-1]; P = lambda f, n: W[f][I(n)][:3, 3]; mean = np.mean([P(f, "Hips") for f in range(len(W))], 0); rows = []
    last = None
    for f in range(len(W)):
        go = (P(f, "Hips") - mean) / hip
        if attack and k > 2: go = (P(f, "Hips") - P(0, "Hips") * (1 - f / (len(W) - 1)) - P(len(W) - 1, "Hips") * f / (len(W) - 1)) / hip * (.6, .8, .6)  # he stays with his rival
        r = [*go]; qs = []
        for n in ("Hips", "Spine1", "Spine1", "Head", "Shoulder_L", "Hand_L", "Shoulder_R", "Hand_R"): qs.append(quat(W[f][I(n)][:3, :3] @ np.linalg.inv(R[I(n)][:3, :3])))
        if last is not None: qs = [q if q @ l >= 0 else -q for q, l in zip(qs, last)]
        last = qs; r += [x for q in qs for x in q]
        u = lambda a, b: (P(f, b) - P(f, a)) / np.linalg.norm(P(f, b) - P(f, a))
        for s in "LR": r += [*u("UpperArm_" + s, "ForeArm_" + s), *u("ForeArm_" + s, "Hand_" + s)]
        for s in "LR": r += [*u("Thigh_" + s, "Calf_" + s), *u("Calf_" + s, "Foot_" + s), *u("Foot_" + s, "Toe_" + s)]
        rows.append(r)
    a = np.array(rows, "<f4"); assert a.shape[1] == 65 and np.isfinite(a).all(); fps = len(a) / dur
    blob += struct.pack("<If", len(a), fps) + a.tobytes(); print(c, a.shape, round(fps, 1))
open(out, "wb").write(b"RFL1" + struct.pack("<2I", len(CLIPS), 65) + blob)
