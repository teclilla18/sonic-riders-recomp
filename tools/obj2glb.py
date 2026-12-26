#!/usr/bin/env python3
"""Wavefront OBJ (+ PNG textures) -> a gear.glb for an added Extreme Gear (gear/<Name>/gear.glb).

    py -3 -I tools/obj2glb.py <model.obj> <texture.png> <out.glb> [options]
    py -3 -I tools/obj2glb.py <model.obj> <texture folder> <out.glb> [options]

One PNG: one mesh part, one material. A folder: one part per "usemtl" name in the OBJ, each with the PNG of that name
from the folder (<name>.png). Positions, normals and texture coordinates as they are in the OBJ (its v axis is
flipped, glTF counts from the top), the PNGs embedded unchanged.

The model must end up sitting as the game's boards do: top of the board at y = 0, nose along +z, about 1.15 long
(compare with an existing gear.glb's bounds; this prints the result's). Options for a model that does not:
    --length <n>   scaled so that its length along z is n
    --top          moved down so that the top of its middle third (where the rider stands) is at y = 0, and centred along z
    --turn         turned half around (the nose was along -z)
    --scale <n>    made n times as large, evenly, about the middle of its deck (the top of its middle third, halfway
                   along z): the deck keeps its height, so the rider's feet stay where they were. For a slim board
                   that looks small beside the game's at the same length (applied after the options above)
A file without normals gets smooth ones made from its faces. Faces with more than three corners are split as a fan. Each material carries the "riders_material" extras the
runtime's gear renderer reads (one texture stage, lit).
"""
import json
import os
import struct
import sys


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    length = None
    if "--length" in sys.argv:
        k = sys.argv.index("--length")
        length = float(sys.argv[k + 1])
        args.remove(sys.argv[k + 1])
    scale = None
    if "--scale" in sys.argv:
        k = sys.argv.index("--scale")
        scale = float(sys.argv[k + 1])
        args.remove(sys.argv[k + 1])
    top, turn = "--top" in sys.argv, "--turn" in sys.argv
    if len(args) != 3:
        print(__doc__)
        return 2
    obj, tex, out = args
    v, vt, vn = [], [], []
    parts, order, current = {}, [], ""       # material name -> (vertex keys, key -> index, triangles)
    for line in open(obj, encoding="utf-8", errors="replace"):
        p = line.split()
        if not p:
            continue
        if p[0] == "v":
            v.append([float(x) for x in p[1:4]])
        elif p[0] == "vt":
            vt.append((float(p[1]), 1.0 - float(p[2])))
        elif p[0] == "vn":
            vn.append([float(x) for x in p[1:4]])
        elif p[0] == "usemtl" and os.path.isdir(tex):
            current = p[1]
        elif p[0] == "f":
            if current not in parts:
                parts[current] = ([], {}, [])
                order.append(current)
            verts, index, tris = parts[current]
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
    if not vn:
        # no normals in the file: smooth ones from the faces (weighted by area), pointing away from the model's middle.
        # Without them every corner pointed straight up and the light fell on the whole board alike.
        acc = [[0.0, 0.0, 0.0] for _ in v]
        mid = [sum(p[k] for p in v) / len(v) for k in range(3)]
        outward = 0.0
        for m in order:
            verts, _, tris = parts[m]
            for t in tris:
                a, b, c = (v[verts[i][0]] for i in t)
                e1 = [b[k] - a[k] for k in range(3)]
                e2 = [c[k] - a[k] for k in range(3)]
                n = [e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]]
                outward += sum(n[k] * ((a[k] + b[k] + c[k]) / 3 - mid[k]) for k in range(3))
                for i in t:
                    for k in range(3):
                        acc[verts[i][0]][k] += n[k]
        flip = -1.0 if outward < 0 else 1.0
        for n in acc:
            ln = (n[0] * n[0] + n[1] * n[1] + n[2] * n[2]) ** 0.5
            vn.append([flip * x / ln for x in n] if ln > 0 else [0.0, 1.0, 0.0])
        for m in order:
            verts = parts[m][0]
            for i, (pa, pb, _) in enumerate(verts):
                verts[i] = (pa, pb, pa)
    if not order or any(len(parts[m][0]) > 65535 for m in order):
        raise SystemExit("no faces, or more than 65535 vertices in one part")
    used = [v[a] for m in order for a, _, _ in parts[m][0]]
    lo = [min(p[k] for p in used) for k in range(3)]
    hi = [max(p[k] for p in used) for k in range(3)]
    s = length / (hi[2] - lo[2]) if length else 1.0
    sign = -1.0 if turn else 1.0
    third = (hi[2] - lo[2]) / 6
    mid = (lo[2] + hi[2]) / 2
    dy = -max(p[1] for p in used if abs(p[2] - mid) <= third) if top else 0.0
    dz = -(lo[2] + hi[2]) / 2 if top else 0.0
    for p in v:
        p[0], p[1], p[2] = sign * p[0] * s, (p[1] + dy) * s, sign * (p[2] + dz) * s
    for n in vn:
        n[0], n[2] = sign * n[0], sign * n[2]
    if scale:
        used = [v[a] for m in order for a, _, _ in parts[m][0]]
        zlo, zhi = min(p[2] for p in used), max(p[2] for p in used)
        zmid = (zlo + zhi) / 2
        deck = max(p[1] for p in used if abs(p[2] - zmid) <= (zhi - zlo) / 6)
        for p in v:
            p[0], p[1], p[2] = p[0] * scale, deck + (p[1] - deck) * scale, zmid + (p[2] - zmid) * scale
    chunks, views, accessors, prims, materials, images = b"", [], [], [], [], []

    def add(blob, target=None):
        nonlocal chunks
        chunks += b"\0" * (-len(chunks) % 4)
        view = {"buffer": 0, "byteOffset": len(chunks), "byteLength": len(blob)}
        if target:
            view["target"] = target
        views.append(view)
        chunks += blob
        return len(views) - 1

    alo, ahi = [1e9] * 3, [-1e9] * 3
    for m in order:
        verts, _, tris = parts[m]
        png = os.path.join(tex, m + ".png") if os.path.isdir(tex) else tex
        image = open(png, "rb").read()
        if image[:8] != b"\x89PNG\r\n\x1a\n":
            raise SystemExit("the texture must be a PNG: " + png)
        images.append({"bufferView": add(image), "mimeType": "image/png"})
        pts = [v[a] for a, _, _ in verts]
        plo = [min(p[k] for p in pts) for k in range(3)]
        phi = [max(p[k] for p in pts) for k in range(3)]
        alo = [min(alo[k], plo[k]) for k in range(3)]
        ahi = [max(ahi[k], phi[k]) for k in range(3)]
        base = len(accessors)
        accessors += [
            {"bufferView": add(b"".join(struct.pack("<3f", *p) for p in pts), 34962), "componentType": 5126,
             "count": len(verts), "type": "VEC3", "min": plo, "max": phi},
            {"bufferView": add(b"".join(struct.pack("<3f", *(vn[c] if c >= 0 else (0.0, 1.0, 0.0))) for _, _, c in verts), 34962),
             "componentType": 5126, "count": len(verts), "type": "VEC3"},
            {"bufferView": add(b"".join(struct.pack("<2f", *(vt[b] if b >= 0 else (0.0, 0.0))) for _, b, _ in verts), 34962),
             "componentType": 5126, "count": len(verts), "type": "VEC2"},
            {"bufferView": add(b"".join(struct.pack("<3H", *t) for t in tris), 34963), "componentType": 5123,
             "count": len(tris) * 3, "type": "SCALAR"}]
        k = len(materials)
        prims.append({"attributes": {"POSITION": base, "NORMAL": base + 1, "TEXCOORD_0": base + 2}, "indices": base + 3,
                      "material": k})
        materials.append({"doubleSided": True, "alphaMode": "BLEND",
                          "pbrMetallicRoughness": {"metallicFactor": 0, "baseColorFactor": [1, 1, 1, 1],
                                                   "baseColorTexture": {"index": k}},
                          "extras": {"riders_material": {"ambient": [0.9, 0.9, 0.9], "diffuse": [0.65, 0.65, 0.65],
                                                         "specular": [1, 1, 1], "power": 0, "alpha": 1,
                                                         "stages": [{"flags": "0x400C0101", "texture": k}]}}})
    chunks += b"\0" * (-len(chunks) % 4)
    doc = {
        "asset": {"version": "2.0", "generator": "Riders Rebuilt obj2glb"},
        "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0}],
        "meshes": [{"primitives": prims}], "materials": materials, "images": images,
        "textures": [{"source": k} for k in range(len(images))],
        "bufferViews": views, "accessors": accessors, "buffers": [{"byteLength": len(chunks)}],
    }
    text = json.dumps(doc, separators=(",", ":")).encode()
    text += b" " * (-len(text) % 4)
    total = 12 + 8 + len(text) + 8 + len(chunks)
    with open(out, "wb") as f:
        f.write(struct.pack("<4sII", b"glTF", 2, total))
        f.write(struct.pack("<I4s", len(text), b"JSON") + text)
        f.write(struct.pack("<I4s", len(chunks), b"BIN\0") + chunks)
    print("%s: %d part(s), %d triangles, bounds %s .. %s" % (out, len(order), sum(len(parts[m][2]) for m in order),
                                                            [round(x, 3) for x in alo], [round(x, 3) for x in ahi]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
