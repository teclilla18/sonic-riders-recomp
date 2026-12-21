#!/usr/bin/env python3
"""Wavefront OBJ (+ one PNG texture) -> a gear.glb for an added Extreme Gear (gear/<Name>/gear.glb).

    py -3 -I tools/obj2glb.py <model.obj> <texture.png> <out.glb>

One mesh, one material: positions, normals and texture coordinates as they are in the OBJ (its v axis is flipped,
glTF counts from the top), the PNG embedded unchanged. No scaling or re-centring: the model must already sit as the
game's boards do (top of the board at y = 0, nose along +z; compare with an existing gear.glb's bounds, printed).
Faces with more than three corners are split as a fan. The material carries the same "riders_material" extras the
runtime's gear renderer reads (one texture stage, lit).
"""
import json
import struct
import sys


def main():
    if len(sys.argv) != 4:
        print(__doc__)
        return 2
    obj, png, out = sys.argv[1:]
    v, vt, vn, verts, index, tris = [], [], [], [], {}, []
    for line in open(obj, encoding="utf-8", errors="replace"):
        p = line.split()
        if not p:
            continue
        if p[0] == "v":
            v.append(tuple(float(x) for x in p[1:4]))
        elif p[0] == "vt":
            vt.append((float(p[1]), 1.0 - float(p[2])))
        elif p[0] == "vn":
            vn.append(tuple(float(x) for x in p[1:4]))
        elif p[0] == "f":
            corner = []
            for c in p[1:]:
                a = (c.split("/") + ["", ""])[:3]
                key = (int(a[0]) - 1, int(a[1]) - 1 if a[1] else -1, int(a[2]) - 1 if a[2] else -1)
                if key not in index:
                    index[key] = len(verts)
                    verts.append(key)
                corner.append(index[key])
            for k in range(1, len(corner) - 1):
                tris.append((corner[0], corner[k], corner[k + 1]))
    if not tris or len(verts) > 65535:
        raise SystemExit("no faces, or more than 65535 vertices")
    pos = b"".join(struct.pack("<3f", *v[a]) for a, _, _ in verts)
    nrm = b"".join(struct.pack("<3f", *(vn[c] if c >= 0 else (0.0, 1.0, 0.0))) for _, _, c in verts)
    uv = b"".join(struct.pack("<2f", *(vt[b] if b >= 0 else (0.0, 0.0))) for _, b, _ in verts)
    idx = b"".join(struct.pack("<3H", *t) for t in tris)
    image = open(png, "rb").read()
    if image[:8] != b"\x89PNG\r\n\x1a\n":
        raise SystemExit("the texture must be a PNG")
    chunks, views = b"", []
    for blob, target in ((image, None), (pos, 34962), (nrm, 34962), (uv, 34962), (idx, 34963)):
        chunks += b"\0" * (-len(chunks) % 4)
        view = {"buffer": 0, "byteOffset": len(chunks), "byteLength": len(blob)}
        if target:
            view["target"] = target
        views.append(view)
        chunks += blob
    chunks += b"\0" * (-len(chunks) % 4)
    used = [v[a] for a, _, _ in verts]
    lo = [min(p[k] for p in used) for k in range(3)]
    hi = [max(p[k] for p in used) for k in range(3)]
    doc = {
        "asset": {"version": "2.0", "generator": "Riders Rebuilt obj2glb"},
        "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0}],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2}, "indices": 3, "material": 0}]}],
        "materials": [{"doubleSided": True, "alphaMode": "BLEND",
                       "pbrMetallicRoughness": {"metallicFactor": 0, "baseColorFactor": [1, 1, 1, 1], "baseColorTexture": {"index": 0}},
                       "extras": {"riders_material": {"ambient": [0.9, 0.9, 0.9], "diffuse": [0.65, 0.65, 0.65], "specular": [1, 1, 1],
                                                      "power": 0, "alpha": 1, "stages": [{"flags": "0x400C0101", "texture": 0}]}}}],
        "images": [{"bufferView": 0, "mimeType": "image/png"}], "textures": [{"source": 0}],
        "bufferViews": views,
        "accessors": [
            {"bufferView": 1, "componentType": 5126, "count": len(verts), "type": "VEC3", "min": lo, "max": hi},
            {"bufferView": 2, "componentType": 5126, "count": len(verts), "type": "VEC3"},
            {"bufferView": 3, "componentType": 5126, "count": len(verts), "type": "VEC2"},
            {"bufferView": 4, "componentType": 5123, "count": len(tris) * 3, "type": "SCALAR"}],
        "buffers": [{"byteLength": len(chunks)}],
    }
    text = json.dumps(doc, separators=(",", ":")).encode()
    text += b" " * (-len(text) % 4)
    total = 12 + 8 + len(text) + 8 + len(chunks)
    with open(out, "wb") as f:
        f.write(struct.pack("<4sII", b"glTF", 2, total))
        f.write(struct.pack("<I4s", len(text), b"JSON") + text)
        f.write(struct.pack("<I4s", len(chunks), b"BIN\0") + chunks)
    print("%s: %d vertices, %d triangles, bounds %s .. %s" % (out, len(verts), len(tris),
                                                              [round(x, 3) for x in lo], [round(x, 3) for x in hi]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
