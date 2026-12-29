"""Writes a skinned figure for the game's own model reader (gx_custom_racer.h) as a .glb, for the converters beside this file."""
import io, json, struct
import numpy as np
from PIL import Image
from bike_dark_rider import quat, unit


def between(a, b):
    """the shortest turn from direction a to direction b"""
    a, b = unit(a), unit(b); v = np.cross(a, b); K = np.array([[0, -v[2], v[1]], [v[2], 0, -v[0]], [-v[1], v[0], 0]]); return np.eye(3) + K + K @ K / (1 + a @ b)


def write(path, name, P, N, uv, J, W, parts, joints=(), parent=(), world=()):
    """P N uv: the points; J W: four joints and weights each; parts: (name, triangles, picture or a colour 0..255, bright by itself);
    joints: names, each one's parent (-1 none) and its place when bound (4 x 4); none = a thing that does not move (a gear's picture). Returns the points kept and the box round them."""
    # points that say the same are one (sources write a point again for every triangle or seam: half of Silver's): the game moves and lights each
    say = [np.round(P * 1e5), np.round(uv * 1024), np.round(N * 8)] + ([J * (W > .004), np.round(W * 64)] if len(joints) else [])
    _, one, of = np.unique(np.hstack(say).astype(np.int64), axis=0, return_index=True, return_inverse=True); of = of.ravel()
    P, N, uv = P[one], N[one], uv[one]; J, W = (J[one], W[one]) if len(joints) else (J, W); parts = [(q[0], of[q[1]]) + tuple(q[2:]) for q in parts]
    used = np.zeros(len(P), bool)
    for q in parts: used[q[1]] = True
    keep = np.flatnonzero(used); new = np.full(len(P), -1); new[keep] = np.arange(len(keep)); V = len(keep)
    buf = b""; views = []; acc = []; prims = []; mats = []; images = []; pics = {}
    def put(b, **k):
        nonlocal buf
        views.append(dict(buffer=0, byteOffset=len(buf), byteLength=len(b))); buf += b + b"\0" * (-len(b) % 4)
        if k: acc.append(dict(bufferView=len(views) - 1, **k)); return len(acc) - 1
        return len(views) - 1
    f4 = dict(componentType=5126, count=V); f = lambda a: a[keep].astype("<f4").tobytes()
    attr = dict(POSITION=put(f(P), type="VEC3", min=P[keep].min(0).tolist(), max=P[keep].max(0).tolist(), **f4), NORMAL=put(f(N), type="VEC3", **f4), TEXCOORD_0=put(f(uv), type="VEC2", **f4))
    if len(joints): attr.update(JOINTS_0=put(J[keep].astype("<u2").tobytes(), componentType=5123, type="VEC4", count=V), WEIGHTS_0=put(f(W), type="VEC4", **f4))
    for n, t, pic, bright in parts:
        m = dict(name=n, pbrMetallicRoughness=dict(metallicFactor=0))
        if isinstance(pic, tuple): m["pbrMetallicRoughness"]["baseColorFactor"] = [c / 255 for c in pic] + [1]
        else:
            if id(pic) not in pics:
                b = io.BytesIO(); (pic if isinstance(pic, Image.Image) else Image.fromarray(pic if pic.shape[2] == 4 and pic[..., 3].min() < 255 else pic[..., :3])).save(b, "PNG")
                pics[id(pic)] = len(images); images.append(dict(bufferView=put(b.getvalue()), mimeType="image/png"))
            m["pbrMetallicRoughness"]["baseColorTexture"] = dict(index=pics[id(pic)])
        if bright: m["extensions"] = dict(KHR_materials_unlit={})
        t = new[t]; mats.append(m); prims.append(dict(attributes=attr, material=len(mats) - 1, indices=put(t.astype("<u4").tobytes(), componentType=5125, type="SCALAR", count=t.size)))
    nodes = []; ib = len(joints) and put(np.array([np.linalg.inv(w).T for w in world]).astype("<f4").tobytes(), componentType=5126, type="MAT4", count=len(joints))
    for i, p in enumerate(parent):
        L = np.linalg.inv(world[p]) @ world[i] if p >= 0 else world[i]; d = dict(name=joints[i], translation=L[:3, 3].tolist(), rotation=quat(L[:3, :3]).tolist()); c = [k for k, q in enumerate(parent) if q == i]
        if c: d["children"] = c
        nodes.append(d)
    nodes.append(dict(name=name, mesh=0, skin=0))
    g = dict(asset=dict(version="2.0"), extensionsUsed=["KHR_materials_unlit"], scene=0, scenes=[dict(nodes=[i for i, p in enumerate(parent) if p < 0] + [len(joints)])], nodes=nodes, meshes=[dict(primitives=prims)],
             skins=[dict(joints=list(range(len(joints))), inverseBindMatrices=ib)], textures=[dict(source=i) for i in range(len(images))], images=images, materials=mats, accessors=acc, bufferViews=views, buffers=[dict(byteLength=len(buf))])
    if not len(joints): del g["skins"], nodes[-1]["skin"]
    if not images: del g["images"], g["textures"]
    j = json.dumps(g).encode(); j += b" " * (-len(j) % 4)
    with open(path, "wb") as o: o.write(struct.pack("<4s2I", b"glTF", 2, 28 + len(j) + len(buf)) + struct.pack("<I4s", len(j), b"JSON") + j + struct.pack("<I4s", len(buf), b"BIN\0") + buf)
    return V, (P[keep].min(0).round(3), P[keep].max(0).round(3))
