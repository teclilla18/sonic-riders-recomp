"""A skinned model in SMD text form (reference pose and triangles, as many character model packs ship it) as a GLB our
renderer draws: for the model an added character wears on its Running Shoes (docs/notes/running-shoes.md).

    python tools/smd_to_glb.py <out.glb> <images folder> <scale> <file.smd> [more.smd ...]
        [--skip <text in a material name>]...   leave those materials out (effect shells, say)
        [--only <text in a material name>]...   keep only those (the footwear alone, for a card picture: written unskinned)
        [--hang <bone name start>:<degrees>]    turn that chain's points down about its first bone (a tail lying level)
        [--bones <bone name starts, comma separated>]   keep only triangles carried by those bones (with --only: the
                                                footwear and its fur without the same fur at the wrists)
        [--solid <0-255>]                       see-through pictures (fur shells) become solid, laid over that grey: for a
                                                drawing that does not cut pictures out (the card picture)
        [--ankle <bone>=<x>,<y>,<z>[,<size>]]   footwear worn on another body: the points on that bone's side are sized
                                                about the bone and moved so it stands at that place (output units)
        [--open-eyes <degrees>]                 lift the upper lids (bones EyeLidUp*, Eyelash*) round the eye by that angle
                                                and lower the lower ones a little: a reference pose with closed eyes

The model's Z is up and it faces -Y; the GLB has Y up and faces +Z. Bones become joints at their reference places with no
turn of their own (the reference pose is the bind pose), parented as in the file. Pictures are embedded as PNG, 512 px at
most. Local use: a model is its creator's and is not part of this repository.
"""
import io
import json
import math
import os
import struct
import sys

from PIL import Image


def read_smd(path):
    bones, rows, tris, sec = {}, {}, [], None
    lines = open(path, errors="replace").read().split("\n")
    i = 0
    while i < len(lines):
        s = lines[i].strip()
        if s in ("nodes", "skeleton", "triangles"):
            sec = s
        elif s == "end":
            sec = None
        elif sec == "nodes" and s:
            p = s.split('"')
            bones[int(p[0])] = (p[1], int(p[2]))
        elif sec == "skeleton" and s and not s.startswith("time"):
            v = s.split()
            rows.setdefault(int(v[0]), [float(x) for x in v[1:7]])
        elif sec == "triangles" and s:
            tri = []
            for k in range(3):
                v = lines[i + 1 + k].split()
                links = [(int(v[10 + 2 * n]), float(v[11 + 2 * n])) for n in range(int(v[9]))] if len(v) > 9 else []
                if not links:
                    links = [(int(v[0]), 1.0)]
                tri.append(([float(x) for x in v[1:4]], [float(x) for x in v[4:7]], (float(v[7]), float(v[8])), links))
            tris.append((s, tri))
            i += 3
        i += 1
    return bones, rows, tris


def bone_places(bones, rows):
    """World place of every bone in the reference pose (the turns only carry the children's offsets)."""
    def mat(r):
        x, y, z, rx, ry, rz = r
        cx, sx, cy, sy, cz, sz = math.cos(rx), math.sin(rx), math.cos(ry), math.sin(ry), math.cos(rz), math.sin(rz)
        return [[cz * cy, cz * sy * sx - sz * cx, cz * sy * cx + sz * sx, x], [sz * cy, sz * sy * sx + cz * cx, sz * sy * cx - cz * sx, y],
                [-sy, cy * sx, cy * cx, z]]

    def mul(a, b):
        return [[sum(a[i][k] * b[k][j] for k in range(3)) + (a[i][3] if j == 3 else 0) for j in range(4)] for i in range(3)]
    world = {}
    for i in sorted(bones):
        m = mat(rows.get(i, [0] * 6))
        world[i] = mul(world[bones[i][1]], m) if bones[i][1] in world else m
    return {i: [world[i][0][3], world[i][1][3], world[i][2][3]] for i in world}


def main():
    a = sys.argv[1:]
    opts = {"--skip": [], "--only": [], "--hang": [], "--open-eyes": [], "--bones": [], "--solid": [], "--ankle": []}
    rest = []
    while a:
        if a[0] in opts:
            opts[a[0]].append(a[1]); a = a[2:]
        else:
            rest.append(a[0]); a = a[1:]
    out, images, scale, files = rest[0], rest[1], float(rest[2]), rest[3:]
    bones, rows, tris = None, None, []
    for f in files:
        b, r, t = read_smd(f)
        if bones is None:
            bones, rows = b, r
        tris += t
    place = bone_places(bones, rows)
    skinned = not opts["--only"] or bool(opts["--ankle"])   # footwear worn on a body keeps its joints

    def keep(mat):
        m = mat.lower()
        if opts["--only"]:
            return any(t.lower() in m for t in opts["--only"])
        return not any(t.lower() in m for t in opts["--skip"])

    hang = []
    for h in opts["--hang"]:
        name, deg = h.split(":")
        chain = [i for i in sorted(bones) if bones[i][0].startswith(name)]
        if chain:
            hang.append((set(chain), place[chain[0]][:], math.radians(float(deg))))

    def turned(p, about, ang):
        y, z = p[1] - about[1], p[2] - about[2]
        return [p[0], about[1] + math.cos(ang) * y - math.sin(ang) * z, about[2] + math.sin(ang) * y + math.cos(ang) * z]
    for chain, about, ang in hang:
        for i in chain:
            place[i] = turned(place[i], about, ang)

    # eyes: each side's eye (the material with "eye" in its name) gives the axis the lids turn about
    lids = None
    if opts["--open-eyes"]:
        eye = [p for mat, tri in tris if "eye" in mat.lower() for p, n, t, l in tri]
        if eye:
            lids = {}
            for side in (1, -1):
                pts = [p for p in eye if p[0] * side > 0]
                ys, zs = [p[1] for p in pts], [p[2] for p in pts]
                lids[side] = (max(ys), (min(zs) + max(zs)) / 2)   # the eye's back and its middle height
            up = {i for i in bones if bones[i][0].startswith(("EyeLidUp", "Eyelash"))}
            low = {i for i in bones if bones[i][0].startswith("EyeLidLow")}
            lid_angle = math.radians(float(opts["--open-eyes"][0]))

    def conv(p):   # Z up, facing -Y  ->  Y up, facing +Z
        return (p[0] * scale, p[2] * scale, -p[1] * scale)

    ankles = []
    for o in opts["--ankle"]:
        bn, v = o.split("=")
        v = [float(x) for x in v.split(",")]
        bi = next(i for i in bones if bones[i][0] == bn)
        ankles.append((conv(place[bi]), v[:3], v[3] if len(v) > 3 else 1.0, bi))
    if ankles:
        plain = conv

        def conv(p):
            q = plain(p)
            a, to, size, _ = min(ankles, key=lambda k: abs(k[0][0] - q[0]))
            return tuple(to[k] + (q[k] - a[k]) * size for k in range(3))

    carried = tuple(t for o in opts["--bones"] for t in o.split(","))
    groups = {}
    for mat, tri in tris:
        if keep(mat) and (not carried or all(bones[max(l, key=lambda x: x[1])[0]][0].startswith(carried) for _, _, _, l in tri)):
            groups.setdefault(mat, []).append(tri)
    blob = bytearray()
    views, accessors, meshes_prims, images_j, textures, materials = [], [], [], [], [], []

    def view(data, target=None):
        while len(blob) % 4:
            blob.append(0)
        v = {"buffer": 0, "byteOffset": len(blob), "byteLength": len(data)}
        if target:
            v["target"] = target
        blob.extend(data)
        views.append(v)
        return len(views) - 1

    def accessor(data, ctype, count, kind, target=None, minmax=None):
        acc = {"bufferView": view(data, target), "componentType": ctype, "count": count, "type": kind}
        if minmax:
            acc["min"], acc["max"] = minmax
        accessors.append(acc)
        return len(accessors) - 1

    files_by_name = {f.lower(): f for f in os.listdir(images)}
    for mat, tl in groups.items():
        index, pos, nrm, uv, jn, wt, idx = {}, [], [], [], [], [], []
        for tri in tl:
            for p, n, t, links in tri:
                links = sorted(links, key=lambda l: -l[1])[:4]
                top = links[0][0]
                for chain, about, ang in hang:
                    if top in chain:
                        p = turned(p, about, ang)
                        n = turned(n, [0, 0, 0], ang)
                if ankles:   # worn footwear is one stiff piece on its side's bone
                    links = [(min(ankles, key=lambda k: abs(k[0][0] - plain(p)[0]))[3], 1.0)]
                total = sum(w for _, w in links) or 1.0
                if lids:
                    wu = sum(w for b, w in links if b in up) / total
                    wl = sum(w for b, w in links if b in low) / total
                    if wu or wl:
                        cy, cz = lids[1 if p[0] > 0 else -1]
                        ang = -(lid_angle * wu - lid_angle * 0.2 * wl)   # up over the eye (the face looks along -Y)
                        p = turned(p, [0, cy, cz], ang)
                        n = turned(n, [0, 0, 0], ang)
                links = [(b, w / total) for b, w in links] + [(0, 0.0)] * (4 - len(links))
                key = (tuple(p), tuple(n), t, tuple(links))
                k = index.get(key)
                if k is None:
                    k = index[key] = len(pos)
                    pos.append(conv(p))
                    nrm.append((n[0], n[2], -n[1]))
                    uv.append((t[0], 1.0 - t[1]))
                    jn.append([b for b, _ in links])
                    wt.append([w for _, w in links])
                idx.append(k)
        wide = len(pos) > 65535
        prim = {"attributes": {
            "POSITION": accessor(b"".join(struct.pack("<3f", *p) for p in pos), 5126, len(pos), "VEC3", 34962,
                                 ([min(p[k] for p in pos) for k in range(3)], [max(p[k] for p in pos) for k in range(3)])),
            "NORMAL": accessor(b"".join(struct.pack("<3f", *p) for p in nrm), 5126, len(nrm), "VEC3", 34962),
            "TEXCOORD_0": accessor(b"".join(struct.pack("<2f", *p) for p in uv), 5126, len(uv), "VEC2", 34962)},
            "indices": accessor(struct.pack("<%d%s" % (len(idx), "I" if wide else "H"), *idx), 5125 if wide else 5123, len(idx), "SCALAR", 34963),
            "material": len(materials)}
        if skinned:
            prim["attributes"]["JOINTS_0"] = accessor(b"".join(struct.pack("<4H", *p) for p in jn), 5123, len(jn), "VEC4", 34962)
            prim["attributes"]["WEIGHTS_0"] = accessor(b"".join(struct.pack("<4f", *p) for p in wt), 5126, len(wt), "VEC4", 34962)
        meshes_prims.append(prim)
        m = {"name": os.path.splitext(mat)[0], "doubleSided": True, "pbrMetallicRoughness": {"metallicFactor": 0.0, "roughnessFactor": 0.6}}
        f = files_by_name.get(mat.lower())
        if f:
            img = Image.open(os.path.join(images, f))
            alpha = img.mode in ("RGBA", "LA", "P") and img.convert("RGBA").getextrema()[3][0] < 250
            if alpha and opts["--solid"]:
                g = int(opts["--solid"][0])
                under = Image.new("RGBA", img.size, (g, g, g, 255))
                under.alpha_composite(Image.eval(img.convert("RGBA"), lambda v: v))
                img, alpha = under.convert("RGB"), False
            img = img.convert("RGBA" if alpha else "RGB")
            if max(img.size) > 512:
                img = img.resize((512, 512))
            o = io.BytesIO()
            img.save(o, "PNG")
            images_j.append({"bufferView": view(o.getvalue()), "mimeType": "image/png", "name": m["name"]})
            textures.append({"source": len(images_j) - 1})
            m["pbrMetallicRoughness"]["baseColorTexture"] = {"index": len(textures) - 1}
            if alpha:
                m["alphaMode"], m["alphaCutoff"] = "MASK", 0.5
        else:
            print("no picture for", mat)
        materials.append(m)
        print("%-40s %6d triangles, %6d points" % (mat, len(idx) // 3, len(pos)))

    nodes, order = [], sorted(bones)
    at = {b: k for k, b in enumerate(order)}
    if skinned:
        for b in order:
            name, parent = bones[b]
            w = conv(place[b])
            pw = conv(place[parent]) if parent in place else (0.0, 0.0, 0.0)
            n = {"name": name, "translation": [w[k] - pw[k] for k in range(3)]}
            kids = [at[c] for c in order if bones[c][1] == b]
            if kids:
                n["children"] = kids
            nodes.append(n)
        ibm = b"".join(struct.pack("<16f", 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -conv(place[b])[0], -conv(place[b])[1], -conv(place[b])[2], 1) for b in order)
        skin = {"joints": [at[b] for b in order], "inverseBindMatrices": accessor(ibm, 5126, len(order), "MAT4")}
    nodes.append({"name": "model", "mesh": 0})
    if skinned:
        nodes[-1]["skin"] = 0
    roots = [at[b] for b in order if bones[b][1] not in at] if skinned else []
    j = {"asset": {"version": "2.0", "generator": "tools/smd_to_glb.py"}, "scene": 0, "scenes": [{"nodes": roots + [len(nodes) - 1]}],
         "nodes": nodes, "meshes": [{"name": "model", "primitives": meshes_prims}], "materials": materials, "accessors": accessors,
         "bufferViews": views, "buffers": [{"byteLength": 0}]}
    if images_j:
        j["images"], j["textures"], j["samplers"] = images_j, [dict(t, sampler=0) for t in textures], [{"magFilter": 9729, "minFilter": 9987}]
    if skinned:
        j["skins"] = [skin]
    while len(blob) % 4:
        blob.append(0)
    j["buffers"][0]["byteLength"] = len(blob)
    js = json.dumps(j, separators=(",", ":")).encode()
    js += b" " * (-len(js) % 4)
    with open(out, "wb") as f:
        f.write(struct.pack("<4sII", b"glTF", 2, 12 + 8 + len(js) + 8 + len(blob)))
        f.write(struct.pack("<I4s", len(js), b"JSON") + js)
        f.write(struct.pack("<I4s", len(blob), b"BIN\0") + bytes(blob))
    print("written", out, len(js) + len(blob), "bytes,", len(order) if skinned else 0, "joints")


if __name__ == "__main__":
    main()
