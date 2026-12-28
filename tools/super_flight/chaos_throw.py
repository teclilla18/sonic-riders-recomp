"""Shadow's Chaos Spear throw from the user's own SONIC X SHADOW GENERATIONS (character/shadow.pac), decoded with pac.py and acl_dump:
    python chaos_throw.py <folder with chr_shadow.skl.pxd and run.bin, boost.bin> <throw.rrflight>       (numpy)
run.bin = chr_shadow@attack_c_spear_run (31 samples), boost.bin = ..._boost (41): on the move, and in a boost. Rows as convert.py's; the
game takes the upper body only (rr_run.c rr_chaos_throw)."""
import struct, sys
import numpy as np
import pxd
src, out = sys.argv[1:3]; sk = pxd.skeleton(src + "/chr_shadow.skl.pxd"); I = sk[0].index; R = pxd.rest(sk); hip = R[I("Hips")][1, 3]; blob = b""
def quat(m):
    u, _, v = np.linalg.svd(m); m = u @ v; w = np.sqrt(max(0, 1 + m[0, 0] + m[1, 1] + m[2, 2])) / 2
    if w > .1: q = [(m[2, 1] - m[1, 2]) / 4 / w, (m[0, 2] - m[2, 0]) / 4 / w, (m[1, 0] - m[0, 1]) / 4 / w, w]
    else:
        i = int(np.argmax(np.diag(m))); j, k = (i + 1) % 3, (i + 2) % 3; s = np.sqrt(max(1e-9, 1 + m[i, i] - m[j, j] - m[k, k])) * 2; q = [0] * 4
        q[i] = s / 4; q[j] = (m[j, i] + m[i, j]) / s; q[k] = (m[k, i] + m[i, k]) / s; q[3] = (m[k, j] - m[j, k]) / s
    return np.array(q) / np.linalg.norm(q)
CLIPS = ("run", "boost")
for c in CLIPS:
    dur, W = pxd.clip(f"{src}/{c}.bin", sk); P = lambda f, n: W[f][I(n)][:3, 3]; mean = np.mean([P(f, "Hips") for f in range(len(W))], 0); rows = []; last = None
    for f in range(len(W)):
        r = [*((P(f, "Hips") - mean) / hip)]; qs = [quat(W[f][I(n)][:3, :3] @ np.linalg.inv(R[I(n)][:3, :3])) for n in ("Hips", "Spine1", "Spine1", "Head", "Shoulder_L", "Hand_L", "Shoulder_R", "Hand_R")]
        if last is not None: qs = [q if q @ l >= 0 else -q for q, l in zip(qs, last)]
        last = qs; r += [x for q in qs for x in q]
        u = lambda a, b: (P(f, b) - P(f, a)) / np.linalg.norm(P(f, b) - P(f, a))
        for s in "LR": r += [*u("UpperArm_" + s, "ForeArm_" + s), *u("ForeArm_" + s, "Hand_" + s)]
        for s in "LR": r += [*u("Thigh_" + s, "Calf_" + s), *u("Calf_" + s, "Foot_" + s), *u("Foot_" + s, "Toe_" + s)]
        rows.append(r)
        if f % 3 == 0: print(c, f, "hands ahead L %.2f R %.2f" % tuple((P(f, "Hand_" + s) - P(f, "Hips"))[2] / hip for s in "LR"), "up L %.2f R %.2f" % tuple((P(f, "Hand_" + s) - P(f, "Hips"))[1] / hip for s in "LR"))
    a = np.array(rows, "<f4"); assert a.shape[1] == 65 and np.isfinite(a).all(); blob += struct.pack("<If", len(a), (len(a) - 1) / dur) + a.tobytes()
open(out, "wb").write(b"RFL1" + struct.pack("<2I", len(CLIPS), 65) + blob)
