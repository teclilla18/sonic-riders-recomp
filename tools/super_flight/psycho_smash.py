"""Silver's Psycho Smash from the maintainer's own copy of Project '06 (ChaosX's fan remake of Sonic the Hedgehog 2006, Unity; read with UnityPy):
    python psycho_smash.py <data.unity3d> <folder>       (numpy, UnityPy)
    python psycho_smash.py moves <data.unity3d> <file>   his own running, floating and falling, for tools/silver_frontiers.py
smash.rrflight  three clips, a row a game step, rows as convert.py's: he rises and gathers (sv_psycho_release_all_s), holds it (.._l, a loop), and it breaks loose (.._e, from
the moment his arms open). charge / hold / smash / hit / ready.wav: 10_psi_charge, 04_psi_hold, 13_psi_charge_release, 12_psi_impact2, 100_psi_upgrade_get.
intro.rrflight   before the countdown: he stands a third of a second, draws in, throws his arms wide and stands again (sv_ESP_awaken); intro.wav: 102_sv_esp_awaken.
dash.rrflight    his Teleport Dash: the light dash (sv_light_dush_l), one loop. dash.wav: 01_psi_dash.
    python psycho_smash.py hold <charge.src.wav> <hold.wav>      the sound while he holds it: a steady loop out of the middle of the charge (the game's own, 04_psi_hold,
                                                                 swells every 0.67 s: "a motorcycle idling", user)"""
import struct, sys, zlib
import numpy as np
CLIPS = (("sv_psycho_release_all_s_Root", 0, None), ("sv_psycho_release_all_l_Root", 0, None), ("sv_psycho_release_all_e_Root", .40, 1.75)); ROOT = "Root/Reference/"
MOVES = ("sv_wait00_l_Root", "sv_walk_l_Root", "sv_run00_l_Root", "sv_air_move_l_Root", "sv_air_l_Root", "sv_fall00_l_Root", "sv_slide_l_Root", "sv_light_dush_l_Root")
SOUNDS = {"10_psi_charge_wav_000": "charge", "04_psi_hold_aif": "hold", "13_psi_charge_release_aif": "smash", "12_psi_impact2_aif": "hit", "100_psi_upgrade_get_wav": "ready", "01_psi_dash_aif": "dash"}; DASH = "sv_light_dush_l_Root"; INTRO = "sv_ESP_awaken_Root"; SOUNDS["102_sv_esp_awaken_wav"] = "intro"
FLIP = np.diag([-1.0, 1, 1, 1])          # Unity: x to his right; the game: to his left
def matrix(t, q, s):
    x, y, z, w = np.array(q) / np.linalg.norm(q); m = np.eye(4); m[:3, 3] = t
    m[:3, :3] = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)], [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)], [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]) * np.array(s); return m
def quat(m):
    u, _, v = np.linalg.svd(m); m = u @ v; w = np.sqrt(max(0, 1 + np.trace(m))) / 2
    if w > .1: q = [(m[2, 1] - m[1, 2]) / 4 / w, (m[0, 2] - m[2, 0]) / 4 / w, (m[1, 0] - m[0, 1]) / 4 / w, w]
    else:
        i = int(np.argmax(np.diag(m))); j, k = (i + 1) % 3, (i + 2) % 3; s = np.sqrt(max(1e-9, 1 + m[i, i] - m[j, j] - m[k, k])) * 2; q = [0] * 4; q[i] = s / 4; q[j] = (m[j, i] + m[i, j]) / s; q[k] = (m[k, i] + m[i, k]) / s; q[3] = (m[k, j] - m[j, k]) / s
    return np.array(q) / np.linalg.norm(q)
def curves(clip, fps=60.0):
    """every curve of a clip, a row a step (streamed cubic keys, then the constant ones)"""
    m = clip["m_MuscleClip"]; d = m["m_Clip"]["data"]; st = d["m_StreamedClip"]; raw = struct.pack("<%dI" % len(st["data"]), *st["data"]); keys = [[] for _ in range(st["curveCount"])]; pos = 0
    while pos < len(raw):
        t, n = struct.unpack_from("<fI", raw, pos); pos += 8
        for _ in range(n): i, *c = struct.unpack_from("<I4f", raw, pos); pos += 20; keys[i].append((t, *c))
    assert d["m_DenseClip"]["m_CurveCount"] == 0; T = m["m_StartTime"] + np.arange(0, m["m_StopTime"] - m["m_StartTime"] + 1e-6, 1 / fps); const = d["m_ConstantClip"]["data"]; out = np.zeros((len(T), len(keys) + len(const))); out[:, len(keys):] = const
    for i, k in enumerate(keys):
        k = np.array(k); a = k[np.clip(np.searchsorted(k[:, 0], T + 1e-6, side="right") - 1, 0, len(k) - 1)]; u = np.where(a[:, 0] > -1e30, T - a[:, 0], 0); out[:, i] = ((a[:, 1] * u + a[:, 2]) * u + a[:, 3]) * u + a[:, 4]
    return out
def world(joints, clip=None):
    """the joints' places, by name, for every step of the clip (without one: the pose the figure was bound in, a T)"""
    c = curves(clip) if clip else np.zeros((1, 0)); L = {p: [np.tile(x, (len(c), 1)) for x in v] for p, *v in joints}; H = {zlib.crc32((ROOT + p).encode()): p for p in L}; at = 0
    for b in clip["m_ClipBindingConstant"]["genericBindings"] if clip else ():
        n = {1: 3, 2: 4, 3: 3, 4: 3}.get(b["attribute"], 1); p = H.get(b["path"])
        if b["typeID"] == 4 and p and b["attribute"] in (1, 2, 3): L[p][b["attribute"] - 1] = c[:, at:at + n]
        at += n
    W = []
    for f in range(len(c)):
        G = {}
        for p in L: up = p.rpartition("/")[0]; m = matrix(*(x[f] for x in L[p])); G[p] = G[up] @ m if up in G else m
        W.append({p.rpartition("/")[2]: FLIP @ g @ FLIP for p, g in G.items()})
    return W
def rows(W, R, mean=None):
    P = lambda w, n: w[n][:3, 3]; hip = P(R, "Hips")[1]; u = lambda w, a, b: (P(w, b) - P(w, a)) / np.linalg.norm(P(w, b) - P(w, a)); out = []; last = None; ground = min(P(R, "LeftToeBase")[1], P(R, "RightToeBase")[1]); hip -= ground
    mean = np.mean([P(w, "Hips") for w in W], 0) if mean is None else mean
    for w in W:
        q = [quat(w[n][:3, :3] @ np.linalg.inv(R[n][:3, :3])) for n in ("Hips", "Spine1", "Spine1", "Head", "LeftShoulder", "LeftHand", "RightShoulder", "RightHand")]
        if last is not None: q = [a if a @ b >= 0 else -a for a, b in zip(q, last)]
        last = q; r = [*((P(w, "Hips") - mean) / hip), *np.concatenate(q)]
        for s in ("Left", "Right"): r += [*u(w, s + "Arm", s + "ForeArm"), *u(w, s + "ForeArm", s + "Hand")]
        for s in ("Left", "Right"): r += [*u(w, s + "UpLeg", s + "Leg"), *u(w, s + "Leg", s + "Foot"), *u(w, s + "Foot", s + "ToeBase")]
        out.append(r)
    a = np.array(out, "<f4"); assert a.shape[1] == 65 and np.isfinite(a).all(); return a
def skeleton(env):
    """his joints, parents first: path under the hips, place, turn, size"""
    O = {(o.assets_file.name, o.path_id): o for o in env.objects}; v = lambda d: [d[c] for c in "xyzw" if c in d]
    for (f, _), o in O.items():
        if o.type.name != "SkinnedMeshRenderer": continue
        t = o.read_typetree(); g = O.get((f, t["m_GameObject"]["m_PathID"]))
        if not g or g.peek_name() != "ssilver_Root": continue
        node = lambda i: (lambda r: (r, O[f, r["m_GameObject"]["m_PathID"]].peek_name()))(O[f, i].read_typetree()); i = t["m_Bones"][0]["m_PathID"]; joints = []
        while node(i)[1] != "Hips": i = node(i)[0]["m_Father"]["m_PathID"]
        def walk(i, path):
            r, n = node(i); joints.append((path + n, v(r["m_LocalPosition"]), v(r["m_LocalRotation"]), v(r["m_LocalScale"])))
            for c in r["m_Children"]: walk(c["m_PathID"], path + n + "/")
        walk(i, ""); return joints
def main(bundle, out):
    import UnityPy
    env = UnityPy.load(bundle); clips = {}
    for o in env.objects:
        k = o.type.name
        if k == "AnimationClip" and o.peek_name() in [c[0] for c in CLIPS] + [DASH, INTRO]: clips.setdefault(o.peek_name(), o.read_typetree())
        elif k == "AudioClip" and o.peek_name() in SOUNDS:
            for b in o.read().samples.values(): open(f"{out}/{SOUNDS[o.peek_name()]}.src.wav", "wb").write(b)
    joints = skeleton(env)
    R = world(joints)[0]; W = {n: world(joints, clips[n]) for n, _, _ in CLIPS}; stand = np.mean([w["Hips"][:3, 3] for w in W[CLIPS[1][0]]], 0); blob = b""
    for n, a, b in CLIPS:
        w = W[n][int(a * 60):None if b is None else int(b * 60)]; x = rows(w, R, stand); blob += struct.pack("<If", len(x), 60.0) + x.tobytes(); print(n, len(x), "hips %.2f to %.2f" % (x[:, 1].min(), x[:, 1].max()))
    open(out + "/smash.rrflight", "wb").write(b"RFL1" + struct.pack("<2I", len(CLIPS), 65) + blob)
    x = rows(world(joints, clips[DASH]), R); open(out + "/dash.rrflight", "wb").write(b"RFL1" + struct.pack("<2I", 1, 65) + struct.pack("<If", len(x), 60.0) + x.tobytes()); print(DASH, len(x))
    enter(world(joints, clips[INTRO]), R, out)
def enter(W, R, out):
    mean = W[0]["Hips"][:3, 3].copy(); mean[1] = min(R[s + "ToeBase"][1, 3] for s in ("Left", "Right"));  #  0 = the ground
    x = rows([W[0]] * 20 + W, R, mean)
    open(out + "/intro.rrflight", "wb").write(b"RFL1" + struct.pack("<2I", 1, 65) + struct.pack("<If", len(x), 60.0) + x.tobytes()); print(INTRO, len(x), "hips %.2f to %.2f" % (x[:, 1].min(), x[:, 1].max()))
def moves(bundle, out):
    """every clip of his (sv_*) and the pose he is bound in, for tools/silver_frontiers.py: a pickle of {name: [{joint: 4 x 4}, a step each]}"""
    import UnityPy, pickle
    env = UnityPy.load(bundle); clips = {}
    for o in env.objects:
        if o.type.name == "AnimationClip" and o.peek_name() in MOVES: clips.setdefault(o.peek_name(), o.read_typetree())
    joints = skeleton(env); pickle.dump({"rest": world(joints)[0], **{n: world(joints, c) for n, c in clips.items()}}, open(out, "wb"))
def hold(src, out, seconds=4):
    import wave
    with wave.open(src) as w: r = w.getframerate(); x = np.frombuffer(w.readframes(-1), "<i2").astype(float).reshape(-1, w.getnchannels()).mean(1)[int(.8 * r):int(1.75 * r)]
    rng = np.random.default_rng(5); n = seconds * r; g = r // 2; k = np.sin(np.pi * (np.arange(g) + .5) / g) ** 2; o = np.zeros(n)      # grains of half a second, eight over each other, round the loop's seam
    for i in range(0, n, g // 8): q = int(rng.integers(0, len(x) - g)); o[(i + np.arange(g)) % n] += x[q:q + g] * k
    S = np.fft.rfft(o); F = np.fft.rfftfreq(n, 1 / r); S[F < 350] = 0; o = np.fft.irfft(S, n); m = np.ones(r // 4) / (r // 4); e = np.sqrt(np.convolve(np.r_[o, o, o] ** 2, m, "same")[n:2 * n]); o /= e
    with wave.open(out, "wb") as w: w.setnchannels(1); w.setsampwidth(2); w.setframerate(r); w.writeframes(np.clip(o * 5200, -32767, 32767).astype("<i2").tobytes())
if __name__ == "__main__":
    if len(sys.argv) == 4 and sys.argv[1] == "hold": hold(*sys.argv[2:]); sys.exit()
    if len(sys.argv) == 4 and sys.argv[1] == "moves": moves(*sys.argv[2:]); sys.exit()
    if len(sys.argv) != 3: raise SystemExit(__doc__)
    main(*sys.argv[1:])
