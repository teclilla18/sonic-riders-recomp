#!/usr/bin/env python3
"""Data for the animation comparison tool (tools/anim_compare/index.html). Everything it writes is local only:
the recording and the exported racer model come from the player's own disc.

    py -3 -I tools/anim_compare/make_data.py <recording.rrar> <motion-map.ini> <out folder>

recording.rrar: a race recorded with SR_ANIMREC=<file> (rr_anim.c: racer 0's animation id, state word and the game's
local pose per step). Writes native-board.js (per animation id the longest unbroken run, every 2nd step = 30 fps,
up to 4 s) and current-map.js (the motion map the tool starts from). The tool folder also needs native.glb (the
racer's rigged model, launcher model exporter: SR_EXPORT=PS00,build/modkit-test), silver.glb (the character's
model with clips, tools/ninja2glb --clips), gear.glb, and three.js (vendor/: three.module.js, three.core.js,
jsm/loaders/GLTFLoader.js, jsm/utils/BufferGeometryUtils.js, jsm/utils/SkeletonUtils.js, jsm/controls/OrbitControls.js).
Serve the folder over http (py -3 -m http.server 8765 --bind 127.0.0.1): browsers do not load models from file://.
"""
import collections
import json
import os
import struct
import sys


def main():
    if len(sys.argv) != 4:
        print(__doc__)
        return 2
    rec, mmap, out = sys.argv[1:]
    b = open(rec, "rb").read()
    if struct.unpack_from("<I", b, 0)[0] != 0x52414152:
        raise SystemExit("not an SR_ANIMREC recording")
    n = struct.unpack_from("<I", b, 4)[0]
    parents = list(struct.unpack_from("<%di" % n, b, 8))
    o, size = 8 + 4 * n, 12 + n * 40
    frames = []
    while o + size <= len(b):
        step, anim, state = struct.unpack_from("<III", b, o)
        frames.append((step, anim, state, struct.unpack_from("<%df" % (n * 10), b, o + 12)))
        o += size
    runs, current = collections.defaultdict(list), None
    for i, (step, anim, _, _) in enumerate(frames):
        if current and current[0] == anim and frames[i - 1][0] + 1 == step:
            current[1].append(i)
        else:
            current = (anim, [i])
            runs[anim].append(current)
    total = collections.Counter(f[1] for f in frames)
    data = {"nodes": n, "parents": parents, "anims": {}}
    for anim, rs in runs.items():
        best = max(rs, key=lambda r: len(r[1]))[1][:240:2]
        state = collections.Counter(frames[i][2] for i in best).most_common(1)[0][0]
        data["anims"][str(anim)] = {"steps": total[anim], "state": "%08X" % state, "first_step": frames[best[0]][0],
                                    "frames": [[round(x, 4) for x in frames[i][3]] for i in best]}
    os.makedirs(out, exist_ok=True)
    open(os.path.join(out, "native-board.js"), "w").write("window.NATIVE=" + json.dumps(data, separators=(",", ":")) + ";")
    m = {}
    for line in open(mmap, encoding="utf-8"):
        line = line.strip()
        if line and line[0] != "#" and "=" in line:
            k, v = (x.strip() for x in line.split("=", 1))
            m[k] = v
    open(os.path.join(out, "current-map.js"), "w").write("window.CURRENT_MAP=" + json.dumps(m) + ";")
    print("%d animation ids, %d steps recorded" % (len(data["anims"]), len(frames)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
