"""Blaze on her Running Gear, from BandicootG's "Blaze the Cat - PK Overhaul", a skin for Sonic Generations (its files stay on this machine).
  python tools/blaze_pk.py <the mod's folder> <rest> <out folder>
rest = the inverse bind matrices of her own body's 71 joints (characters/Blaze/shoes-body.rest). Writes for characters/Blaze/running-shoes/:
  character.glb    the model in the game's axes, bound in the pose the game's bodies are bound in, first joint = the hips
  motion-map.ini   which joint of the racer skeleton each of hers follows, her fingers, what the wind moves
  skate.rrskate    fourteen running clips (rr_anim.c run_set_ready)
  shoes.glb        her shoes, the gear's picture on the card
  moves.rrflight   whole-body moves for rr_run.c fly_pose, rows as super_flight/convert.py's: on a rail, on a rail in a boost, her pirouette (the Axel Tornado)
The mod's model is bound with other axes than the skeleton its clips are made for: only the skeleton's own rest pose is used."""
import io, os, re, struct, sys
import numpy as np
from PIL import Image
sys.path.insert(1, os.path.join(os.path.dirname(os.path.abspath(__file__)), "super_flight"))
import figure_glb, gens
from figure_glb import between
from bike_dark_rider import quat

SRC, REST, OUT = sys.argv[1:4]; os.makedirs(OUT, exist_ok=True); FILES = gens.archive(SRC + "/disk_main/disk/bb3/Sonic.ar.00")
C = np.diag([-1., 1, 1])                 # the game's world is a mirror image: her left is at -x there
rest = np.array([np.linalg.inv(np.r_[m, [[0, 0, 0, 1]]]) for m in np.frombuffer(open(REST, "rb").read(), ">f4").reshape(71, 3, 4)]); at = lambda i: rest[i][:3, 3]
SK = gens.skeleton(FILES["chr_Sonic_HD.skl.hkx"]); NAMES, PARENT = SK[0], list(SK[1]); ID = {n: i for i, n in enumerate(NAMES)}; REF = gens.world(SK)[0]; HIPS, HEAD = ID["Hips"], ID["Head"]
def under(i, top): return i >= 0 and (i == top or under(PARENT[i], top))
STANDS = gens.world(SK, gens.animation(FILES["sn_idle_loop.anm.hkx"]))
SCALE = at(4)[1] / STANDS[0][HIPS][1, 3]  # her hips as high as the racer skeleton's
def game(W):
    """their matrices in the game's axes (mirrored: turns conjugated), scaled, without shear"""
    o = np.tile(np.eye(4), (len(W), 1, 1)); r = C @ W[:, :3, :3] @ C; z = np.linalg.norm(r, axis=1, keepdims=True); o[:, :3, :3] = np.where(z.min(2, keepdims=True) > 1e-4, r / np.maximum(z, 1e-9), np.eye(3)); o[:, :3, 3] = W[:, :3, 3] @ C * SCALE; return o
def clip(name): return np.array([game(w) for w in gens.world(SK, gens.animation(FILES[name + ".anm.hkx"]))])
def at_times(W, t): return W[np.clip(np.round(np.asarray(t) * (len(W) - 1)).astype(int), 0, len(W) - 1)]

# ---- the pose the game's bodies are bound in: hers with the legs as far apart, feet turned out; face and hair as in her stance
B = game(REF); STAND = clip("sn_idle_loop"); WT = [None] * len(NAMES); aim = {}
for s, n in (("L", 65), ("R", 60)):
    d = at(n + 3) - at(n + 2); aim.update({ID["Thigh_" + s]: (ID["Calf_" + s], at(n + 1) - at(n)), ID["Calf_" + s]: (ID["Foot_" + s], at(n + 2) - at(n + 1)), ID["Foot_" + s]: (None, d * [1, 0, 1])})
for i, p in enumerate(PARENT):
    b = STAND[0] if i != HEAD and under(i, HEAD) else B
    WT[i] = B[i].copy() if p < 0 else WT[p] @ np.linalg.inv(b[p]) @ b[i]
    if i in aim:
        to, d = aim[i]; f = B[ID["Toe_" + NAMES[i][-1]]][:3, 3] - B[i][:3, 3] if to is None else B[to][:3, 3] - B[i][:3, 3]
        WT[i][:3, :3] = between(f * [1, to is not None, 1], d) @ B[i][:3, :3]
    if i == HIPS: WT[i][:3, 3] = at(4)       # the game puts a model's first joint on the skeleton's hips
WT = np.array(WT)

# ---- model
nodes, meshes = gens.model(FILES["chr_Sonic_HD.model"]); keep = [i for i in range(len(NAMES)) if under(i, HIPS)]; slot = {j: k for k, j in enumerate(keep)}
def owner(n): i = ID.get(n, -1); return i if i in slot else HEAD       # her eyes hang on nodes of their own beside the hips
owners = np.array([owner(n[0]) for n in nodes]); A = WT @ np.linalg.inv(B)
def picture(material):
    for n in re.findall(rb"[\w\-]{5,}", FILES[material + ".material"]):
        for q in (n.decode(), n[1:].decode()):
            if "_dif" in q and q + ".dds" in FILES: return np.asarray(Image.open(io.BytesIO(FILES[q + ".dds"])).convert("RGBA"))
GONE = np.array([np.linalg.norm(w[:3, :3], axis=0).min() < .05 for w in STANDS[0]]); GONE[[i for i in range(len(NAMES)) if not under(i, HIPS)]] = False   # shrunk to nothing as she stands (a second mouth)
P = []; N = []; UV = []; J = []; W = []; parts = []; pics = {}; first = 0
for m in meshes:
    name = m["material"].split("@")[0]; fur = re.fullmatch(r"chr_Blaze_fur(\d+)", name)
    if name == "sonic_gm_nose" or (fur and int(fur[1]) not in (1, 4, 7, 10)): continue
    w = m[(1, 0)] / np.maximum(m[(1, 0)].sum(1, keepdims=True), 1e-9); j = owners[m["bones"][np.minimum(m[(2, 0)].astype(int), len(m["bones"]) - 1)]]
    p = np.c_[m[(0, 0)] @ C * SCALE, np.ones(len(w))]; P.append(np.einsum("vk,vkij,vj->vi", w, A[j], p)[:, :3]); n = np.einsum("vk,vkij,vj->vi", w, A[j][..., :3, :3], m[(3, 0)][:, :3] @ C); N.append(n / np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-6))
    UV.append(m[(5, 0)][:, :2].copy()); J.append(np.vectorize(slot.get)(j)); W.append(w); pic = picture(m["material"]) if m["material"] + ".material" in FILES else picture(name)
    if name not in pics: pics[name] = pic[..., :3].copy() if not fur or int(fur[1]) == 1 else pic          # the innermost shell of the fur is solid
    tri = m["tri"][:, ::-1] if np.linalg.det(C) < 0 else m["tri"]; tri = tri[~GONE[j[np.arange(len(j)), w.argmax(1)]][tri].any(1)]
    if len(tri): parts.append((name, tri + first, pics[name], 0)); first += len(w)
P, N, UV, J, W = (np.concatenate(x) for x in (P, N, UV, J, W))
ON_HEAD = np.array([under(keep[k], HEAD) for k in J[np.arange(len(J)), W.argmax(1)]])          # her head apart, last: the game puts her Zero Gravity head there (graft)
face = [ON_HEAD[q[1]].all(1) for q in parts]; body = [(q[0], q[1][~h]) + q[2:] for q, h in zip(parts, face) if (~h).any()]; parts = body + [(q[0], q[1][h]) + q[2:] for q, h in zip(parts, face) if h.any()]
names = [NAMES[i] for i in keep]; up = [slot.get(PARENT[i], -1) for i in keep]
print("figure", figure_glb.write(OUT + "/character.glb", "Blaze", P, N, UV, J, W, parts, names, up, WT[keep]), sum(len(q[1]) for q in parts), "triangles", {q[0][10:]: len(q[1]) for q in parts})
figure_glb.write(OUT + "/shoes.glb", "Blaze's shoes", P, N, UV, J, W, [q for q in parts if q[0] == "chr_Blaze_shoes"]
                 + [(q[0], q[1][(P[q[1]][..., 1] < at(4)[1] * .8).all(1)]) + q[2:] for q in parts if "_fur" in q[0]])          # with the fluff round her ankles

# ---- the motion map
FOLLOW = {"Hips": 4, "Spine": 6, "Spine1": 8, "Neck": 8, "Head": 9}
for s, arm, leg in (("L", 40, 65), ("R", 30, 60)): FOLLOW.update({f"Shoulder_{s}": arm, f"UpperArm_{s}": arm + 1, f"ForeArm_{s}": arm + 2, f"Hand_{s}": arm + 3, f"Thigh_{s}": leg, f"Calf_{s}": leg + 1, f"Foot_{s}": leg + 2, f"Toe_{s}": leg + 3})
S = lambda n: slot[ID[n]]; f = [f"{S(a)}:{b}" for a, b in FOLLOW.items()]
text = ["# every joint takes the turn of a joint of the racer skeleton; its own bone lengths are kept (tools/blaze_pk.py)"] + ["follow = " + " ".join(f[i:i + 12]) for i in range(0, len(f), 12)] + ["follow_bones = own"]
for s in "LR": text += [f"finger = {s} {i} {S('Hand_' + s)} " + " ".join(str(S(f"{n}{q}_{s}")) for q in (1, 2, 3)) for i, n in enumerate(("Thumb", "Index", "Middle", "Ring", "Pinky"))]
WIND = [(n, d) for n, d in (("Needle_U_C", 5), ("Needle_U_L", 5), ("Needle_U_R", 5), ("Needle_B_C", 6), ("Needle_B_L", 6), ("Needle_B_R", 6), ("Tail", 9)) if n in ID]
text += [f"ruffle = {S(n)} {d}" for n, d in WIND]
SIZE, SHIFT = 1.12, (0, 0, 0)            # her Zero Gravity head beside this body: the shoulders of both are as high; 1.0 looked too small (user, 2026-12-30)
text += ["# the head of her Zero Gravity model, which every player's own files hold (joints 7 head, 24 hair), in place of the mod's",
         "graft = ../character.glb 7:%d,24:%d %.3f %.3f %.3f %.3f %s" % (S("Head"), S("Needle_U_C"), SIZE, *SHIFT, ",".join(str(k) for k in range(len(body), len(parts))))]
open(OUT + "/motion-map.ini", "w", newline="\n").write("\n".join(text) + "\n")

# ---- the clips: turns against the bound pose on the joints the game blends, and the hips' height over the road
BONES = [4, 6, 7, 8, 9, 30, 31, 32, 33, 40, 41, 42, 43, 60, 61, 62, 63, 65, 66, 67, 68]; UP = {4: 3, 5: 4, 6: 5, 7: 6, 8: 7, 9: 8, 30: 8, 40: 8, 60: 5, 65: 5}
SOURCE = {b: n for n, b in FOLLOW.items() if n not in ("Neck", "Hips")}; SOURCE[4] = "Hips"; SOURCE[7] = "Spine"; Rr = rest[:, :3, :3]
def row(w):
    R = {3: Rr[3]}
    for b in BONES: R[b] = w[ID[SOURCE[b]]][:3, :3] @ WT[ID[SOURCE[b]]][:3, :3].T @ Rr[b]
    R[5] = R[4] @ Rr[4].T @ Rr[5]        # the joint between hips and spine is in no clip: it goes with the hips
    return [quat(R[UP.get(b, b - 1)].T @ R[b]) for b in BONES]
def stride(W, n=80, phase=-1.55):        # one pair of steps, from the moment all gaits share
    z = np.array([w[ID["Foot_L"]][2, 3] - w[ID["Foot_R"]][2, 3] for w in W[:-1]]); F = np.fft.fft(z); k = 1 + int(np.argmax(np.abs(F[1:6]))); t = (np.arange(n + 1) / n + (phase - np.angle(F[k])) / (2 * np.pi * k)) % 1.0; print("   strides in the loop:", k); return at_times(W, t)
loop = lambda W, n: at_times(W, np.arange(n + 1) / n)
once = lambda W, a, b, n: at_times(W, a + (b - a) * np.arange(n) / (n - 1))
SET = [("idle", loop(STAND, 84)), ("walk", stride(clip("sn_walk_loop"))), ("run", stride(clip("sn_run_loop"))), ("dash", stride(clip("sn_jet_loop"))), ("boost", stride(clip("sn_boost_loop"))), ("boost-left", stride(clip("sn_boost_l_loop"))),
       ("boost-right", stride(clip("sn_boost_r_loop"))), ("brake", loop(clip("sn_brake_02_loop"), 24)), ("boost-in-the-air", loop(clip("sn_airboost_loop"), 36)), ("fall", loop(clip("sn_jump_d_loop"), 24)), ("jump", loop(clip("sn_jump_loop"), 24)),
       ("land", once(clip("sn_landing_s"), .5, 1, 20)), ("fast-walk", stride(clip("sn_walk_fast_loop"))), ("jog", stride(clip("sn_jog_loop")))]
blob = struct.pack("<4I", 0x324B5352, 0x1D2D669A, len(BONES), len(SET)) + bytes(BONES); stands = STAND[0][HIPS][1, 3]
for name, w in SET:
    q = np.array([row(x) for x in w])
    for k in range(1, len(q)): q[k, (q[k] * q[k - 1]).sum(1) < 0] *= -1
    y = np.zeros(len(w)) if name in ("boost-in-the-air", "fall", "jump") else w[:, HIPS, 1, 3] - stands
    blob += struct.pack("<If", len(q), 60.) + q.astype("<f4").tobytes() + y.astype("<f4").tobytes()
    ang = lambda a, b: np.degrees(2 * np.arccos(np.clip(np.abs((a * b).sum(-1)), 0, 1))).max()
    print("%-18s %3d pictures, hips %+.3f..%+.3f, biggest step %.1f deg, seam %.1f" % (name, len(q), y.min(), y.max(), ang(q[1:], q[:-1]), ang(q[0], q[-1])))
open(OUT + "/skate.rrskate", "wb").write(blob)

# ---- whole-body moves
from psycho_smash import rows, FLIP
LONG = {"Shoulder_": "Shoulder", "UpperArm_": "Arm", "ForeArm_": "ForeArm", "Hand_": "Hand", "Thigh_": "UpLeg", "Calf_": "Leg", "Foot_": "Foot", "Toe_": "ToeBase"}
def named(w):
    return {**{n: FLIP @ w[ID[n]] @ FLIP for n in ("Hips", "Spine1", "Head")}, **{full + b: FLIP @ w[ID[a + s]] @ FLIP for a, b in LONG.items() for s, full in (("L", "Left"), ("R", "Right"))}}
blob = b""; base = named(REF); stand = named(STANDS[0])["Hips"][:3, 3]; MOVES = ("sn_grind_f_l_loop", "sn_grind_boost_l_loop", "sn_ball_loop")
for n in MOVES:
    w = [named(x) for x in gens.world(SK, gens.animation(FILES[n + ".anm.hkx"]))]; x = rows(w, base, stand); blob += struct.pack("<If", len(x), 60.0) + x.tobytes(); print(n, len(x), "hips %.2f to %.2f" % (x[:, 1].min(), x[:, 1].max()))
open(OUT + "/moves.rrflight", "wb").write(b"RFL1" + struct.pack("<2I", len(MOVES), 65) + blob)
