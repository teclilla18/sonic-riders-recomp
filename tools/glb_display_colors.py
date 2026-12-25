"""A .glb's plain material colours as the racer drawing shows them.

    python tools/glb_display_colors.py <in.glb> <out.glb>

glTF stores a material's colour factor in linear light; our racer drawing uses the number as the shown colour, so a
figure coloured by factors alone (no picture) came out dark and off in hue. This rewrites every factor to its shown
(sRGB) value. Materials with a picture and a white factor are left as they are."""
import json, struct, sys


def shown(v):
    return 12.92 * v if v <= 0.0031308 else 1.055 * v ** (1 / 2.4) - 0.055


def main():
    b = open(sys.argv[1], "rb").read()
    n = struct.unpack_from("<I", b, 12)[0]
    j = json.loads(b[20:20 + n])
    rest = b[20 + n:]
    changed = 0
    for m in j.get("materials", []):
        p = m.get("pbrMetallicRoughness", {})
        f = p.get("baseColorFactor")
        if f and f[:3] != [1, 1, 1]:
            p["baseColorFactor"] = [round(shown(x), 4) for x in f[:3]] + [f[3]]
            changed += 1
    js = json.dumps(j, separators=(",", ":")).encode()
    js += b" " * (-len(js) % 4)
    out = struct.pack("<III", 0x46546C67, 2, 12 + 8 + len(js) + len(rest)) + struct.pack("<II", len(js), 0x4E4F534A) + js + rest
    open(sys.argv[2], "wb").write(out)
    print(changed, "material colours rewritten")


if __name__ == "__main__":
    main()
