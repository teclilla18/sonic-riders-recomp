"""A copy of a character's own racer-sized character.glb with its fur brought to a target colour: in every picture of
the file the purple pixels (blue and red above green) are moved towards white so that the most common purple becomes the
target; whites, greys and other colours stay. For tools/shoes_model_blender.py (the worn head and tail beside other
clothing).

    python tools/shoes_model_fur.py <character.glb> <out.glb> <r,g,b 0-255>
"""
import io
import json
import struct
import sys

from PIL import Image


def purple(p):
    return p[2] > p[1] + 20 and p[0] > p[1] + 10 and max(p[:3]) - min(p[:3]) > 40


def main():
    d = open(sys.argv[1], "rb").read()
    n = struct.unpack_from("<I", d, 12)[0]
    j = json.loads(d[20:20 + n])
    base = 20 + n + 8
    views = j["bufferViews"]
    data = [d[base + v.get("byteOffset", 0): base + v.get("byteOffset", 0) + v["byteLength"]] for v in views]
    target = [int(x) for x in sys.argv[3].split(",")]
    imgs = {im["bufferView"]: Image.open(io.BytesIO(data[im["bufferView"]])).convert("RGBA") for im in j.get("images", [])}
    count = {}
    for img in imgs.values():
        for p in img.getdata():
            if purple(p):
                count[p[:3]] = count.get(p[:3], 0) + 1
    if not count:
        sys.exit("no purple in the pictures of " + sys.argv[1])
    main_c = max(count, key=count.get)
    # towards white by a fixed share of the way: the main purple lands on the target, lighter shades stay lighter (a plain
    # multiply turned the light fur white, which the model's material then showed as grey)
    keep = [(255 - target[k]) / max(1, 255 - main_c[k]) for k in range(3)]
    for k, img in imgs.items():
        px = [tuple(max(0, min(255, int(255 - (255 - p[c]) * keep[c]))) for c in range(3)) + (p[3],) if purple(p) else p
              for p in img.getdata()]
        img.putdata(px)
        out = io.BytesIO()
        img.save(out, "PNG")
        data[k] = out.getvalue()
    for im in j.get("images", []):
        im["mimeType"] = "image/png"
    blob = bytearray()
    for v, b in zip(views, data):
        while len(blob) % 4:
            blob.append(0)
        v["byteOffset"] = len(blob)
        v["byteLength"] = len(b)
        blob += b
    while len(blob) % 4:
        blob.append(0)
    j["buffers"][0]["byteLength"] = len(blob)
    js = json.dumps(j, separators=(",", ":")).encode()
    js += b" " * (-len(js) % 4)
    with open(sys.argv[2], "wb") as f:
        f.write(struct.pack("<4sII", b"glTF", 2, 12 + 8 + len(js) + 8 + len(blob)))
        f.write(struct.pack("<I4s", len(js), b"JSON") + js)
        f.write(struct.pack("<I4s", len(blob), b"BIN\0") + bytes(blob))
    print("fur", main_c, "->", target, "in", len(imgs), "pictures")


if __name__ == "__main__":
    main()
