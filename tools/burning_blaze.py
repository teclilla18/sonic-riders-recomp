"""Burning Blaze, the form of Blaze's Running Gear with the Sol Emeralds, from two fan-made works (their files stay on this machine):
Dismissor's "Burning Blaze" (a skin for Sonic Racing: CrossWorlds) and brutalsurge402's "Sol Emeralds" (XNALara models).
  python tools/burning_blaze.py <the skin's container without .utoc / .ucas> <Sol Emeralds/Full Set> <characters/Blaze/shoes-body.rest> <out folder>
Needs numpy, Pillow and pyooz (pip; the container is Oodle-packed). Writes for characters/Blaze/burning/:
  character.glb    her model in the game's axes, bound in the pose the game's bodies are bound in, first joint = the hips
  motion-map.ini   which joint of the racer skeleton each of her joints follows, her fingers, what the wind moves
  emeralds.rrgems  the seven Sol Emeralds (gx_emeralds.h), their facets' edges and a burst of light"""
import io, json, os, struct, sys
import numpy as np
from PIL import Image, ImageDraw, ImageFilter
from bike_dark_rider import turn, quat, unit

SCALE = 0.0104          # one of the skin's centimetres: as tall as she is on her Running Gear
AXES = np.array([[-1, 0, 0], [0, 0, 1], [0, 1, 0]], float)   # theirs (her left x, front y, up z) -> the game's (her left -x, up y, front z)


# ---- the container: IoStore with a directory index
def container(base):
    import ooz
    t = open(base + ".utoc", "rb").read(); c = open(base + ".ucas", "rb").read()
    head, n, blocks, _, methods, mlen, size, _ = struct.unpack_from("<8I", t, 20); pos = head + 12 * n
    seeds, = struct.unpack_from("<I", t, 0x54); over, = struct.unpack_from("<I", t, 0x60)
    where = [(int.from_bytes(t[pos + 10 * i:pos + 10 * i + 5], "big"), int.from_bytes(t[pos + 10 * i + 5:pos + 10 * i + 10], "big")) for i in range(n)]
    pos += 10 * n + 4 * seeds + 4 * over; le = lambda a, b: int.from_bytes(t[a:b], "little")
    block = [(le(p, p + 5), le(p + 5, p + 8), le(p + 8, p + 11), t[p + 11]) for p in range(pos, pos + 12 * blocks, 12)]; o = pos + 12 * blocks + mlen * methods
    def text():
        nonlocal o
        l, = struct.unpack_from("<i", t, o); o += 4; k = -2 * l if l < 0 else l; r = t[o:o + k].decode("utf-16le" if l < 0 else "latin1")[:-1]; o += k; return r
    def table(f):
        nonlocal o
        m, = struct.unpack_from("<I", t, o); k = struct.calcsize(f); r = [struct.unpack_from(f, t, o + 4 + k * i) for i in range(m)]; o += 4 + k * m; return r
    text(); table("<4I"); files = table("<3I"); m, = struct.unpack_from("<I", t, o); o += 4; names = [text() for _ in range(m)]
    def data(i):
        off, l = where[i]; r = b""
        for a, cs, us, packed in block[off // size:(off + l + size - 1) // size]: r += ooz.decompress(c[a:a + cs], us) if packed else c[a:a + us]
        return r[:l]
    return {names[a]: data(b) for a, _, b in files}


# ---- her model
class Skin:
    """bones, their rest matrices, the points with their four strongest bones, and the parts (material, triangles)"""
    def __init__(s, d):
        o = next(i for i in range(0x20, 0x100, 4) if d[i + 8:i + 16] == b"\0\0\x64\xc1\0\0\0\0"); n, _ = struct.unpack_from("<2I", d, o); q = o + 16 + 8 * n
        lens = [(d[q + 2 * i] << 8 | d[q + 2 * i + 1]) & 0x7FFF for i in range(n)]; q += 2 * n; names = []
        for l in lens: names.append(d[q:q + l].decode("latin1")); q += l
        o = d.index(struct.pack("<IIi", names.index("bone_root"), 0, -1), q); n, = struct.unpack_from("<I", d, o - 4)
        b = [struct.unpack_from("<IIi", d, o + 12 * i) for i in range(n)]; s.parent = [x[2] for x in b]; s.bones = [names[a] + (str(c - 1) if c else "") for a, c, _ in b]
        s.W = []
        for i, r in enumerate(np.frombuffer(d, "<f8", 10 * n, o + 12 * n + 4).reshape(n, 10)):
            m = np.eye(4); m[:3, :3] = turn(r[:4]) * r[7:10]; m[:3, 3] = r[4:7]; s.W.append(s.W[s.parent[i]] @ m if s.parent[i] >= 0 else m)
        end = o + 12 * n + 4 + 80 * n; u4 = lambda i: struct.unpack_from("<I", d, i)[0]
        p = next(i for i in range(end, len(d) - 16) if d[i:i + 4] == b"\x0c\0\0\0" == d[i + 8:i + 12] and 100 < u4(i + 4) < 200000 and d[i + 4:i + 8] == d[i + 12:i + 16]); nv = u4(p + 4)
        ib = next(i for i in range(end, p) if u4(i) == 2 and u4(i + 4) % 3 == 0 and 3000 < u4(i + 4) < 400000 and i + 8 + 2 * u4(i + 4) <= p); ni = u4(ib + 4)
        s.index = np.frombuffer(d, "<u2", ni, ib + 8).astype(int); s.parts = []; o = end; base = first = 0
        def part(o):                                        # u16 material, u32 first index, u32 triangles, ..., u32 first point, u32 0, bone list, u32 points
            mat, bi, nt = struct.unpack_from("<H2I", d, o)
            if bi != base or not 0 < nt or base + 3 * nt > ni or mat > 40: return None
            for q in range(o + 10, min(o + 80, ib)):
                v0, cl, nb = struct.unpack_from("<3I", d, q)
                if v0 == first and not cl and 0 < nb <= n:
                    bm = struct.unpack_from("<%dH" % nb, d, q + 12); e = q + 12 + 2 * nb; use = s.index[bi:bi + 3 * nt]
                    if max(bm) < n and len(set(bm)) == nb and 0 < u4(e) <= nv - first and use.min() == first and use.max() == first + u4(e) - 1:
                        return dict(mat=mat, tri=use.reshape(-1, 3), v0=v0, nv=u4(e), map=np.array(bm)), e + 4
        while base < ni:
            r, o = next(x for x in (part(i) for i in range(o, ib)) if x); s.parts.append(r); base += 3 * len(r["tri"]); first += r["nv"]
        s.pos = np.frombuffer(d, "<f4", 3 * nv, p + 16).reshape(nv, 3).astype(float); q = p + 16 + 12 * nv + 26
        s.nrm = np.frombuffer(d, "i1", 8 * nv, q).reshape(nv, 8)[:, 4:7] / 127.; q += 8 * nv + 8; s.uv = np.frombuffer(d, "<f2", 4 * nv, q).reshape(nv, 2, 2)[:, 0].astype(float); q += 8 * nv + 34
        w = np.frombuffer(d, "u1", 8 * nv, q).reshape(nv, 8); s.joint = np.zeros((nv, 4), int)
        for r in s.parts: v = slice(r["v0"], r["v0"] + r["nv"]); s.joint[v] = r["map"][np.minimum(w[v, :4], len(r["map"]) - 1)]
        s.weight = w[:, 4:] / np.maximum(w[:, 4:].sum(1, keepdims=True), 1)


def dxt(b, w, h, five):
    k = 16 if five else 8; n = (w // 4) * (h // 4); a = np.frombuffer(b, "u1", n * k).reshape(n, k).astype(np.int64); c = a[:, k - 8:]
    c0 = c[:, 0] | c[:, 1] << 8; c1 = c[:, 2] | c[:, 3] << 8; rgb = lambda v: np.stack([(v >> 11 & 31) * 255 / 31, (v >> 5 & 63) * 255 / 63, (v & 31) * 255 / 31], 1)
    A, B = rgb(c0), rgb(c1); f = (c0 > c1)[:, None] | five; pal = np.stack([A, B, np.where(f, (2 * A + B) / 3, (A + B) / 2), np.where(f, (A + 2 * B) / 3, 0)], 1)
    bits = sum(c[:, 4 + i] << 8 * i for i in range(4)); ix = np.stack([bits >> 2 * i & 3 for i in range(16)], 1); row = np.arange(n)[:, None]
    out = np.full((h, w, 4), 255.); out[..., :3] = pal[row, ix].reshape(h // 4, w // 4, 4, 4, 3).transpose(0, 2, 1, 3, 4).reshape(h, w, 3)
    if five:
        a0, a1 = a[:, 0].astype(float), a[:, 1].astype(float); g = a0 > a1; bits = sum(a[:, 2 + i] << 8 * i for i in range(6))
        al = [a0, a1] + [np.where(g, ((7 - i) * a0 + i * a1) / 7, ((5 - i) * a0 + i * a1) / 5 if i < 5 else 255. * (i == 6)) for i in range(1, 7)]
        out[..., 3] = np.stack(al, 1)[row, np.stack([bits >> 3 * i & 7 for i in range(16)], 1)].reshape(h // 4, w // 4, 4, 4).transpose(0, 2, 1, 3).reshape(h, w)
    return out.round().astype("u1")


def picture(F, name):
    d = F[name + ".ubulk"]; five = b"PF_DXT5" in F[name + ".uasset"]; w = 64
    while (2 * w) ** 2 * (2 if five else 1) // 2 <= len(d): w *= 2
    return dxt(d[:w * w * (2 if five else 1) // 2], w, w, five)


SLOTS = ["Ueyelid02", "Fur", "Eye_L", "Eye_R", "Skin", "Parts", "Blur", "blurAdd", "Eyelash", "Ueyelid01", "burn", "burn1", "outline"]
EYE = (-0.75, -0.30, 1.75, 1.05)          # the part of the eyes' texture space her two eyeballs use


def eye_picture(flame):
    """white with her slit iris, cut from the skin's own picture (the game it was made for paints its eyes in a shader)"""
    k = 160; box = [round((a - b) * k) for a, b in ((EYE[2], EYE[0]), (EYE[3], EYE[1]))]; im = Image.new("RGB", box, (244, 240, 244))
    s = flame.shape[0] / 256; iris = Image.fromarray(flame[int(1 * s):int(94 * s), int(193 * s):int(232 * s), :3]); size = (round(IRIS[2] * k), round(IRIS[3] * k)); iris = iris.resize(size, Image.LANCZOS)
    big = Image.new("L", (size[0] * 4, size[1] * 4)); ImageDraw.Draw(big).ellipse((6, 6, size[0] * 4 - 7, size[1] * 4 - 7), fill=255)
    im.paste(iris, (round((IRIS[0] - EYE[0] - IRIS[2] / 2) * k), round((IRIS[1] - EYE[1] - IRIS[3] / 2) * k)), big.resize(size, Image.LANCZOS)); return im
IRIS = (0.5, 0.5, 0.62, 0.98)             # its middle and size there


def figure(F, rest_file, out):
    s = Skin(F["SK_Blaze.uasset"]); joints = list(range(1, 124)); at = {b: i for i, b in enumerate(joints)}; id_ = {b: i for i, b in enumerate(s.bones)}
    rest = []
    for m in np.frombuffer(open(rest_file, "rb").read(), ">f4").reshape(71, 3, 4): h = np.eye(4); h[:3] = m; rest.append(np.linalg.inv(h)[:3, 3])
    B = []
    for w in s.W:
        m = np.eye(4); r = AXES @ w[:3, :3] @ AXES.T; m[:3, :3] = r / np.linalg.norm(r, axis=0); m[:3, 3] = AXES @ w[:3, 3] * SCALE; B.append(m)
    # the pose the game's bodies are bound in: legs a little apart, feet turned out
    def between(a, b): a, b = unit(a), unit(b); v = np.cross(a, b); K = np.array([[0, -v[2], v[1]], [v[2], 0, -v[0]], [-v[1], v[0], 0]]); return np.eye(3) + K + K @ K / (1 + a @ b)
    aim = {}
    for side, n in (("Left", 65), ("Right", 60)):
        aim[id_[side + "UpLeg"]] = (id_[side + "Leg"], rest[n + 1] - rest[n]); aim[id_[side + "Leg"]] = (id_[side + "Foot"], rest[n + 2] - rest[n + 1])
        flat = rest[n + 3] - rest[n + 2]; aim[id_[side + "Foot"]] = (None, np.array([flat[0], 0, flat[2]]))
    W = [None] * len(s.bones)
    for i, p in enumerate(s.parent):
        W[i] = B[i].copy() if p < 0 else W[p] @ np.linalg.inv(B[p]) @ B[i]
        if i in aim:
            to, d = aim[i]; W[i][:3, :3] = between(B[to][:3, 3] - B[i][:3, 3], d) @ B[i][:3, :3] if to else between(np.array([0, 0, 1.]), d) @ B[i][:3, :3]
        if i == 1: W[i][:3, 3] = rest[4]                     # the game puts a model's first joint on the skeleton's hips
    A = np.array([w @ np.linalg.inv(b) for w, b in zip(W, B)]); h = np.c_[s.pos @ AXES.T * SCALE, np.ones(len(s.pos))]
    P = np.einsum("vk,vkij,vj->vi", s.weight, A[s.joint], h)[:, :3]; N = np.einsum("vk,vkij,vj->vi", s.weight, A[s.joint][..., :3, :3], s.nrm @ AXES.T); N /= np.maximum(np.linalg.norm(N, axis=1, keepdims=True), 1e-6)
    body = picture(F, "T_Blaze_body_L_BcBurning").copy(); c = body[..., :3].astype(int); purple = (c[..., 2] > c[..., 0] + 20) & (c[..., 1] < 100)
    body[purple, :3] = np.clip(np.array([196, 12, 14]) * (c[purple].sum(1, keepdims=True) / 290.), 0, 255)       # the tip of her tail, left in her everyday purple: the red of its flames
    hair = {id_[n] for n in ("LeftHairA0_bla", "CenterHairB0_bla", "CenterHairA0_bla", "RightHairA0_bla")}      # her everyday hair: the flames are in its place
    flame = picture(F, "burningblaze_d")
    eye = eye_picture(flame); uv = s.uv.copy(); pics = {}
    # material: picture, by itself bright (glTF's KHR_materials_unlit)
    looks = {"Skin": (body, 0), "Parts": (body, 0), "Fur": (body, 0), "Eye_L": (eye, 0), "Eye_R": (eye, 0), "burn": (flame, 1), "burn1": (flame, 1), "Eyelash": ((14, 10, 14), 0)}
    buf = b""; views = []; acc = []; prims = []; mats = []; images = []; used = np.zeros(len(P), bool)
    def put(b, **k):
        nonlocal buf
        views.append(dict(buffer=0, byteOffset=len(buf), byteLength=len(b))); buf += b + b"\0" * (-len(b) % 4)
        if k: acc.append(dict(bufferView=len(views) - 1, **k)); return len(acc) - 1
        return len(views) - 1
    tris = {}
    for r in s.parts:
        n = SLOTS[r["mat"]]
        if n in looks:
            tri = r["tri"]
            if n == "Fur":                                       # whole locks, from their roots in the hair band
                lock = {i: i for i in range(r["v0"], r["v0"] + r["nv"])}; first = {}
                def top(i):
                    while lock[i] != i: i = lock[i]
                    return i
                for i in lock: j = first.setdefault(tuple(s.pos[i].round(3)), i); lock[top(i)] = top(j)
                for x in tri: lock[top(x[1])] = top(x[0]); lock[top(x[2])] = top(x[0])
                gone = {top(i) for i in lock if s.joint[i, 0] in hair}; tri = np.array([x for x in tri if top(x[0]) not in gone])
            tris[n] = tri; used[tri] = True
        if n[:3] == "Eye" and n != "Eyelash": v = slice(r["v0"], r["v0"] + r["nv"]); uv[v] = (uv[v] - EYE[:2]) / (np.array(EYE[2:]) - EYE[:2])
    keep = np.flatnonzero(used); new = np.full(len(P), -1); new[keep] = np.arange(len(keep)); V = len(keep)
    J = np.vectorize(lambda b: at.get(b, 0))(s.joint[keep]); f4 = dict(componentType=5126, count=V)
    attr = dict(POSITION=put(P[keep].astype("<f4").tobytes(), type="VEC3", min=P[keep].min(0).tolist(), max=P[keep].max(0).tolist(), **f4), NORMAL=put(N[keep].astype("<f4").tobytes(), type="VEC3", **f4),
                TEXCOORD_0=put(uv[keep].astype("<f4").tobytes(), type="VEC2", **f4), JOINTS_0=put(J.astype("<u2").tobytes(), componentType=5123, type="VEC4", count=V), WEIGHTS_0=put(s.weight[keep].astype("<f4").tobytes(), type="VEC4", **f4))
    for n, t in tris.items():
        pic, bright = looks[n]; m = dict(name=n, pbrMetallicRoughness=dict(metallicFactor=0))
        if isinstance(pic, tuple): m["pbrMetallicRoughness"]["baseColorFactor"] = [c / 255 for c in pic] + [1]
        else:
            if id(pic) not in pics:
                b = io.BytesIO(); (pic if isinstance(pic, Image.Image) else Image.fromarray(pic if pic[..., 3].min() < 255 else pic[..., :3])).save(b, "PNG")
                pics[id(pic)] = len(images); images.append(dict(bufferView=put(b.getvalue()), mimeType="image/png"))
            m["pbrMetallicRoughness"]["baseColorTexture"] = dict(index=pics[id(pic)])
        if bright: m["extensions"] = dict(KHR_materials_unlit={})
        t = new[t]; mats.append(m); prims.append(dict(attributes=attr, material=len(mats) - 1, indices=put(t.astype("<u4").tobytes(), componentType=5125, type="SCALAR", count=t.size)))
    nodes = []; ib = put(np.array([np.linalg.inv(W[b]).T for b in joints]).astype("<f4").tobytes(), componentType=5126, type="MAT4", count=len(joints))
    for i, b in enumerate(joints):
        p = s.parent[b]; L = np.linalg.inv(W[p]) @ W[b] if p in at else W[b]; d = dict(name=s.bones[b], translation=L[:3, 3].tolist(), rotation=quat(L[:3, :3]).tolist()); c = [at[q] for q in joints if s.parent[q] == b]
        if c: d["children"] = c
        nodes.append(d)
    nodes.append(dict(name="Burning Blaze", mesh=0, skin=0))
    g = dict(asset=dict(version="2.0"), extensionsUsed=["KHR_materials_unlit"], scene=0, scenes=[dict(nodes=[0, len(joints)])], nodes=nodes, meshes=[dict(primitives=prims)], skins=[dict(joints=list(range(len(joints))), inverseBindMatrices=ib)],
             textures=[dict(source=i) for i in range(len(images))], images=images, materials=mats, accessors=acc, bufferViews=views, buffers=[dict(byteLength=len(buf))])
    j = json.dumps(g).encode(); j += b" " * (-len(j) % 4)
    open(out + "/character.glb", "wb").write(struct.pack("<4s2I", b"glTF", 2, 28 + len(j) + len(buf)) + struct.pack("<I4s", len(j), b"JSON") + j + struct.pack("<I4s", len(buf), b"BIN\0") + buf)
    # the motion map: a joint without its own entry goes with the nearest above it
    follow = {"Hips": 4, "Spine": 6, "Spine1": 8, "Neck": 8, "Head": 9, "Pelvis": 4}
    for side, arm, leg in (("Left", 40, 65), ("Right", 30, 60)):
        follow.update({side + "Shoulder": arm, side + "Arm": arm + 1, side + "ForeArm": arm + 2, side + "HandRoll": arm + 3, side + "Hand": arm + 3, side + "UpLeg": leg, side + "Leg": leg + 1, side + "Foot": leg + 2, side + "ToeBase": leg + 3})
    J = lambda n: at[id_[n]]; f = [f"{J(a)}:{b}" for a, b in follow.items()]
    text = ["# Burning Blaze (tools/burning_blaze.py): every joint takes the turn of a joint of the racer skeleton; its own bone lengths are kept"]
    text += ["follow = " + " ".join(f[i:i + 12]) for i in range(0, len(f), 12)] + ["follow_bones = own"]
    for side in ("Left", "Right"):
        for i, n in enumerate(("Thumb", "Index", "Middle", "Ring", "Pinky")): text.append(f"finger = {side[0]} {i} {J(side + 'Hand')} " + " ".join(str(J(f"{side}Hand{n}{q}")) for q in (1, 2, 3)))
    text += [f"ruffle = {J(n)} {d}" for n, d in (("LeftHairA0_bla", 7), ("CenterHairB0_bla", 8), ("CenterHairA0_bla", 6), ("RightHairA0_bla", 7), ("Tail0_bla", 9), ("Tail1_bla", 12), ("Tail2_bla", 14), ("LeftSkirt0_bla", 5), ("RightSkirt0_bla", 5))]
    text += ["# these burn: tongues of fire stand off her hair and the tip of her tail", "burn = 0.10", "burn_materials = " + " ".join(str(i) for i, n in enumerate(tris) if n[:4] == "burn")]
    open(out + "/motion-map.ini", "w", newline="\n").write("\n".join(text) + "\n")
    print("figure", V, "points", {n: len(t) for n, t in tris.items()}, "box", P[keep].min(0).round(3), P[keep].max(0).round(3))


# ---- the Sol Emeralds
def xps(path):
    """XNALara: {gem's bone: (points, uv, triangles)} of the gems' outer shapes, and each bone's reflection picture"""
    d = open(path, "rb").read(); o = d.index(b"bone0000 chr obj emerald", 1600) - 5
    def u4():
        nonlocal o
        o += 4; return struct.unpack_from("<I", d, o - 4)[0]
    def text():
        nonlocal o
        n = d[o]; o += 1
        if n > 127: n = (n & 127) + 128 * d[o]; o += 1
        o += n; return d[o - n:o].decode("latin1")
    bones = []
    for _ in range(u4()): bones.append(text()); o += 14
    gems = {}
    for _ in range(u4()):
        text(); layers = u4(); tex = []
        for _ in range(u4()): tex.append(text()); u4()
        nv = u4(); size = 28 + 8 * layers + 24; a = np.frombuffer(d, "u1", nv * size, o).reshape(nv, size); o += nv * size; nt = u4(); t = np.frombuffer(d, "<u4", 3 * nt, o).reshape(-1, 3).astype(int); o += 12 * nt
        k = 28 + 8 * layers; bone = bones[int(np.bincount(np.maximum(np.frombuffer(a[:, k:k + 2].tobytes(), "<i2"), 0)).argmax())]
        if tex[0].startswith("pam_obj"): gems[bone.split()[-1]] = np.frombuffer(a[:, :12].tobytes(), "<f4").reshape(nv, 3).astype(float), t, tex[2]
    return gems


def gems(folder, out):
    G = xps(folder + "/xps.xps"); order = ["b", "g", "p", "r", "bg", "w", "y"]; rgb = []
    for k in order:                                          # its colour: the brighter half of its own reflection picture
        a = np.asarray(Image.open(folder + "/" + G[k][2]).convert("RGB")).reshape(-1, 3) / 255.; m = a.max(1); c = a[m > np.quantile(m, .55)].mean(0); rgb.append(c / c.max() * (0.94 if k == "w" else 1.0))
    P, T, _ = G["b"]; P = P - (P.min(0) + P.max(0)) / 2; P /= (P.max(0) - P.min(0)).max(); F = []
    for t in T:
        n = np.cross(P[t[1]] - P[t[0]], P[t[2]] - P[t[0]])
        if np.linalg.norm(n) > 1e-9: n = unit(n); F.append((t, n if n @ P[t].mean(0) > 0 else -n))
    key = lambda i: tuple(P[i].round(4)); edge = {}
    for f, (t, n) in enumerate(F):
        for q in range(3): edge.setdefault(frozenset((key(t[q]), key(t[(q + 1) % 3]))), []).append(n)
    v = []; S = 256; lines = Image.new("L", (4 * S, 4 * S)); dr = ImageDraw.Draw(lines)
    cell = lambda k: np.array([[8, 8], [248, 8], [8, 504]]) + np.array([256 * (k % 4), 512 * (k // 4)])     # eight little triangles, one for each choice of drawn edges
    for k in range(8):
        for q in range(3):
            if k >> q & 1: dr.line([tuple(cell(k)[q]), tuple(cell(k)[(q + 1) % 3])], fill=255, width=20)
    for t, n in F:
        k = sum(1 << q for q in range(3) if len(e := edge[frozenset((key(t[q]), key(t[(q + 1) % 3])))]) < 2 or e[0] @ e[1] < .995); c = cell(k) / 1024
        for q in range(3): v += [*P[t[q]], *n, *c[q]]
    lines = lines.resize((S, S), Image.LANCZOS)
    y, x = np.mgrid[0:S, 0:S] / (S / 2 - .5) - 1; r = np.hypot(x, y); a = np.arctan2(y, x); rng = np.random.default_rng(7); burst = np.zeros((S, S))   # a ring of rays, drawn here
    for _ in range(90):
        c, w, lo, hi, g = rng.uniform(-np.pi, np.pi), rng.uniform(.006, .022), rng.uniform(.30, .52), rng.uniform(.62, .97), rng.uniform(.35, 1); off = np.abs((a - c + np.pi) % (2 * np.pi) - np.pi); k = np.clip((r - lo) / (hi - lo), 0, 1); burst += g * np.exp(-(off / (w * (1 - .7 * k) + 1e-4)) ** 2) * (r > lo) * (r < hi) * np.sin(np.pi * k ** .6)
    burst = np.clip(burst + .22 * np.exp(-((r - .55) / .10) ** 2), 0, 1); n = len(v) // 8
    open(out + "/emeralds.rrgems", "wb").write(b"RGM2" + struct.pack("<I21f", n, *np.array(rgb).ravel()) + np.array(v, "<f4").tobytes() + lines.tobytes() + (burst * 255).round().astype("u1").tobytes())
    print("gems", n // 3, "triangles each,", np.array(rgb).round(2).tolist())


if __name__ == "__main__":
    skin, sol, rest, out = sys.argv[1:5]; os.makedirs(out, exist_ok=True); figure(container(skin), rest, out); gems(sol, out)
