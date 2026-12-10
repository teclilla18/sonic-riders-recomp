"""Pack a mesh-emitter boost effect into the runtime's local `boost-fx.rrfx`.

Inputs are the player's own local files (never committed): emitter definitions as JSON, their textures (DDS) and
the meshes written by tools/export_fx_meshes.py. Each emitter that emits a mesh becomes one layer: which mesh and
texture, how often it is emitted, how long an element lives, its size, random roll, colour, brightness and the
alpha / scale curves over its life. The runtime (runtime/src/gx_boost_fx.h) replays those emitters.

usage: build_boost_fx.py --emitters <folder> --textures <folder, searched recursively> --meshes <meshes.json>
                         --out boost-fx.rrfx [--sustain NAME ...] [--impact NAME ...] [--sustain-root NAME]
                         [--impact-root NAME] [--texture-fallback A=B ...]
Layer names are emitter file names without ".cemt.json".
"""
import argparse
import json
import struct
from pathlib import Path

from PIL import Image

LAYER_FLOATS = 96
MAX_KEYS = 8


def val(v):
    return v["value"] if isinstance(v, dict) and "value" in v else v


def keys(animation, tracks):
    if not animation:
        return []
    per_track = [{k["frame"]: val(k["value"]) for k in t["keyframes"]} for t in animation["tracks"][:tracks]]
    frames = sorted(set().union(*[set(t) for t in per_track]))

    def sample(track, frame):
        pts = sorted(track.items())
        if frame <= pts[0][0]:
            return pts[0][1]
        for (f0, v0), (f1, v1) in zip(pts, pts[1:]):
            if frame <= f1:
                return v0 + (v1 - v0) * (frame - f0) / (f1 - f0)
        return pts[-1][1]
    return [[float(f)] + [sample(t, f) for t in per_track] for f in frames][:MAX_KEYS]


def layer(path, group, mesh_index, texture_index):
    ep = json.loads(Path(path).read_text(encoding="utf-8"))["emitterParam"]
    el, tp, em = ep["elementParam"], ep["transformParam"], ep["emitParam"]
    et, c = el["transformParam"], el["colorParams"][0]
    uv = el["textures"][0]["uvAnimationParams"][0]
    out = [0.0] * LAYER_FLOATS
    fps = 60.0
    out[0:9] = [group, mesh_index, texture_index, val(em["emitInterval"]) * fps, val(em["emissionCount"]),
                val(el["lifetime"]) * fps, el["lifetime"]["jitter"],
                em["duration"] * fps if em["duration"] > 0 else -1.0, em["startDelay"] * fps]
    out[9:12] = [tp["position"][k] for k in "xyz"]
    out[12:15] = [tp["rotation"][k] for k in "xyz"]
    out[15:18] = [val(et["size"][k]) for k in "xyz"]
    out[18:21] = [val(et["rotation"][k]) for k in "xyz"]
    out[21:24] = [et["rotation"][k]["jitter"] for k in "xyz"]
    out[24:27] = [val(et["angularVelocity"][k]) / fps for k in "xyz"]
    out[27:30] = [val(x) for x in c["color1"]]
    out[30] = val(c["luminance1"])
    out[31:35] = [uv["scale"]["x"], uv["scale"]["y"], uv["translation"]["x"], uv["translation"]["y"]]
    alpha = keys(c["alphaAnimation1"], 1) or [[0.0, val(c["alpha1"])]]
    out[35] = len(alpha)
    for i, (frame, value) in enumerate(alpha):
        out[36 + 2 * i:38 + 2 * i] = [frame, value]
    scale = keys(el["scaleAnimation"], 3) or [[0.0] + [val(et["scale"][k]) for k in "xyz"]]
    out[52] = len(scale)
    for i, key in enumerate(scale):
        out[53 + 4 * i:57 + 4 * i] = key
    lum = keys(c["luminanceAnimation1"], 1)   # brightness over life, as a factor of the base luminance
    out[85] = len(lum[:5])
    for i, (frame, value) in enumerate(lum[:5]):
        out[86 + 2 * i:88 + 2 * i] = [frame, value / max(out[30], 1e-6)]
    return out, el["modelParam"]["modelName"], el["textures"][0]["name"]


def root(path):
    """Position and rotation of the effect's root emitter (where the whole group sits on the character)."""
    tp = json.loads(Path(path).read_text(encoding="utf-8"))["emitterParam"]["transformParam"]
    return [tp["position"][k] for k in "xyz"] + [tp["rotation"][k] for k in "xyz"]


def texture(path):
    im = Image.open(path)
    im.load()
    bands = im.getbands()
    rgba = im.convert("RGBA")
    r, g, b, a = rgba.split()
    if "A" in bands:                      # grey + alpha
        lum, alpha = rgba.convert("L"), a
    else:                                 # two-channel masks: red = brightness, green = coverage
        lum, alpha = r, g
    if max(im.size) > 256:
        lum, alpha = lum.resize((256, 256), Image.LANCZOS), alpha.resize((256, 256), Image.LANCZOS)
    return Image.merge("RGBA", (lum, lum, lum, alpha))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--emitters", type=Path, required=True)
    ap.add_argument("--textures", type=Path, required=True)
    ap.add_argument("--meshes", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--sustain", nargs="*", default=[])
    ap.add_argument("--impact", nargs="*", default=[])
    ap.add_argument("--texture-fallback", nargs="*", default=[])
    ap.add_argument("--mesh-scale", nargs="*", default=[], help="MESH=factor: size of every layer using that mesh")
    ap.add_argument("--sustain-root", default="", help="root emitter of the sustained group")
    ap.add_argument("--impact-root", default="", help="root emitter of the impact group")
    args = ap.parse_args()
    fallback = dict(x.split("=") for x in args.texture_fallback)
    mesh_scale = {k: float(v) for k, v in (x.split("=") for x in args.mesh_scale)}
    meshes = json.loads(args.meshes.read_text())
    mesh_names, texture_names, layers = [], [], []
    for group, names in ((0, args.sustain), (1, args.impact)):
        for name in names:
            path = args.emitters / (name + ".cemt.json")
            _, model, tex = layer(path, group, 0, 0)
            if model not in meshes:
                print(f"skipped {name}: no mesh {model!r}")
                continue
            found = list(args.textures.rglob(tex + ".dds"))
            if not found and tex in fallback:
                print(f"{name}: texture {tex} is not supplied, using {fallback[tex]}")
                tex = fallback[tex]
                found = list(args.textures.rglob(tex + ".dds"))
            if not found:
                print(f"skipped {name}: no texture {tex!r}")
                continue
            if model not in mesh_names:
                mesh_names.append(model)
            if tex not in texture_names:
                texture_names.append(tex)
            values, _, _ = layer(path, group, mesh_names.index(model), texture_names.index(tex))
            factor = mesh_scale.get(model, 1.0)
            values[15:18] = [v * factor for v in values[15:18]]
            root_name = args.impact_root if group else args.sustain_root
            if root_name:
                values[78:84] = root(args.emitters / (root_name + ".cemt.json"))
            layers.append(values)
            print(f"layer {len(layers) - 1}: {name} ({'impact' if group else 'sustained'}) mesh {model} texture {tex}")
    stream = bytearray(struct.pack("<4sIII", b"RFX1", len(texture_names), len(mesh_names), len(layers)))
    for name in texture_names:
        im = texture(next(args.textures.rglob(name + ".dds")))
        stream += struct.pack("<II", *im.size) + im.tobytes()
    for name in mesh_names:
        vertices = meshes[name]
        stream += struct.pack("<I", len(vertices))
        for x, y, z, u, v, r, g, b, a in vertices:
            stream += struct.pack("<5f4B", x, y, z, u, v, *[max(0, min(255, round(c * 255))) for c in (r, g, b, a)])
    for values in layers:
        stream += struct.pack(f"<{LAYER_FLOATS}f", *values)
    args.out.write_bytes(stream)
    print(f"{args.out}: {len(texture_names)} textures, {len(mesh_names)} meshes, {len(layers)} layers, {len(stream)} bytes")


if __name__ == "__main__":
    main()
