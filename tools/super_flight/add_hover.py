#!/usr/bin/env python3
"""Adds the floating clip (last clip) to flight.rrflight, from the joint positions hover_joints.py (Blender) wrote for
Toei Sonic Fan's "Super Sonic SADX" model:  python add_hover.py <joints.json> <flight.rrflight>  (needs numpy)
Limb directions come from the joints; the feet's from the shoes' shape (no toe joint moves with them)."""
import json
import struct
import sys

import numpy as np

FPS = 24.0
HIP = 32.0                                          # the source's hip height, in its own units (thousandths)
ARMS = ((36, 38, 41), (25, 27, 30))                 # shoulder, elbow, wrist: left, right
LEGS = ((57, 59, 62), (47, 49, 52))                 # hip, knee, ankle
FEET = ((0.08, -0.93, 0.36), (-0.06, -0.86, 0.50))


def main(joints, path):
    src = json.load(open(joints))
    at = lambda f, i: (lambda m: np.array([m[0][3], m[2][3], -m[1][3]]) * 1000)(src["frames"][f][str(i)])  # x left, y up, z front
    unit = lambda v: v / np.linalg.norm(v)
    names = sorted(src["frames"], key=int)
    mean = np.mean([at(f, 1) for f in names], 0)
    rows = []
    for f in names[:-1]:                            # the last frame is the first again
        row = [*((at(f, 1) - mean) / HIP)]
        for pitch in (0.0, 0.0, -2.0, 7.0):         # hips, spine, chest; the head looks down a little
            a = np.radians(pitch) / 2
            row += [np.sin(a), 0, 0, np.cos(a)]
        row += [0, 0, 0, 1] * 4
        for s, e, w in ARMS:
            row += [*unit(at(f, e) - at(f, s)), *unit(at(f, w) - at(f, e))]
        for (h, k, a), foot in zip(LEGS, FEET):
            row += [*unit(at(f, k) - at(f, h)), *unit(at(f, a) - at(f, k)), *unit(np.array(foot))]
        rows.append(row)
    data = open(path, "rb").read()
    clips, per = struct.unpack_from("<2I", data, 4)
    pos = 12
    for _ in range(min(clips, 7)):
        pos += 8 + struct.unpack_from("<I", data, pos)[0] * per * 4
    out = data[:4] + struct.pack("<2I", 8, per) + data[12:pos] + struct.pack("<If", len(rows), FPS) + np.array(rows, "<f4").tobytes()
    open(path, "wb").write(out)
    print(len(rows), "frames; loop gap", np.abs(at(names[0], 38) - at(names[-1], 38)).max(), "bob", np.ptp([r[1] for r in rows]))


if __name__ == "__main__":
    main(*sys.argv[1:])
