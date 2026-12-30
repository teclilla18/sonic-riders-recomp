#!/usr/bin/env python3
"""Shadow's motorcycle for gear/Dark Rider/, from DHedge's "Shadow Bike Animations" (Sonic Racing: CrossWorlds mod, uncompressed IoStore)
and the player's own Shadow the Hedgehog (2005) disc:
    python bike_dark_rider.py <mod.utoc> <mod.ucas> <acl_dump> <unpacked P?42 of the rider> <B2_WEAPONS.mlt> <tyre scream .wav> <work folder> <gear folder>
(numpy, Pillow; the rider's file: SR_UNPACK="disc:PD42>pd42.bin"). Writes
  gear.glb     the bike as it stands under the rider, one mesh a part (material 0 body, 1 fork, 2 front wheel, 3 rear wheel)
  parts.txt    where the fork and the wheels turn, and what puts the bike in the place of the Heavy Bike
  ride.rrbike  "RBK1", clips, 73; per clip frames, rate, rows: 65 floats as rr_run.c's drift rows, the bike's place (3) and turn (4)
               against gear.glb, the fork's angle
  start.wav, skid.wav, land.wav (its engine: bike_engine.py)
The mod's rider has the same T pose as Riders' racers, so turns carry over; arms and legs are bent anew until fists and feet are where
they are on the bike."""
import io, json, os, struct, subprocess, sys, wave
import numpy as np
from PIL import Image
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from racer_pack_audit import archive_parts, be32, ninja_chunks, object_nodes

SIZE = 0.0070            # one of the mod's units
GRIP, BAR = (0.225, 0.664, 0.024), (0.927, -0.081, -0.367)   # gear.glb: the middle of the left grip, along it outwards
FIST = 0.165             # the rider's fist closes so far ahead of his wrist (his hand shapes on the Heavy Bike)
BACK, UP = 0.07, 0.015   # Riders' Shadow sits so much further back and higher: his arms and hands are larger
SEATED, HELD = (0, 0.382, -0.107), (0.218, 0.575, 0.145)     # the game's Heavy Bike: his hips and his left wrist against it
LOW = 0.035              # the tyres above the racer's own ground
FORWARD = 0.12           # the middle of the wheels, ahead of the racer's own place
# (Riders' x is the other way round than the mod's: its bends to the left are the game's to the right, bike_gear.c)
CLIPS = ("ride_idle_high_loop", "ride_grip_left_loop", "ride_grip_right_loop", "ride_drift_left_loop", "ride_drift_right_loop",
         "start_idle_02_loop", "jump_sink_charge_loop", "start_dash_high")
BODY, FORK, FRONT, REAR = 124, 121, 122, 123            # Props4, 1, 2, 3
C = np.array([[1, 0, 0], [0, 0, 1], [0, 1, 0]], float)  # theirs (x left, y front, z up) -> x left, y up, z front

def container(utoc, ucas):
    t, c = open(utoc, "rb").read(), open(ucas, "rb").read()
    head, n, blocks, _, methods, _ = struct.unpack_from("<6I", t, 20); size, = struct.unpack_from("<I", t, 44)
    if t[:16] != b"-==--==--==--==-" or methods: raise SystemExit("not an uncompressed IoStore container")
    p = head + 12 * n; w = [(int.from_bytes(t[p + 10 * i:p + 10 * i + 5], "big"), int.from_bytes(t[p + 10 * i + 5:p + 10 * i + 10], "big")) for i in range(n)]
    o = t.index(b"../../../\0") - 4; b0 = o - 12 * blocks; st = [int.from_bytes(t[b0 + 12 * k:b0 + 12 * k + 5], "little") for k in range(blocks)]
    def text():
        nonlocal o
        l, = struct.unpack_from("<i", t, o); o += 4
        r = t[o:o + l - 1].decode() if l >= 0 else t[o:o - 2 * l - 2].decode("utf-16le"); o += l if l >= 0 else -2 * l
        return r
    def rows(k):
        nonlocal o
        m, = struct.unpack_from("<I", t, o); o += 4; r = [struct.unpack_from(f"<{k}I", t, o + 4 * k * i) for i in range(m)]; o += 4 * k * m
        return r
    text(); rows(4); files = rows(3); m, = struct.unpack_from("<I", t, o); o += 4; names = [text() for _ in range(m)]
    return {names[a]: b"".join(c[st[b]:st[b] + size] for b in range(w[u][0] // size, (sum(w[u]) + size - 1) // size))[:w[u][1]] for a, _, u in files}

def turn(q):
    x, y, z, w = q / np.linalg.norm(q)
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)], [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])
def straight(m): u, _, v = np.linalg.svd(m); return u @ v
def quat(m):
    m = straight(m); k = np.array([[m[0, 0] - m[1, 1] - m[2, 2], 0, 0, 0], [m[1, 0] + m[0, 1], m[1, 1] - m[0, 0] - m[2, 2], 0, 0],
        [m[2, 0] + m[0, 2], m[2, 1] + m[1, 2], m[2, 2] - m[0, 0] - m[1, 1], 0], [m[2, 1] - m[1, 2], m[0, 2] - m[2, 0], m[1, 0] - m[0, 1], np.trace(m)]]) / 3
    q = np.linalg.eigh(k)[1][:, 3]; return q if q[3] >= 0 else -q
unit = lambda v: v / np.linalg.norm(v)

class Mesh:
    """SK_DarkRiderBike: the rider's skeleton (names, parents, rest) and the four rigid pieces on its Props bones"""
    def __init__(s, d):
        o = next(i for i in range(0x20, 0x100, 4) if d[i + 8:i + 16] == b"\0\0\x64\xc1\0\0\0\0"); n, _ = struct.unpack_from("<2I", d, o); q = o + 16 + 8 * n
        ln = [(d[q + 2 * i] << 8 | d[q + 2 * i + 1]) & 0x7FFF for i in range(n)]; q += 2 * n; names = []
        for l in ln: names.append(d[q:q + l].decode("latin1")); q += l
        root = names.index("bone_root"); o = d.index(struct.pack("<IIi", root, 0, -1), q); n, = struct.unpack_from("<I", d, o - 4)
        bone = [struct.unpack_from("<IIi", d, o + 12 * i) for i in range(n)]; s.parent = [b[2] for b in bone]
        s.id = {names[a] + (str(b - 1) if b else ""): i for i, (a, b, _) in enumerate(bone)}
        s.rest = np.frombuffer(d, "<f8", 10 * n, o + 12 * n + 4).reshape(n, 10); s.W = s.world(s.rest)
        o = next(i for i in range(len(d) - 16) if d[i:i + 4] == b"\x0c\0\0\0" == d[i + 8:i + 12] and 500 < struct.unpack_from("<I", d, i + 4)[0] < 60000 and d[i + 4:i + 8] == d[i + 12:i + 16])
        v, = struct.unpack_from("<I", d, o + 4); s.pos = np.frombuffer(d, "<f4", 3 * v, o + 16).reshape(v, 3).astype(float); q = o + 16 + 12 * v + 18 + 8
        s.nrm = np.frombuffer(d, "i1", 8 * v, q).reshape(v, 8)[:, 4:7] / 127.0; q += 8 * v + 8; s.uv = np.frombuffer(d, "<f2", 2 * v, q).reshape(v, 2).astype(float); q += 4 * v
        s.piece = np.frombuffer(d, "u1", 8 * v, q + 34).reshape(v, 8)[:, 0]
        for i in range(o):
            a, e = struct.unpack_from("<2I", d, i)
            if a == 2 and e >= 3000 and e % 3 == 0 and i + 8 + 2 * e <= o:
                x = np.frombuffer(d, "<u2", e, i + 8)
                if x.max() == v - 1: s.tri = x.reshape(-1, 3).astype(int); break
        s.bone = (BODY, FORK, REAR, FRONT)
    def world(s, f):
        M = []
        for i, r in enumerate(f):
            m = np.eye(4); m[:3, :3] = turn(r[:4]) * r[7:10]; m[:3, 3] = r[4:7]; M.append(M[s.parent[i]] @ m if s.parent[i] >= 0 else m)
        return np.array(M)

def rider(path):
    b = open(path, "rb").read(); _, _, o, n = archive_parts(b)[0]; base, ch = ninja_chunks(b, o, n); ng = next(p for c, p, _ in ch if c == "NGOB")
    at = base + be32(b, base + be32(b, ng + 8) + 0x30); out = np.zeros((71, 3))
    for i in range(71):
        m = np.eye(4); m[:3] = np.frombuffer(b, ">f4", 12, at + i * 0x80 + 0x30).reshape(3, 4)
        if abs(np.linalg.det(m)) > 1e-9: out[i] = np.linalg.inv(m)[:3, 3]
    return out

def bend(a, t, l1, l2, pole):
    d = t - a; L = np.linalg.norm(d); u = d / L; L = min(L, (l1 + l2) * .998); x = (l1 * l1 - l2 * l2 + L * L) / (2 * L); p = unit(pole - (pole @ u) * u)
    k = a + u * x + p * np.sqrt(max(0, l1 * l1 - x * x)); return unit(k - a), unit(a + u * L - k)

def bank(path):
    """a gcax sound bank's samples: (16-bit samples, rate, loop start or None)"""
    b = open(path, "rb").read(); w = b.index(b"gcaxMPBW") + 0x10; p = b.index(b"gcaxMPBP"); out = []
    for i in range(b[p + 0x10]):
        r = p + 0x30 + 0x50 * i; n, nib, rate, lf, sa = struct.unpack_from(">5I", b, r); co = struct.unpack_from(">16h", b, r + 0x1C); off, = struct.unpack_from(">I", b, r + 0x4C); o = []; h1 = h2 = 0
        d = b[w + off:w + off + nib // 2 + 8]
        for f in range(0, len(d), 8):
            sc, k = 1 << (d[f] & 15), d[f] >> 4 & 7
            for x in d[f + 1:f + 8]:
                for v in (x >> 4, x & 15):
                    h1, h2 = max(-32768, min(32767, ((v - 16 if v > 7 else v) * sc * 2048 + 1024 + co[2 * k] * h1 + co[2 * k + 1] * h2) >> 11)), h1; o.append(h1)
        out.append((np.array(o[:n], float), rate, (sa // 16 * 14 + sa % 16 - 2) if lf >> 16 else None))
    return out
def save(path, x, rate):
    n = int(len(x) * 32000 / rate); y = np.interp(np.arange(n) * rate / 32000, np.arange(len(x)), x); y *= 26000 / np.abs(y).max()
    with wave.open(path, "wb") as w: w.setnchannels(1); w.setsampwidth(2); w.setframerate(32000); w.writeframes(y.astype("<i2").tobytes())
def scream(path, seconds=16, rate=32000):
    """tyres that scream, a long loop out of one short recording (mono, 32 kHz): takes of uneven length from all over its steady part, each laid where
    its wave runs on from the one before (no beat, no click), then played with a pitch that never stops wandering"""
    with wave.open(path) as w: x = np.frombuffer(w.readframes(w.getnframes()), "<i2") / 32768.0; assert w.getframerate() == rate and w.getnchannels() == 1
    k = np.hanning(3200); k /= k.sum(); level = np.sqrt(np.convolve(x * x, k, "same")); on = np.flatnonzero(level > .45 * level.max()); a, z = on[0] + (on[-1] - on[0]) // 5, on[-1] - 1600    # not its attack: that one came back as a beat
    X = np.fft.rfft(x); X[np.fft.rfftfreq(len(x), 1 / rate) < 3600] = 0; hiss = np.fft.irfft(X, len(x)); far = np.sqrt(np.convolve(hiss * hiss, k, "same"))
    x = ((x - hiss) / (level + 1e-6) + hiss / (far + 1e-6) * np.median((far / (level + 1e-6))[a:z]))[a:z]; rng = np.random.default_rng(7); F = 1600; N = seconds * rate; up = np.sin(np.linspace(0, np.pi / 2, F)) ** 2
    def wanted(tail, lo, hi, used):         # the place whose wave fits the tail best, and not where the last takes came from
        best = (-9.0, lo)
        for q in range(lo, hi, 2):
            g = x[q:q + F]; near = sum(.5 ** i for i, o in enumerate(used[::-1][:6]) if abs(o - q) < 1500); best = max(best, (float(tail @ g) / (np.linalg.norm(tail) * np.linalg.norm(g) + 1e-9) - .5 * near, q))
        return best
    q = 9000; used = [q]; out = np.zeros(N + 20000); L = 7000; out[:L + F] = x[q:q + L + F]; pos = L; fits = []; first = x[q:q + F].copy()
    while pos < N:                          # each take is cut short where the next one fits best
        best = (-9.0, 0, 0)
        for cut in rng.integers(0, 4000, 8) if len(fits) else (0,): best = max(best, wanted(out[pos - cut:pos - cut + F], 0, len(x) - 10000 - F, used) + (int(cut),))
        fit, p, cut = best; pos -= cut; fits.append(fit); L = int(rng.integers(6500, 10000)); g = x[p:p + L + F]
        out[pos:pos + F] = out[pos:pos + F] * (1 - up) + g[:F] * up; out[pos + F:pos + L + F] = g[F:]; pos += L; used.append(p)
    m = max(range(0, 6000), key=lambda d: float(out[N - d:N - d + F] @ first)); N -= m; out[:F] = out[N:N + F] * (1 - up) + first * up; out = out[:N]    # and the end runs into the start
    t = np.arange(N) / N
    def walk(per_second):                   # a wandering line, -1..1, the same at both ends
        n = max(4, int(seconds * per_second)); r = rng.uniform(-1, 1, n); y = t * n; i = y.astype(int); u = y - i; u = u * u * (3 - 2 * u); return r[i % n] * (1 - u) + r[(i + 1) % n] * u
    at = np.cumsum(1 + .075 * walk(1.3) + .035 * walk(5)); at = (at - at[0]) * N / at[-1]; out = np.interp(at, np.arange(N + 1), np.append(out, out[0])); out *= 1 + .16 * walk(2.3) + .08 * walk(9)
    print("scream: %d takes, joints fit %.2f to %.2f" % (len(fits) + 1, min(fits), max(fits))); return out / out.std()
def sounds(mlt, tyres, out):
    """from the motorcycle's own sounds, by the names in the game's AudioDataWeapon.bin: SE_WV63 BIKESTARTUP is sample 67 (the starter, then a loop),
    62 BIKELANDING 57; tyres = the recording of a tyre's scream"""
    S = bank(mlt); x, rate, at = S[67]; x = x[:at + rate // 3].copy(); k = rate // 3; x[-k:] *= np.cos(np.linspace(0, np.pi / 2, k)); save(f"{out}/start.wav", x, rate)
    save(f"{out}/skid.wav", scream(tyres), 32000); x, rate, _ = S[57]; save(f"{out}/land.wav", x, rate)

def main(utoc, ucas, dump, pack, mlt, tyres, work, out):
    os.makedirs(work, exist_ok=True); os.makedirs(out, exist_ok=True); A = container(utoc, ucas); K = Mesh(A["SK_DarkRiderBike.uasset"]); R = rider(pack); I = K.id
    def clip(n):
        open(work + "/c.bin", "wb").write(A[f"AS_hvr_shadow_{n}.uasset"]); subprocess.run([dump, work + "/c.bin", work + "/c.f32", "2"], check=True, stdout=subprocess.DEVNULL)
        k = round(struct.unpack_from("<f", open(work + "/c.f32", "rb").read(), 8)[0] * 60) + 1
        subprocess.run([dump, work + "/c.bin", work + "/c.f32", str(k)], check=True, stdout=subprocess.DEVNULL); a = np.frombuffer(open(work + "/c.f32", "rb").read(), "<f4", offset=12).reshape(k, -1, 10).astype(float)
        for i in range(a.shape[1]):     # what a clip leaves out is the rest pose
            if (a[:, i, :4] == (0, 0, 0, 1)).all(): a[:, i, :4] = K.rest[i, :4]
            if (a[:, i, 4:7] == 0).all(): a[:, i, 4:7] = K.rest[i, 4:7]
        return [K.world(f) for f in a]
    place = lambda M, k: M[k] @ np.linalg.inv(K.W[k])
    def bike(M):
        p = np.empty_like(K.pos)
        for b, k in enumerate(K.bone): m = place(M, k); s = K.piece == b; p[s] = K.pos[s] @ m[:3, :3].T + m[:3, 3]
        return p @ C.T * SIZE
    M0 = clip(CLIPS[0])[0]; p0 = bike(M0); mid = lambda k: C @ place(M0, k)[:3, 3] * SIZE
    off = np.array([0, LOW - p0[:, 1].min(), FORWARD - (mid(FRONT) + mid(REAR))[2] / 2]); G = lambda v: C @ v * SIZE + off
    def part(M, k): m = place(M, k); r = np.eye(4); r[:3, :3] = C @ straight(m[:3, :3]) @ C.T; r[:3, 3] = G(m[:3, 3]); return r
    B0 = part(M0, BODY); F0 = np.linalg.inv(B0) @ part(M0, FORK); axis = None
    F00 = np.linalg.inv(part(M0, FORK)); bar = unit(np.array(BAR)); X = np.diag([-1.0, 1, 1])
    ahead = unit(np.array([0, 0, 1.0]) - bar[2] * bar); hold = np.stack([ahead, np.cross(-bar, ahead), -bar], 1)    # the left hand's turn from his T pose
    def row(M):
        D = lambda n: C @ straight(M[I[n]][:3, :3]) @ straight(K.W[I[n]][:3, :3]).T @ C.T; P = lambda n: G(M[I[n]][:3, 3]); up = max(0.0, LOW - (bike(M)[:, 1].min() + off[1])); FK = part(M, FORK) @ F00; seat = part(M, BODY)[:3, :3] @ B0[:3, :3].T @ np.array([0, UP, -BACK]); pel = P("Hips") + seat; hip, sp = D("Hips"), D("Spine1"); V = []
        ch = pel + hip @ (R[6] - R[4]) + sp @ (R[8] - R[6]); qs = [quat(D(n)) for n in ("Hips", "Spine1", "Spine1", "Head", "LeftShoulder", "LeftHand", "RightShoulder", "RightHand")]
        for s, c in (("Left", 30), ("Right", 40)):
            sh = ch + sp @ (R[c] - R[8]) + D(s + "Shoulder") @ (R[c + 1] - R[c]); h = unit(P(s + "HandMiddle1") - P(s + "Hand")); fist = (P(s + "HandMiddle1") + P(s + "HandMiddle2") + P(s + "HandRing1")) / 3
            m = np.eye(3) if s == "Left" else X; to = FK[:3, :3] @ m @ np.array(GRIP) + FK[:3, 3]; free = np.linalg.norm(fist - to); held = np.clip((0.17 - free) / 0.06, 0, 1); rh = FK[:3, :3] @ m @ hold @ m
            i = 5 if s == "Left" else 7; q = quat(rh); q = q if q @ qs[i] >= 0 else -q; qs[i] = unit(qs[i] + (q - qs[i]) * held); wrist = (fist + seat - FIST * h) * (1 - held) + (to - FIST * rh @ m @ np.array([1.0, 0, 0])) * held; grips.append(free)
            V += [x for v in bend(sh, wrist, np.linalg.norm(R[c + 2] - R[c + 1]), np.linalg.norm(R[c + 3] - R[c + 2]), P(s + "ForeArm") - (P(s + "Arm") + P(s + "Hand")) / 2) for x in v]
        for s, c in (("Left", 60), ("Right", 65)):
            V += [x for v in bend(pel + hip @ (R[c] - R[4]), P(s + "Foot"), np.linalg.norm(R[c + 1] - R[c]), np.linalg.norm(R[c + 2] - R[c + 1]), P(s + "Leg") - (P(s + "UpLeg") + P(s + "Foot")) / 2) for x in v]
            V += [*unit(P(s + "ToeBase") - P(s + "Foot"))]
        B = part(M, BODY); T = B @ np.linalg.inv(B0); T[1, 3] += up; pel = pel + (0, up, 0)
        F = np.linalg.inv(B) @ part(M, FORK) @ np.linalg.inv(F0)    # the fork against the body
        return [*(pel / R[4][1]), *[x for q in qs for x in q], *V, *T[:3, 3], *quat(T[:3, :3])], F
    grips = []; blob = b"RBK1" + struct.pack("<2I", len(CLIPS), 73); rows, forks, near = [], [], []
    for n in CLIPS:
        grips.clear() if 0 else None; g0 = len(grips); f = [row(M) for M in clip(n)]; near.append((max(grips[g0::2]), max(grips[g0 + 1::2]))); f = f[:-1] if n.endswith("loop") else f; rows.append([a for a, _ in f]); forks.append([b for _, b in f])
    big = forks[1][0]; axis = unit(np.array([big[2, 1] - big[1, 2], big[0, 2] - big[2, 0], big[1, 0] - big[0, 1]]))
    if axis[1] < 0: axis = -axis
    ang = lambda m: np.arctan2(np.array([m[2, 1] - m[1, 2], m[0, 2] - m[2, 0], m[1, 0] - m[0, 1]]) @ axis / 2, (np.trace(m[:3, :3]) - 1) / 2)
    for n, r, f in zip(CLIPS, rows, forks):
        a = np.array([x + [ang(m)] for x, m in zip(r, f)], "<f4")
        for q in [3 + 4 * i for i in range(8)] + [68]:
            for i in range(1, len(a)):
                if a[i, q:q + 4] @ a[i - 1, q:q + 4] < 0: a[i, q:q + 4] *= -1
        assert a.shape[1] == 73 and np.isfinite(a).all(); blob += struct.pack("<If", len(a), 60.0) + a.tobytes(); print("%-24s %3d frames, fists %.2f %.2f from the grips, fork %5.1f to %5.1f degrees" % (n, len(a), *near.pop(0), *np.degrees([a[:, 72].min(), a[:, 72].max()])))
    open(out + "/ride.rrbike", "wb").write(blob)
    # the fork turns about a line through the handlebar's stem: the point the big turn leaves where it is, near the fork
    P0 = p0 + off; t3 = P0[K.tri]; face = -np.cross(t3[:, 1] - t3[:, 0], t3[:, 2] - t3[:, 0])
    m = big[:3, :3]; t = big[:3, 3]; piv = B0[:3, :3] @ np.linalg.lstsq(np.eye(3) - m, t, rcond=None)[0] + B0[:3, 3]; ax = B0[:3, :3] @ axis; piv = piv + ax * ((P0[K.piece == 1].mean(0) - piv) @ ax)
    wh = [np.array(part(M0, k)[:3, 3]) for k in (FRONT, REAR)]; rad = (P0[K.piece == 2][:, 1].max() - P0[K.piece == 2][:, 1].min()) / 2
    sit = G(M0[I["Hips"]][:3, 3]) + (0, UP, -BACK)
    open(out + "/parts.txt", "w").write("pipe 0.27000 0.34000 -0.76000\n" "fork %.5f %.5f %.5f  %.5f %.5f %.5f\nfront %.5f %.5f %.5f\nrear %.5f %.5f %.5f\nradius %.5f\nnative %.5f %.5f %.5f\nheld %.5f %.5f %.5f\nhold %.5f %.5f %.5f  %.5f %.5f %.5f %.5f\nfoot %.5f %.5f %.5f\nlift %.5f\nrest %.5f %.5f %.5f\n" % (*piv, *ax, *wh[0], *wh[1], rad,
        0, 0.03, SEATED[2] - sit[2], *HELD, *(np.array(GRIP) - FIST * ahead), *quat(hold), *G(M0[I["LeftFoot"]][:3, 3]), sit[1] - SEATED[1] + 0.03, *R[2]))
    def tex(n, bc):
        b = A[f"Dark_Rider_m09_obj_bike_km2_{n}.ubulk"][:2048 * 2048 // (1 if bc == 5 else 2)]
        return np.asarray(Image.open(io.BytesIO(b"DDS " + struct.pack("<7I44x", 124, 0x81007, 2048, 2048, len(b), 0, 1) + struct.pack("<2I4s20x", 32, 4, b"DXT%d" % bc) + struct.pack("<5I", 0x1000, 0, 0, 0, 0) + b)).convert("RGB").resize((1024, 1024), Image.LANCZOS), float) / 255
    img = np.clip(tex("BaseColor", 5) * 1.12 + tex("Emissive", 1) * 0.6, 0, 1); png = io.BytesIO(); Image.fromarray((img * 255).astype("u1")).save(png, "PNG", optimize=True)
    N = np.empty_like(K.nrm)
    for b, k in enumerate(K.bone): s = K.piece == b; N[s] = K.nrm[s] @ straight(place(M0, k)[:3, :3]).T @ C.T
    s = K.piece == 2; r = P0[s] - P0[s].mean(0); r[:, 0] = 0; tyre = np.linalg.norm(r, axis=1) > .97 * rad     # the tread looks outward
    d = np.einsum('ij,ij->i', N[s][tyre], r[tyre]); f = np.einsum('ij,ij->i', face, N[K.tri[:, 0]]); print('tread normals outward %.0f %%, faces with them %.0f %%' % (100 * (d > 0).mean(), 100 * (f > 0).mean()))
    N /= np.maximum(np.linalg.norm(N, axis=1, keepdims=True), 1e-6); bv, acc, prims, buf = [], [], [], b""
    def put(x, **a):
        nonlocal buf
        bv.append(dict(buffer=0, byteOffset=len(buf), byteLength=len(x))); buf += x + b"\0" * (-len(x) % 4)
        if a: acc.append(dict(bufferView=len(bv) - 1, **a))
    f3 = dict(componentType=5126, type="VEC3", count=len(P0)); put(P0.astype("<f4").tobytes(), min=P0.min(0).tolist(), max=P0.max(0).tolist(), **f3); put(N.astype("<f4").tobytes(), **f3); put(K.uv.astype("<f4").tobytes(), componentType=5126, type="VEC2", count=len(P0))
    for m, b in enumerate((0, 1, 3, 2)):
        x = K.tri[K.piece[K.tri[:, 0]] == b].astype("<u4"); put(x.tobytes(), componentType=5125, type="SCALAR", count=x.size); prims.append(dict(attributes=dict(POSITION=0, NORMAL=1, TEXCOORD_0=2), indices=3 + m, material=m))
    put(png.getvalue()); g = dict(asset=dict(version="2.0"), scene=0, scenes=[dict(nodes=[0])], nodes=[dict(mesh=0)], meshes=[dict(primitives=prims)], textures=[dict(source=0)], images=[dict(bufferView=len(bv) - 1, mimeType="image/png")],
        materials=[dict(name=n, pbrMetallicRoughness=dict(baseColorTexture=dict(index=0), metallicFactor=0)) for n in ("body", "fork", "front", "rear")], accessors=acc, bufferViews=bv, buffers=[dict(byteLength=len(buf))])
    j = json.dumps(g).encode(); j += b" " * (-len(j) % 4); open(out + "/gear.glb", "wb").write(struct.pack("<4s2I", b"glTF", 2, 28 + len(j) + len(buf)) + struct.pack("<I4s", len(j), b"JSON") + j + struct.pack("<I4s", len(buf), b"BIN\0") + buf)
    print("bike", P0.min(0).round(3), P0.max(0).round(3)); sounds(mlt, tyres, out)
if __name__ == "__main__":
    if len(sys.argv) != 9: raise SystemExit(__doc__)
    main(*sys.argv[1:])
