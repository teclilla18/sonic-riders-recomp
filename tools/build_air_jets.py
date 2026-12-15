"""Build a private Shadow profile from extracted projects. Requires Pillow and Blender.
Run with --help. No source project or installed file is changed.
"""
import argparse
import hashlib
import json
import math
from pathlib import Path
import struct
import subprocess
import tempfile
import wave


def one(root, pattern):
    (result,) = root.rglob(pattern)
    return result


def read(root, name):
    return json.loads(one(root, name + ".json").read_text(encoding="utf-8-sig"))


def thigh(path):
    data = path.read_bytes()
    if struct.unpack_from("<4sIII", data) != (b"RSK2", 3738174205, 21, 13):
        raise ValueError("Need Shadow's 13-clip skate bank")
    idx = data[16:37].index(60)
    offset = 37
    for clip in range(13):
        count, fps = struct.unpack_from("<If", data, offset)
        offset += 8
        if clip == 12:
            if count < 3 or fps <= 0:
                raise ValueError("Empty modern dash")
            return [struct.unpack_from("<4f", data, offset + (i * 21 + idx) * 16) for i in range(count - 1)]
        offset += count * 340


def offset_phase(installed, original):
    a, b = thigh(installed), thigh(original)
    def error(k):
        result = 0
        for i, q in enumerate(a):
            t = (i / len(a) + k / (len(b) * 16)) * len(b)
            j, u = int(t), t % 1
            x, y = b[j % len(b)], b[(j + 1) % len(b)]
            v = [(1-u)*r + u*s for r, s in zip(x, y)]
            result += 1 - abs(sum(r*s for r, s in zip(v, q))) / math.hypot(*v)
        return result / len(a)
    residual, shift = min((error(k), k) for k in range(len(b) * 16))
    if residual > 0.001:
        raise ValueError("Cannot match the converted stride")
    return shift / (len(b) * 16)


BIND = """
import bpy, json, sys
arm = next(o for o in bpy.context.scene.objects if o.type=='ARMATURE' and 'EffectJet1_L' in o.data.bones)
def xyz(v): return [v.x, v.z, -v.y]
jets = []
for side in 'LR':
    ankle = arm.matrix_world @ arm.data.bones['Foot_'+side].head_local
    for i in range(1,6):
        m = arm.matrix_world @ arm.data.bones[f'EffectJet{i}_{side}'].matrix_local
        jets.append([xyz((m.translation-ankle)*1.18),xyz(m.to_3x3().col[1].normalized())])
with open(sys.argv[-1],'w') as f: json.dump(jets,f)
"""


def build(args):
    from PIL import Image
    bank = args.play / "shadow-shoes.rrskate"
    shift = offset_phase(bank, args.unaligned)
    with tempfile.TemporaryDirectory() as temp:
        output = Path(temp)/"jets.json"
        subprocess.run([args.blender, "-b", "--factory-startup", "--disable-autoexec",
                        one(args.ref, "*Textured Bind Pose.blend"), "--python-exit-code", "1",
                        "--python-expr", BIND, "--", output], check=True)
        jets = json.loads(output.read_text())
    raw = (args.play / "shadow-air-shoes.rrjets").read_bytes()
    if len(raw) != 124 or raw[:4] != b"AJT1":
        raise ValueError("Missing AJT1 anchors")
    points = list(struct.iter_unpack("<3f", raw[4:]))
    for i, (pos, axis) in enumerate(jets):
        base = i // 5 * 5
        projected = [r + a - b for r,a,b in zip(points[base], pos, jets[base][0])]
        if math.dist(projected, points[i]) > .001 or axis[1] > -.5:
            raise ValueError("Incompatible shoe bind")
    clips = read(args.work, "Clip triggers")["dash_center"]["triggers"]
    n = len(read(args.work, "Dash shoe positions")["samples"]) - 1
    times = {t["name"]: (t["unknown2"]/n - shift) % 1 for t in clips}
    phases = [times[k] for k in ("LEFT", "RIGHT", "o:0:1", "o:7:0")]
    print("Dash shift", shift, "L/R contacts then toe FX", phases)
    attach = read(args.work, "Attachments")
    for clip in ("dash_center", "trg_chr_shadow@footfire01"):
        refs = attach[clip]["emitters"]
        for i in range(10):
            names = sorted(x["emitterName"] for x in refs if x["boneName"] == f"EffectJet{i%5+1}_{'LR'[i//5]}")
            if names != ["ef_sd_footfire01"] + (["ef_sd_footfire02"] if i%5 == 2 else []):
                raise ValueError("Unknown outlet mapping")
    def emitter(name):
        d = read(args.work, name+".cemt")
        if d["emitterCount"] != 1 or one(args.work, name+".cemt").read_bytes()[:3] != b"CMT":
            raise ValueError(name)
        return d["emitterParam"]["elementParam"]
    children = [c["name"] for c in emitter("ef_sd_footfire01")["childEffects"] if c["name"]]
    layers = [emitter(name) for name in sorted(children)]
    glow = emitter("ec_sd_footfire01_glow01")
    light = emitter("ef_sd_footfire02")
    if len(layers) != 2 or light["particleType"] != "POINT_LIGHT":
        raise ValueError("Unsupported layer set")
    def mask(e, size):
        with Image.open(one(args.work, e["textures"][0]["name"]+".dds")) as im:
            return im.getchannel(0).resize(size, Image.Resampling.LANCZOS)
    atlas = Image.new("L", (256,512))
    atlas.paste(mask(layers[0], (256,256)))
    atlas.paste(mask(glow, (128,128)), (0,256))
    atlas.paste(mask(emitter("ef_ft_walk_ge01"), (128,128)), (128,256))
    colors = [v["value"] for e in layers+[glow,light] for v in e["colorParams"][0]["color1"]]
    life = [e["lifetime"]["value"] for e in layers+[glow]]
    axes = [x for _, axis in jets for x in axis]
    payload = raw[4:] + struct.pack("<49f", *axes, *phases, *colors, *life) + atlas.tobytes()
    cue = read(args.work, "Skate cue")
    waves = read(args.work, "Waveform index")
    if cue["SequenceTable"]["NumTracks"] != 2 or cue["CueNameTable"]["CueName"] != "sd_skate":
        raise ValueError("Unexpected skate cue")
    for number, key in [(74,"sd_skate"), (75,"sd_skate"), (64,"sd_boost_run")]:
        w = next(w for w in waves if w["stream"] == number)
        with wave.open(str(one(args.work, Path(w["file"]).name))) as stream:
            if key not in w["cues"] or stream.getnchannels()!=1 or stream.getsampwidth()!=2:
                raise ValueError(key)
            pcm = stream.readframes(stream.getnframes())
            if hashlib.sha256(pcm).hexdigest() != w["pcm_sha256"]:
                raise ValueError("Waveform index mismatch")
            loop = w["loop"] or dict(start=0,end=0)
            payload += struct.pack("<4I",stream.getframerate(),len(pcm)//2,loop["start"],loop["end"]) + pcm
    args.out.parent.mkdir(parents=True,exist_ok=True)
    args.out.write_bytes(b"AJF1" + payload)
    print(args.out, len(payload)+4)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for flag in ("ref","work","play","unaligned","out","blender"):
        parser.add_argument("--"+flag,type=Path,required=True)
    build(parser.parse_args())
