"""Give every skating loop of a Shadow's Shoes sidecar the same stride phase.

The loops come from different sources (SA2-style run and dash, the modern dash), each starting at another point of
the stride. Blending them by speed needs the same leg forward at the same phase, or the legs fight (a wobble).
Each loop is shifted in time (cyclic, resampled) so its left foot is furthest forward at the phase of the reference
loop (clip 1). Poses are unchanged; only where the loop starts.

usage: align_shadow_skate.py <in.rrskate> <native skeleton .bin> <out.rrskate> [<reference clip> <loop clip> ...]
"""
import math
import struct
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
from blender_rrmot import load_skeleton

REFERENCE = 1                 # "Normal Dash" slot
LOOPS = (9, 10, 11, 12)       # SA2 Run, SA2 Dash Left, SA2 Dash Right, Modern Dash
FOOT_L, FOOT_R = 62, 67


def q2m(q):
    x, y, z, w = q
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def main(source, skeleton, out, reference=REFERENCE, loops=LOOPS):
    _, parents, bind = load_skeleton(Path(skeleton).read_bytes())
    rest = [np.array(m) for m in bind]
    local = [np.linalg.inv(rest[p]) @ rest[i] if p >= 0 else rest[i] for i, p in enumerate(parents)]
    data = Path(source).read_bytes()
    magic, signature, nbones, nclips = struct.unpack_from("<4sIII", data, 0)
    if magic != b"RSK2":
        raise ValueError("expected an RSK2 sidecar")
    bones = list(data[16:16 + nbones])
    offset = 16 + nbones
    clips = []
    for _ in range(nclips):
        frames, fps = struct.unpack_from("<If", data, offset)
        offset += 8
        q = np.frombuffer(data, "<f4", frames * nbones * 4, offset).reshape(frames, nbones, 4).copy()
        offset += frames * nbones * 16
        v = np.frombuffer(data, "<f4", frames, offset).copy()
        offset += frames * 4
        clips.append([frames, fps, q, v])

    def peak(q):  # phase 0..1 where the left foot is furthest ahead of the right one
        signal = []
        for f in range(len(q) - 1):
            world = []
            for i, p in enumerate(parents):
                m = local[i].copy()
                if i in bones:
                    scale = np.linalg.norm(m[:3, :3], axis=0)
                    m[:3, :3] = q2m(q[f, bones.index(i)]) * scale
                world.append(world[p] @ m if p >= 0 else m)
            signal.append(world[FOOT_L][2, 3] - world[FOOT_R][2, 3])
        s = np.array(signal)
        return (-np.angle(np.fft.rfft(s - s.mean())[1]) / (2 * math.pi)) % 1.0

    reference_clip = reference
    reference = peak(clips[reference_clip][2])
    for c in loops:
        if c >= nclips or clips[c][0] < 3:
            continue
        frames, _, q, v = clips[c]
        period = frames - 1
        shift = ((peak(q) - reference) % 1.0) * period
        nq, nv = np.empty_like(q), np.empty_like(v)
        for k in range(period):
            pos = (k + shift) % period
            a, t = int(pos), pos - int(pos)
            b = (a + 1) % period
            qa, qb = q[a], q[b].copy()
            qb[np.sum(qa * qb, axis=1) < 0] *= -1
            mix = qa * (1 - t) + qb * t
            nq[k] = mix / np.linalg.norm(mix, axis=1, keepdims=True)
            nv[k] = v[a] * (1 - t) + v[b] * t
        for k in range(1, period):  # keep neighbouring samples on the same quaternion hemisphere
            nq[k][np.sum(nq[k - 1] * nq[k], axis=1) < 0] *= -1
        nq[period], nv[period] = nq[0], nv[0]
        clips[c][2], clips[c][3] = nq, nv
        print(f"clip {c}: shifted {shift / period:+.3f} of a stride, now peaks at {peak(nq):.3f} (reference {reference:.3f})")

    stream = bytearray(data[:16 + nbones])
    for frames, fps, q, v in clips:
        stream += struct.pack("<If", frames, fps) + q.astype("<f4").tobytes() + v.astype("<f4").tobytes()
    Path(out).write_bytes(stream)


if __name__ == "__main__":
    # optional: <reference clip> <loop clip> ... (defaults: Shadow's set)
    extra = [int(x) for x in sys.argv[4:]]
    main(*sys.argv[1:4], *([extra[0], tuple(extra[1:])] if extra else []))
