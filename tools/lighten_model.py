#!/usr/bin/env python3
"""A lighter copy of a skinned character model for weak graphics chips: fewer triangles, fewer see-through layers.

    py -3 tools/lighten_model.py character.glb character-light.glb --dll meshopt.dll [--keep 0.35] [--drop 18,20,...] [--solid 17]

The game draws character-light.glb instead of character.glb where settings_gpu_is_weak() says so (gx_custom_racer.h). Bones, clips,
materials and pictures stay as they are, so hide_materials and motion-map.ini fit both. Every kept point is one of the original's
(position, normal, picture place, weights), so nothing is re-skinned. --drop: material numbers whose pieces are left out (fur shells).
--dll: meshoptimizer's simplifier (MIT, github.com/zeux/meshoptimizer: src/simplifier.cpp + allocator.cpp as a library with C names);
nothing of it is in the game or this repository.
"""
import argparse
import ctypes
import json
import struct

import numpy as np

CT = {5120: "i1", 5121: "u1", 5122: "<i2", 5123: "<u2", 5125: "<u4", 5126: "<f4"}
NC = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("src"); ap.add_argument("dst")
    ap.add_argument("--dll", required=True)
    ap.add_argument("--keep", type=float, default=0.35, help="share of the triangles to aim for")
    ap.add_argument("--error", type=float, default=0.02, help="largest move, as a share of the piece's size")
    ap.add_argument("--drop", default="", help="material numbers left out")
    ap.add_argument("--solid", default="", help="see-through material numbers drawn solid instead (the innermost fur shell)")
    a = ap.parse_args()
    drop = {int(x) for x in a.drop.split(",") if x}
    lib = ctypes.CDLL(a.dll)
    fn = lib.meshopt_simplifyWithAttributes
    fn.restype = ctypes.c_size_t
    V, Z, F, U = ctypes.c_void_p, ctypes.c_size_t, ctypes.c_float, ctypes.c_uint
    fn.argtypes = [V, V, Z, V, Z, Z, V, Z, V, Z, V, Z, F, U, V]
    b = open(a.src, "rb").read()
    n = struct.unpack_from("<I", b, 12)[0]
    j = json.loads(b[20:20 + n])
    blob = b[20 + n + 8:]
    for x in a.solid.split(","):
        if x:  # without its picture too: the game cuts holes by the picture's own transparency
            j["materials"][int(x)].pop("alphaMode", None)
            j["materials"][int(x)].get("pbrMetallicRoughness", {}).pop("baseColorTexture", None)

    def read(i):
        c = j["accessors"][i]; v = j["bufferViews"][c["bufferView"]]
        t = np.dtype(CT[c["componentType"]]); k = NC[c["type"]]
        at = v.get("byteOffset", 0) + c.get("byteOffset", 0); step = v.get("byteStride", 0)
        if step and step != t.itemsize * k:
            raw = np.frombuffer(blob, "u1", step * (c["count"] - 1) + t.itemsize * k, at)
            idx = np.arange(c["count"])[:, None] * step + np.arange(t.itemsize * k)[None, :]
            return raw[idx].copy().view(t).reshape(c["count"], k)
        return np.frombuffer(blob, t, c["count"] * k, at).reshape(c["count"], k).copy()

    out, views = bytearray(), []

    def put(data, target=None):
        while len(out) % 4: out.append(0)
        v = {"buffer": 0, "byteOffset": len(out), "byteLength": len(data)}
        if target: v["target"] = target
        out.extend(data); views.append(v)
        return len(views) - 1

    new = {}   # accessor number -> replacement array
    before = after = pts0 = pts1 = 0
    for m in j["meshes"]:
        kept = []
        for q in m["primitives"]:
            ix = read(q["indices"]).reshape(-1).astype("<u4"); before += len(ix) // 3
            at = {k: read(i) for k, i in q["attributes"].items()}
            pts0 += len(at["POSITION"])
            if q.get("material") in drop: continue
            pos = at["POSITION"].astype("<f4").copy(order="C")
            ext = float((pos.max(0) - pos.min(0)).max()) or 1.0
            attr = np.hstack([at["NORMAL"], at["TEXCOORD_0"]]).astype("<f4").copy(order="C")
            w = np.array([0.5, 0.5, 0.5, 1.0, 1.0], "<f4")
            res = np.zeros_like(ix); err = ctypes.c_float()
            want = max(36, int(len(ix) // 3 * a.keep) * 3)
            k = fn(res.ctypes.data, ix.ctypes.data, len(ix), pos.ctypes.data, len(pos), 12, attr.ctypes.data, 20, w.ctypes.data, 5, None,
                   want, a.error, 0, ctypes.byref(err))
            res = res[:k]; use, inv = np.unique(res, return_inverse=True)
            q["_ix"] = inv.astype("<u2" if len(use) < 65536 else "<u4"); q["_at"] = {n_: v[use] for n_, v in at.items()}
            after += k // 3; pts1 += len(use); kept.append(q)
        m["primitives"] = kept
    # everything else (clips, skin, pictures) is copied as it is
    acc = []; amap = {}
    used = set()
    for s in j.get("skins", []): used.add(s["inverseBindMatrices"])
    for an in j.get("animations", []):
        for s in an["samplers"]: used |= {s["input"], s["output"]}
    for i in sorted(used):
        c = dict(j["accessors"][i]); c.pop("byteOffset", None); c["bufferView"] = put(read(i).tobytes()); amap[i] = len(acc); acc.append(c)
    for s in j.get("skins", []): s["inverseBindMatrices"] = amap[s["inverseBindMatrices"]]
    for an in j.get("animations", []):
        for s in an["samplers"]: s["input"], s["output"] = amap[s["input"]], amap[s["output"]]
    for m in j["meshes"]:
        for q in m["primitives"]:
            ix = q.pop("_ix"); at = q.pop("_at")
            acc.append({"bufferView": put(ix.tobytes(), 34963), "componentType": 5123 if ix.dtype.itemsize == 2 else 5125, "count": len(ix), "type": "SCALAR"})
            q["indices"] = len(acc) - 1
            for k, i in list(q["attributes"].items()):
                c = dict(j["accessors"][i]); c.pop("byteOffset", None); d = at[k]
                c.update(bufferView=put(d.tobytes(), 34962), count=len(d))
                if k == "POSITION": c["min"], c["max"] = d.min(0).tolist(), d.max(0).tolist()
                acc.append(c); q["attributes"][k] = len(acc) - 1
    for im in j.get("images", []):
        v = j["bufferViews"][im["bufferView"]]; o = v.get("byteOffset", 0)
        im["bufferView"] = put(blob[o:o + v["byteLength"]])
    # a mesh with nothing left: its node keeps its place without it
    gone = {i for i, m in enumerate(j["meshes"]) if not m["primitives"]}
    keep = [i for i in range(len(j["meshes"])) if i not in gone]
    for nd in j["nodes"]:
        if "mesh" in nd:
            if nd["mesh"] in gone: nd.pop("mesh"); nd.pop("skin", None)
            else: nd["mesh"] = keep.index(nd["mesh"])
    j["meshes"] = [j["meshes"][i] for i in keep]
    while len(out) % 4: out.append(0)
    j["accessors"], j["bufferViews"], j["buffers"] = acc, views, [{"byteLength": len(out)}]
    js = json.dumps(j, separators=(",", ":")).encode(); js += b" " * (-len(js) % 4)
    with open(a.dst, "wb") as f:
        f.write(struct.pack("<4sII", b"glTF", 2, 28 + len(js) + len(out)) + struct.pack("<I4s", len(js), b"JSON") + js +
                struct.pack("<I4s", len(out), b"BIN\0") + out)
    print(f"{before} -> {after} triangles, {pts0} -> {pts1} points, {len(b) // 1024} -> {(28 + len(js) + len(out)) // 1024} KB")


if __name__ == "__main__":
    main()
