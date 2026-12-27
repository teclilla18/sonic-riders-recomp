#!/usr/bin/env python3
"""Sonic's usual shoes from an unpacked Sonic Frontiers model (pac.py) as the race's shoe file:
    python normal_shoes.py <folder with chr_sonic.model + textures> <out: running-shoes/Sonic/normal.glb>
Each foot's pieces of the "cloth" mesh (shoe, strap, sole, sock), at the size and place of the Soap Shoes' file."""
import io, json, struct, sys
from pathlib import Path
import numpy as np
from PIL import Image
sys.path.insert(0, str(Path(__file__).parent))
import hhmodel

SIZE, FRONT = 1.19, 0.300        # Frontiers' shoe to Riders'; the toe's z
src, out = Path(sys.argv[1]), Path(sys.argv[2])
nodes, meshes = hhmodel.read(str(src / "chr_sonic.model"))
m = next(m for m in meshes if m["material"] == "chr_sonic_cloth")
P, N, U, T = m[(0, 0)], m[(3, 0)], m[(5, 0)], m["tri"]
foot = np.array(["Foot" in nodes[b][0] or "Toe" in nodes[b][0] or "Socks" in nodes[b][0] for b in m["bones"]])
slot = m[(2, 0)].astype(int); W = (m[(1, 0)] * np.where(slot < len(foot), foot[np.minimum(slot, len(foot) - 1)], False)).sum(1)  # 255 = no bone
T = T[(W[T] > 0.5).all(1)]
blob, views, acc, gl, gn = b"", [], [], [], []
def add(a, kind, target):
    global blob
    d = a.tobytes(); blob += b"\0" * (-len(blob) % 4)
    views.append({"buffer": 0, "byteOffset": len(blob), "byteLength": len(d), "target": target}); blob += d
    x = {"bufferView": len(views) - 1, "componentType": 5126 if a.dtype == np.float32 else 5123, "count": len(a), "type": kind}
    if kind == "VEC3": x["min"], x["max"] = a.min(0).tolist(), a.max(0).tolist()
    if kind == "SCALAR": x["count"] = a.size
    acc.append(x); return len(acc) - 1
every = P[np.unique(T)]; low, toe = every[:, 1].min(), every[:, 2].max()
for side, name in ((1, "shoe_L"), (-1, "shoe_R")):
    t = T[(P[T][:, :, 0] * side > 0).all(1)]
    v, i = np.unique(t, return_inverse=True); p = P[v].copy()
    mid = (p[:, 0].min() + p[:, 0].max()) / 2
    q = np.stack([(p[:, 0] - mid) * SIZE + side * 0.1477, (p[:, 1] - low) * SIZE, (p[:, 2] - toe) * SIZE + FRONT], 1)
    n = N[v] / np.maximum(np.linalg.norm(N[v], axis=1, keepdims=True), 1e-6)
    a = {"POSITION": add(q.astype("f4"), "VEC3", 34962), "NORMAL": add(n.astype("f4"), "VEC3", 34962), "TEXCOORD_0": add(U[v].astype("f4"), "VEC2", 34962)}
    gl.append({"name": name, "primitives": [{"attributes": a, "indices": add(i.reshape(-1).astype("u2"), "SCALAR", 34963), "material": 0}]})
    gn.append({"mesh": len(gl) - 1, "name": name})
    print(name, len(t), "triangles", q.min(0).round(3), q.max(0).round(3))
png = io.BytesIO(); Image.open(src / "chr_sonic_cloth_abd.dds").convert("RGB").resize((512, 512), Image.LANCZOS).save(png, "PNG")
blob += b"\0" * (-len(blob) % 4); views.append({"buffer": 0, "byteOffset": len(blob), "byteLength": len(png.getvalue())}); blob += png.getvalue()
blob += b"\0" * (-len(blob) % 4)
j = {"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0, 1]}], "nodes": gn, "meshes": gl, "accessors": acc, "bufferViews": views,
     "buffers": [{"byteLength": len(blob)}], "images": [{"bufferView": len(views) - 1, "mimeType": "image/png"}], "textures": [{"source": 0}],
     "materials": [{"name": "Soap Shoes PS00", "doubleSided": True, "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}, "metallicFactor": 0, "roughnessFactor": 0.5}}]}
js = json.dumps(j).encode(); js += b" " * (-len(js) % 4)
out.write_bytes(struct.pack("<3I", 0x46546C67, 2, 28 + len(js) + len(blob)) + struct.pack("<2I", len(js), 0x4E4F534A) + js + struct.pack("<2I", len(blob), 0x004E4942) + blob)
