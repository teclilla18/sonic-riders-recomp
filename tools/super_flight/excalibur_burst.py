#!/usr/bin/env python3
"""Excalibur Sonic's entrance after his change, posed by hand after the scene in Sonic and the Black Knight: he lands wide with the sword far
behind him and the free hand ahead, swings it over his head and holds it out in front with both hands:
    python excalibur_burst.py <burst.rrflight>       (numpy) one clip, a row a game step, rows as convert.py's"""
import struct, sys
import numpy as np
unit = lambda v: np.array(v, float) / np.linalg.norm(v)
def turn(yaw, pitch, roll=0):
    y, p, r = np.radians([yaw, pitch, roll]); c, s = np.cos, np.sin
    return np.array([[c(y), 0, s(y)], [0, 1, 0], [-s(y), 0, c(y)]]) @ np.array([[1, 0, 0], [0, c(p), -s(p)], [0, s(p), c(p)]]) @ np.array([[c(r), -s(r), 0], [s(r), c(r), 0], [0, 0, 1]])
def grip(fore, blade, side):  # the hand along the forearm as far as the blade, its +z, lets it
    z = unit(blade); f = np.array(fore, float); x = unit((f - (f @ z) * z) * side); return np.stack([x, np.cross(z, x), z], 1)
def palm(x, up): x = unit(x); u = np.array(up, float); y = unit(u - (u @ x) * x); return np.stack([x, y, np.cross(x, y)], 1)  # the free hand: fingers along x, its back to `up`
def held(blade): z = unit(blade); b = np.array([-1, .15, 0]); y = unit(b - (b @ z) * z); return np.stack([np.cross(y, z), y, z], 1)  # the sword hand: its back outward
# Riders' joints in his T: chest, shoulders, elbows, wrists; the handle's middle in a hand
CHEST, SHL, SHR = np.array([0, .7468, 0]), np.array([.0523, .7292, 0]), np.array([-.0523, .7292, 0])
UP, LOW_, PALM = .1385, .2346, np.array([.090, -.032, 0])
def clasp(k, chest, R):  # the left arm that brings its palm onto the handle, close behind the right hand
    z = unit(k[8]); wrist = chest @ (SHR - CHEST) + UP * unit(k[6]) + LOW_ * unit(k[7]); on = wrist + R @ (PALM * [-1, 1, 1]) - .115 * z
    b = np.array([1, .15, 0]); y = unit(b - (b @ z) * z); L = np.stack([np.cross(y, z), y, z], 1)
    sh = chest @ (SHL - CHEST); d = on - L @ PALM - sh; n = min(np.linalg.norm(d), (UP + LOW_) * .995); d = unit(d)
    c = (UP * UP + n * n - LOW_ * LOW_) / (2 * UP * n); out = np.array([.75, -.65, -.1]); out = unit(out - (out @ d) * d); u = unit(c * d + np.sqrt(max(0, 1 - c * c)) * out)
    return u, unit(n * d - UP * u), L
def quat(m):
    k = np.array([[m[0, 0] - m[1, 1] - m[2, 2], 0, 0, 0], [m[0, 1] + m[1, 0], m[1, 1] - m[0, 0] - m[2, 2], 0, 0], [m[0, 2] + m[2, 0], m[1, 2] + m[2, 1], m[2, 2] - m[0, 0] - m[1, 1], 0],
                  [m[2, 1] - m[1, 2], m[0, 2] - m[2, 0], m[1, 0] - m[0, 1], m.trace()]]) / 3
    return np.linalg.eigh(k)[1][:, -1]
# step, hips (x y z in his hip height), hips and chest and head (yaw, pitch), left upper / fore arm, right upper / fore arm, blade, left thigh / calf / foot, right
REACH = ((0, .84, -.04), (-34, 8), (-48, 12), (-6, 4), (.42, -.10, .90), (.10, .18, .98), (-.62, -.12, -.77), (-.30, .42, -.86), (.30, .02, -.95),
         (.24, -.66, .71), (.04, -.98, -.18), (.10, -.38, .92), (-.34, -.80, -.50), (-.16, -.80, -.58), (-.45, -.42, .79))
TOP = ((0, .88, .02), (-8, -4), (-10, -10), (0, -6), (.52, .62, .58), (-.62, .74, .25), (-.38, .86, .33), (.18, .97, -.10), (.04, .72, -.69),
       (.22, -.70, .68), (.04, -.98, -.18), (.10, -.38, .92), (-.32, -.84, -.44), (-.16, -.84, -.52), (-.42, -.42, .80))
HOLD = ((0, .76, .06), (10, 12), (12, 18), (0, 4), (.22, -.70, .68), (-.72, -.08, .60), (-.40, -.62, .67), (.62, -.05, .78), (.02, .30, .95),
        (.26, -.52, .81), (.04, -.98, -.20), (.10, -.38, .92), (-.36, -.72, -.59), (-.20, -.66, -.72), (-.45, -.42, .79))
KICK = ((0, .78, -.06), (12, 6), (15, 10), (0, 0), (.24, -.64, .73), (-.72, .00, .60), (-.42, -.56, .71), (.62, .04, .78), (.02, .40, .92), *HOLD[9:])
LOW = ((0, .80, -.05), (-37, 11), (-53, 15), (-6, 6), *REACH[4:8], (.34, -.10, -.93), *REACH[9:])
KEYS = ((0, REACH), (6, LOW), (20, REACH), (27, TOP), (32, HOLD), (36, KICK), (46, HOLD), (72, HOLD))
def row(k):
    hip, chest, head = turn(*k[1]), turn(*k[2]), turn(*k[3])
    L, R = palm((-.15, .15, 1), (1, .3, 0)) if k[5][0] < -.7 else palm(k[5], (0, 1, 0)), held(k[8]) if k[5][0] < -.7 or unit(k[7]) @ unit(k[8]) > .92 else grip(k[7], k[8], -1)  # laid along the handle
    lu, lf = k[4], k[5]
    if k[5][0] < -.7: R = held(k[8]); lu, lf, L = clasp(k, chest, R)
    q = [quat(m) for m in (hip, chest, chest, head, chest, L, chest, R)]
    return np.array([*k[0], *np.concatenate(q), *np.concatenate([unit(v) for v in (lu, lf, k[6], k[7], *k[9:])])])
def mix(a, b, u):
    o = a + (b - a) * u
    for i in range(8):
        s = slice(3 + 4 * i, 7 + 4 * i); d = b[s] if a[s] @ b[s] >= 0 else -b[s]; o[s] = unit(a[s] + (d - a[s]) * u)
    for i in range(10): s = slice(35 + 3 * i, 38 + 3 * i); o[s] = unit(o[s])
    return o
if __name__ == "__main__":
    rows = []
    for t in range(73):
        n = max(i for i in range(len(KEYS) - 1) if KEYS[i][0] <= t); (t0, a), (t1, b) = KEYS[n], KEYS[n + 1]; u = (t - t0) / (t1 - t0)
        u = u * u if t0 == 20 else 1 - (1 - u) ** 2 if t0 == 27 else u * u * (3 - 2 * u)  # the swing gathers speed and stops hard
        rows.append(mix(row(a), row(b), u))
    a = np.array(rows, "<f4"); assert a.shape == (73, 65) and np.isfinite(a).all()
    open(sys.argv[1], "wb").write(b"RFL1" + struct.pack("<2I", 1, 65) + struct.pack("<If", 73, 60.0) + a.tobytes()); print(a.shape)
