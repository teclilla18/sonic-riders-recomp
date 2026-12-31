"""Silver on his own Running Gear, from two skins for Sonic Frontiers (their files stay on this machine): the model in its Riders outfit and
the moves on foot from TheyCallMe_Pin's "Authentic Silver", the moves in the air of his psychokinesis from ZEROES_07's "Real Silver".
  python tools/silver_frontiers.py <Authentic's chr_Riders sonic.pac, unpacked> <Real Silver's sonic.pac, unpacked> <acl_dump> <rest> <out folder>
Unpack with tools/super_flight/pac.py; acl_dump is built from tools/super_flight/acl_dump.cpp; rest = the inverse bind matrices of Sonic's 71
joints (3 x 4 big-endian floats, as characters/Blaze/shoes-body.rest). Writes for characters/Silver/running-shoes/:
  character.glb    his model in the game's axes, bound in the pose the game's bodies are bound in, first joint = the hips
  motion-map.ini   which joint of the racer skeleton each of his joints follows, his fingers, what the wind moves
  skate.rrskate    fourteen running clips (rr_anim.c run_set_ready)
  shoes.glb        his boots, the gear's picture on the card"""
import os, struct, subprocess, sys, tempfile
import numpy as np
from PIL import Image
sys.path.insert(1, os.path.join(os.path.dirname(os.path.abspath(__file__)), "super_flight"))
import figure_glb, hhmodel, pxd
from figure_glb import between
from bike_dark_rider import quat

SRC, REAL, DUMP, REST, OUT = sys.argv[1:6]; os.makedirs(OUT, exist_ok=True); OWN = sys.argv[6] if len(sys.argv) > 6 else None  # his own moves of Project '06 (super_flight/psycho_smash.py moves)
EYES = 0.07                              # of the eyes' picture
SCALE = 0.545 / 0.479                    # his hips as high as the racer skeleton's
C = np.diag([-1., 1, 1])                 # the game's world is a mirror image: his left is at -x there
rest = []
for m in np.frombuffer(open(REST, "rb").read(), ">f4").reshape(71, 3, 4): h = np.eye(4); h[:3] = m; rest.append(np.linalg.inv(h))
rest = np.array(rest); at = lambda i: rest[i][:3, 3]


def game(W):
    """their matrices in the game's axes (mirrored: turns conjugated), scaled, without shear"""
    o = np.tile(np.eye(4), (len(W), 1, 1)); r = C @ W[:, :3, :3] @ C; o[:, :3, :3] = r / np.linalg.norm(r, axis=1, keepdims=True); o[:, :3, 3] = W[:, :3, 3] @ C * SCALE; return o


# ---- skeleton, moves
SK = pxd.skeleton(SRC + "/chr_sonic.skl.pxd"); NAMES, PARENT = SK[0], SK[1]; ID = {n: i for i, n in enumerate(NAMES)}
def clip(folder, name):
    with tempfile.TemporaryDirectory() as t:
        p = os.path.join(t, "c"); run = lambda n: subprocess.run([os.path.abspath(DUMP), f"{folder}/chr_sonic@{name}.anm.pxd", p, str(n)], stdout=subprocess.DEVNULL, check=True)
        run(2); seconds, = struct.unpack("<f", open(p, "rb").read(12)[8:]); run(max(2, round(seconds * 60) + 1)); return np.array([game(w) for w in pxd.clip(p, SK)[1]])
def at_times(W, times):                  # between two pictures the nearer one (they are a 60th of a second apart)
    return W[np.clip(np.round(np.asarray(times) * (len(W) - 1)).astype(int), 0, len(W) - 1)]

# ---- the pose the game's bodies are bound in: his own with the legs as far apart, feet turned out; face and quills as in his stance
B = game(pxd.rest(SK)); STAND = clip(SRC, "rot_idle_loop_01"); WT = [None] * len(NAMES); aim = {}
for s, n in (("L", 65), ("R", 60)):
    d = at(n + 3) - at(n + 2); aim.update({ID["Thigh_" + s]: (ID["Calf_" + s], at(n + 1) - at(n)), ID["Calf_" + s]: (ID["Foot_" + s], at(n + 2) - at(n + 1)), ID["Foot_" + s]: (None, d * [1, 0, 1])})
head = ID["Head"]
def under(i, top): return i >= 0 and (i == top or under(PARENT[i], top))
for i, p in enumerate(PARENT):
    b = STAND[0] if i != head and under(i, head) else B
    WT[i] = B[i].copy() if p < 0 else WT[p] @ np.linalg.inv(b[p]) @ b[i]
    if i in aim:
        to, d = aim[i]; f = B[ID["Toe_" + NAMES[i][-1]]][:3, 3] - B[i][:3, 3] if to is None else B[to][:3, 3] - B[i][:3, 3]
        WT[i][:3, :3] = between(f * [1, to is not None, 1], d) @ B[i][:3, :3]
    if NAMES[i] == "Hips": WT[i][:3, 3] = at(4)      # the game puts a model's first joint on the skeleton's hips
WT = np.array(WT)

# ---- model
nodes, meshes = hhmodel.read(SRC + "/chr_sonic.model"); bind = np.array([np.linalg.inv(n[2]) for n in nodes]); node_id = {n[0]: i for i, n in enumerate(nodes)}
owner = []                               # a node the skeleton does not have goes with the nearest one above it that it has
for i in range(len(nodes)):
    while i >= 0 and nodes[i][0] not in ID: i = nodes[i][1]
    owner.append(ID[nodes[i][0]] if i >= 0 else ID["Hips"])
keep = [i for i in range(len(NAMES)) if under(i, ID["Hips"])]; slot = {j: k for k, j in enumerate(keep)}
A = WT @ np.linalg.inv(game(np.array([bind[node_id[n]] if n in node_id else np.eye(4) for n in NAMES])))
def picture(n, alpha=False): return np.asarray(Image.open(f"{SRC}/{n}.dds").convert("RGBA"))[..., :4 if alpha else 3]
LOOK = {"chr_silver_body": ("chr_sonic_fur_abd", 0), "chr_silver_cloth": ("chr_sonic_cloth_abd", 0), "chr_silver_shoe": ("chr_silver_shoe", 0), "chr_silver_glass": ("chr_silver_glass", 0),
        "chr_sonic_eyeR": ("chr_sonic_eye_abd", 0), "chr_sonic_mouth": ("chr_sonic_skin_abd", 0), "chr_silver_light": ("chr_silver_light_abd", 1)}   # picture; 1 = bright by itself
for k in range(1, 9): LOOK[f"chr_silver_fur{k}"] = ("chr_silver_fur_abd", 0)
P = []; N = []; UV = []; J = []; W = []; parts = []; pics = {}; first = 0
for m in meshes:
    if m["material"] not in LOOK: continue
    w = m[(1, 0)] / np.maximum(m[(1, 0)].sum(1, keepdims=True), 1e-9); j = np.array(owner)[m["bones"][np.minimum(m[(2, 0)].astype(int), len(m["bones"]) - 1)]]; w[~np.isin(j, keep)] = 0; w /= np.maximum(w.sum(1, keepdims=True), 1e-9)
    p = np.c_[m[(0, 0)] @ C * SCALE, np.ones(len(w))]; P.append(np.einsum("vk,vkij,vj->vi", w, A[j], p)[:, :3]); n = np.einsum("vk,vkij,vj->vi", w, A[j][..., :3, :3], m[(3, 0)][:, :3] @ C); N.append(n / np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-6))
    uv = m[(5, 0)].copy()
    if m["material"] == "chr_sonic_eyeR":    # the skin's motions turn his pupils out a little; as modelled they stand too close together
        for side in (-1, 1):
            v = P[-1][:, 0] * side > 1e-4; uv[v, 0] -= EYES * np.sign(np.polyfit(np.abs(P[-1][v, 0]), uv[v, 0], 1)[0])
    UV.append(uv); J.append(np.vectorize(lambda x: slot.get(x, 0))(j)); W.append(w); pic, bright = LOOK[m["material"]]; pics.setdefault(pic, picture(pic, pic in ("chr_silver_light_abd", "chr_silver_fur_abd")))
    parts.append((m["material"], m["tri"] + first, pics[pic], bright)); first += len(w)
P, N, UV, J, W = (np.concatenate(x) for x in (P, N, UV, J, W))
# his size: the mod's body is as large as Zero Gravity's Silver, its head and boots are larger (measured on both standing models)
WM = WT.copy()
def resize(names, s, pivot):
    on = np.isin(np.array(keep)[J], [i for i in range(len(NAMES)) if any(under(i, ID[n]) for n in names)]); w = (W * on).sum(1)[:, None]
    P[:] = P + w * (s - 1) * (P - pivot)
    for i in keep:
        if any(under(i, ID[n]) and i != ID[n] for n in names): WM[i][:3, 3] = pivot + s * (WM[i][:3, 3] - pivot)
resize(["Head"], .80, WT[ID["Head"]][:3, 3])
for side in "LR": x = WT[ID["Foot_" + side]][:3, 3].copy(); x[1] = P[:, 1].min(); resize(["Foot_" + side], .76, x)
names = [NAMES[i] for i in keep]; up = [slot.get(PARENT[i], -1) for i in keep]
print("figure", figure_glb.write(OUT + "/character.glb", "Silver", P, N, UV, J, W, parts, names, up, WM[keep]), {q[0]: len(q[1]) for q in parts if "fur" not in q[0]})
boots = [q for q in parts if q[0] == "chr_silver_shoe"]; figure_glb.write(OUT + "/shoes.glb", "Silver's boots", P, N, UV, J, W, boots)

# ---- the motion map
FOLLOW = {"Hips": 4, "Spine": 6, "Spine1": 8, "Neck": 8, "Head": 9, "Pelvis": 4}
for s, arm, leg in (("L", 40, 65), ("R", 30, 60)): FOLLOW.update({f"Shoulder_{s}": arm, f"UpperArm_{s}": arm + 1, f"ForeArm_{s}": arm + 2, f"Hand_{s}": arm + 3, f"Thigh_{s}": leg, f"Calf_{s}": leg + 1, f"Foot_{s}": leg + 2, f"Toe_{s}": leg + 3})
S = lambda n: slot[ID[n]]; f = [f"{S(a)}:{b}" for a, b in FOLLOW.items()]
text = ["# every joint takes the turn of a joint of the racer skeleton; its own bone lengths are kept (tools/silver_frontiers.py)"] + ["follow = " + " ".join(f[i:i + 12]) for i in range(0, len(f), 12)] + ["follow_bones = own"]
for s in "LR": text += [f"finger = {s} {i} {S('Hand_' + s)} " + " ".join(str(S(f"{n}{q}_{s}")) for q in (1, 2, 3)) for i, n in enumerate(("Thumb", "Index", "Middle", "Ring", "Pinky"))]
text += [f"ruffle = {S(n)} {d}" for n, d in (("Needle_U_L", 4), ("Needle_U_C", 4), ("Needle_U_R", 4), ("Needle_B_L", 7), ("Needle_B_C", 6), ("Needle_B_R", 7), ("Tail", 6))]
open(OUT + "/motion-map.ini", "w", newline="\n").write("\n".join(text) + "\n")

# ---- the clips: turns against the bound pose on the joints the game blends, and the hips' height over the road
BONES = [4, 6, 7, 8, 9, 30, 31, 32, 33, 40, 41, 42, 43, 60, 61, 62, 63, 65, 66, 67, 68]; UP = {4: 3, 5: 4, 6: 5, 7: 6, 8: 7, 9: 8, 30: 8, 40: 8, 60: 5, 65: 5}
SOURCE = {b: n for n, b in FOLLOW.items() if n not in ("Neck", "Hips")}; SOURCE[7] = "Spine"; HIPS = ID["Hips"]; Rr = rest[:, :3, :3]; LOW = min((P[:, 1]).min(), 0.)
LEAN, LOOK_UP = 32, .6                   # the hover leans this much further forward than the mod's (he floats upright there), and his head turns back up by this share
def tip(a): c, s = np.cos(np.radians(a)), np.sin(np.radians(a)); return np.array([[1, 0, 0], [0, c, -s], [0, s, c]])
def row(w, lean=0):
    R = {3: Rr[3]}
    for b in BONES: R[b] = tip(lean * (1 - LOOK_UP) if b == 9 else lean) @ w[ID[SOURCE[b]]][:3, :3] @ WT[ID[SOURCE[b]]][:3, :3].T @ Rr[b]
    R[5] = R[4] @ Rr[4].T @ Rr[5]        # the joint between hips and spine is in no clip: it goes with the hips
    return [quat(R[UP.get(b, b - 1)].T @ R[b]) for b in BONES]
def stride(W, n=80, phase=-1.55):        # one pair of steps, from the moment all gaits share
    z = np.array([w[ID["Foot_L"]][2, 3] - w[ID["Foot_R"]][2, 3] for w in W[:-1]]); F = np.fft.fft(z); k = 1 + int(np.argmax(np.abs(F[1:4]))); t = (np.arange(n + 1) / n + (phase - np.angle(F[k])) / (2 * np.pi * k)) % 1.0; print("   strides in the loop:", k); return at_times(W, t)
loop = lambda W, n: at_times(W, np.arange(n + 1) / n)
swing = lambda W, a, b, n: at_times(W, a + (b - a) * (0.5 - 0.5 * np.cos(2 * np.pi * np.arange(n + 1) / n)))      # there and back
once = lambda W, a, b, n: at_times(W, a + (b - a) * np.arange(n) / (n - 1))
walk, run = clip(SRC, "walk_loop"), clip(SRC, "run_loop")
def own(name):                           # a move of Project '06 on these joints: every joint's turn away from the T it was bound in
    r = MOVE["rest"]; W = []; N = dict(Hips="Hips", Spine="Spine", Spine1="Spine1", Head="Head", Neck="Neck", Shoulder_="Shoulder", UpperArm_="Arm", ForeArm_="ForeArm", Hand_="Hand", Thigh_="UpLeg", Calf_="Leg", Foot_="Foot", Toe_="ToeBase")
    pair = [(a + s, dict(L="Left", R="Right")[s] + b) if a.endswith("_") else (a, b) for a, b in N.items() for s in ("LR" if a.endswith("_") else "L")]; ground = min(r["LeftToeBase"][1, 3], r["RightToeBase"][1, 3]); k = B[HIPS][1, 3] / (r["Hips"][1, 3] - ground)
    after = {"Shoulder_": "UpperArm_", "UpperArm_": "ForeArm_", "ForeArm_": "Hand_", "Thigh_": "Calf_", "Calf_": "Foot_"}; C06 = {}; to06 = dict(pair)
    for a, b in pair:                    # the two are not bound in the same T (these arms hang lower): first the bone as it lies there
        n = after.get(a[:-1]); C06[a] = between(WT[ID[n + a[-1]]][:3, 3] - WT[ID[a]][:3, 3], r[to06[n + a[-1]]][:3, 3] - r[b][:3, 3]) if n and a in ID else np.eye(3)
    for s in "LR":
        side = dict(L="Left", R="Right")[s] + "Hand"
        def hold(h, m, t):               # a hand's own axes: along the middle finger, towards the thumb
            x = m - h; x /= np.linalg.norm(x); z = np.cross(x, t - h); z /= np.linalg.norm(z); return np.array([x, np.cross(z, x), z]).T
        C06["Hand_" + s] = hold(*(r[side + k][:3, 3] for k in ("", "Middle1", "Thumb1"))) @ hold(*(WT[ID[k + s]][:3, 3] for k in ("Hand_", "Middle1_", "Thumb1_"))).T
        C06["Foot_" + s] = C06["Toe_" + s] = between((WT[ID["Toe_" + s]][:3, 3] - WT[ID["Foot_" + s]][:3, 3]) * [1, 0, 1], (r[to06["Toe_" + s]][:3, 3] - r[to06["Foot_" + s]][:3, 3]) * [1, 0, 1])   # both stand flat there, only turned out differently
    for p in MOVE["sv_" + name + "_Root"]:
        w = WT.copy()
        for a, b in pair:
            if a in ID: u, _, v = np.linalg.svd(p[b][:3, :3] @ np.linalg.inv(r[b][:3, :3])); w[ID[a]][:3, :3] = u @ v @ C06[a] @ WT[ID[a]][:3, :3]; w[ID[a]][:3, 3] = (p[b][:3, 3] - [0, ground, 0]) * k
        W.append(w)
    return np.array(W)
# his boots are large: how far they stand apart (below 0 = one is in the other), and legs turned outwards at the hips until they do
def boots(w):
    V = []
    for s in "LR":
        at_ = w[HIPS][:3, 3]; last = "Hips"
        for n in ("Thigh_", "Calf_", "Foot_"): D = w[ID[last]][:3, :3] @ WT[ID[last]][:3, :3].T; at_ = at_ + D @ (WM[ID[n + s]][:3, 3] - WM[ID[last]][:3, 3]); last = n + s
        on = np.isin(np.array(keep)[J], [ID["Foot_" + s], ID["Toe_" + s]]); V.append(at_ + (P[(W * on).sum(1) > .9] - WM[ID[last]][:3, 3]) @ (w[ID[last]][:3, :3] @ WT[ID[last]][:3, :3].T).T)
    return V
AXES = np.array([[np.cos(e) * np.cos(a), np.sin(e), np.cos(e) * np.sin(a)] for e in np.radians(range(-75, 90, 15)) for a in np.radians(range(0, 360, 15))])
def apart(w): l, r = (v @ AXES.T for v in boots(w)); return float((l.min(0) - r.max(0)).max())
def spread(W_, a):                       # each leg turned at the hip towards its own side, wherever it points (they trail behind him in the glide)
    o = W_.copy(); c, s_ = np.cos(np.radians(a)), np.sin(np.radians(a))
    for s in "LR":
        leg = [ID[n + s] for n in ("Thigh_", "Calf_", "Foot_", "Toe_")]; rest_leg = WM[ID["Foot_" + s]][:3, 3] - WM[ID["Thigh_" + s]][:3, 3]; k = np.sign(WT[ID["Foot_" + s]][0, 3])
        for w in o:
            d = w[ID["Thigh_" + s]][:3, :3] @ WT[ID["Thigh_" + s]][:3, :3].T @ rest_leg; x = np.cross(d, [k, 0, 0]); x /= np.linalg.norm(x); K = np.array([[0, -x[2], x[1]], [x[2], 0, -x[0]], [-x[1], x[0], 0]]); w[leg[:2], :3, :3] = (np.eye(3) + s_ * K + (1 - c) * K @ K) @ w[leg[:2], :3, :3]   # not the foot: its sole stays on the road (user, 2026-12-30)
    return o
def clear(W_, least=.03, most=30):       # most: running with the legs far apart is a waddle (user, 2026-12-30)
    for a in range(0, most + 1): 
        o = spread(W_, a); g = min(map(apart, o[::6]))
        if g >= least: break
    print("   legs %d degrees outwards, boots %.3f apart" % (a, g)); return o
def plant(W_):                            # the lowest point of his soles on the road
    o = W_.copy(); o[:, HIPS, 1, 3] -= min(min(v[:, 1].min() for v in boots(w)) for w in o) - SOLE; return o
SOLE = min(v[:, 1].min() for v in boots(WT))
SET = [loop(STAND, 120), stride(walk), stride(run), loop(clip(SRC, "dash_loop"), 80), loop(clip(REAL, "boost_loop"), 24), loop(clip(REAL, "boost_l_loop"), 24), loop(clip(REAL, "boost_r_loop"), 24),
       swing(clip(SRC, "brake_neutral"), .12, .36, 24), loop(clip(REAL, "boost_jump_loop"), 40), loop(clip(SRC, "jump_d_loop"), 190), swing(clip(SRC, "jump_u"), .75, 1, 24), once(clip(SRC, "squat_end"), 0, 1, 20), stride(walk), stride(run)]
if OWN:                                  # idle, walk, run, the glide of his levitation, fall and jump: his own; the boosts (they turn) stay
    import pickle
    MOVE = pickle.load(open(OWN, "rb")); X = np.diag([-1., 1, 1, 1]); turned = lambda w: {k: X @ m @ X for k, m in w.items()}; MOVE = {k: turned(v) if k == "rest" else [turned(w) for w in v] for k, v in MOVE.items()}   # his left is at +x there, at -x here: without this his legs and arms were each other's (user, 2026-12-30)
    SET[0] = plant(clear(loop(own("wait00_l"), 238))); SET[1] = SET[12] = plant(clear(stride(own("walk_l")), .015, 10)); SET[2] = SET[13] = plant(clear(stride(own("run00_l")), .015, 9)); SET[3] = clear(loop(own("air_move_l"), 94)); SET[9] = clear(loop(own("fall00_l"), 70)); SET[10] = clear(swing(own("air_l"), 0, .14, 24)); LEAN = 14
NAME = "idle walk run dash boost boost-left boost-right brake boost-in-the-air fall jump land fast-walk jog".split()
blob = struct.pack("<4I", 0x324B5352, 0x1D2D669A, len(BONES), len(SET)) + bytes(BONES)
stands = STAND[0][HIPS][1, 3]
for name, w in zip(NAME, SET):
    q = np.array([row(x, LEAN if name == "dash" else 0) for x in w])
    for k in range(1, len(q)): q[k, (q[k] * q[k - 1]).sum(1) < 0] *= -1
    y = np.zeros(len(w)) if name in ("boost-in-the-air", "fall", "jump") else w[:, HIPS, 1, 3] - B[HIPS][1, 3]
    blob += struct.pack("<If", len(q), 60.) + q.astype("<f4").tobytes() + y.astype("<f4").tobytes()
    print("%-18s %3d pictures, hips %+.3f..%+.3f, biggest step %.1f deg, seam %.1f, boots %+.3f apart" % (name, len(q), y.min(), y.max(), np.degrees(2 * np.arccos(np.clip(np.abs((q[1:] * q[:-1]).sum(2)), 0, 1))).max(), np.degrees(2 * np.arccos(np.clip(np.abs((q[0] * q[-1]).sum(1)), 0, 1))).max(), min(map(apart, w[::4]))))
open(OUT + "/skate.rrskate", "wb").write(blob)
