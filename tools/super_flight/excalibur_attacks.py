#!/usr/bin/env python3
"""Sonic's four sword combos with Excalibur (user, 2026-12-27: "quality over quantity ... string some logical ones"):
    python excalibur_attacks.py <folder with chr_sonic.skl.pxd, combo_accel_kick01.bin, combo_accel_punch01.bin> <attack.rrflight>
A row a game step, rows as convert.py's. The game's blow falls on the last strike: its step is told to rr_run.c (k_blow there).
 1 cut, backhand and a leap into an overhead chop   2 wide swing and wheel ("Black Knight Sonic" by rockymodsepik), then a chop
 3 two spins and a rising slash                      4 two thrusts and a lunge
All but the two moves of 2 are posed by hand. Where a foot is on the road the game puts his running legs under the pose (rr_run.c slash_run)."""
import struct, sys, subprocess, tempfile, os
import numpy as np
from excalibur_burst import row, mix, unit, HOLD, TOP, REACH, quat
A = lambda hip, hips, chest, head, lu, lf, ru, rf, blade, legs: (hip, hips, chest, head, lu, lf, ru, rf, blade, *legs)
LEFT = HOLD[9:]; f = lambda v: (-v[0], v[1], v[2]); RIGHT = tuple(f(v) for v in (*LEFT[3:], *LEFT[:3]))
TUCK = ((.22, -.30, .93), (.05, -.80, -.60), (.10, -.75, .66), (-.24, -.55, .80), (-.08, -.70, -.71), (-.16, -.80, .58))
CROUCH = ((.45, -.45, .77), (.10, -.95, -.30), (.25, -.38, .89), (-.55, -.50, .67), (-.12, -.90, -.42), (-.45, -.40, .80))
def play(keys, n):  # step, pose or row, how it gets there: s smooth, i gathers speed, o stops softly
    K = [(t, k if isinstance(k, np.ndarray) else row(k), e) for t, k, e in keys]; out = []
    for t in range(n):
        i = max(j for j in range(len(K)) if K[j][0] <= t)
        if i == len(K) - 1: out.append(K[i][1]); continue
        (t0, a, _), (t1, b, e) = K[i], K[i + 1]; u = (t - t0) / (t1 - t0)
        out.append(mix(a, b, u ** 1.8 if e == "i" else 1 - (1 - u) ** 2 if e == "o" else u * u * (3 - 2 * u)))
    return out
def spun(r, yaw):  # the whole pose turned about the upright
    c, s = np.cos(yaw), np.sin(yaw); M = np.array([[c, 0, s], [0, 1, 0], [-s, 0, c]]); o = r.copy(); h = np.array([0, np.sin(yaw / 2), 0, np.cos(yaw / 2)])
    o[:3] = M @ r[:3]
    for i in range(8):
        q = r[3 + 4 * i:7 + 4 * i]; o[3 + 4 * i:6 + 4 * i] = h[3] * q[:3] + q[3] * h[:3] + np.cross(h[:3], q[:3]); o[6 + 4 * i] = h[3] * q[3] - h[:3] @ q[:3]
    for i in range(10): o[35 + 3 * i:38 + 3 * i] = M @ r[35 + 3 * i:38 + 3 * i]
    return o
def moved(clip, up, n):  # a move of the mod over n steps
    with tempfile.TemporaryDirectory() as d:
        subprocess.run([sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)), "excalibur_flight.py"), sys.argv[1], d + "/m", "attack"], check=True, stdout=subprocess.DEVNULL)
        b = open(d + "/m", "rb").read()
    o = 12
    for c in range(clip + 1):
        k, = struct.unpack_from("<I", b, o); a = np.frombuffer(b, "<f4", k * 65, o + 8).reshape(k, 65).astype(float); o += 8 + 260 * k
    a = a.copy(); a[:, 1] += up; x = np.linspace(0, k - 1, n); return [mix(a[int(v)], a[min(int(v) + 1, k - 1)], v % 1) for v in x]

WIND = A((0, .86, -.02), (-26, 3), (-46, 2), (-4, 0), (.50, -.45, .74), (-.15, -.05, .99), (-.74, .30, -.60), (-.12, .88, -.46), (.02, .42, -.91), LEFT)
CUT = A((0, .76, .06), (20, 10), (40, 20), (6, 6), (.74, -.55, .38), (.62, -.30, -.72), (.25, -.55, .80), (.66, -.42, .62), (.62, -.42, .66), LEFT)
CUT2 = A((0, .75, .06), (26, 11), (50, 22), (8, 6), (.78, -.55, .28), (.55, -.30, -.78), (.40, -.60, .69), (.86, -.42, .28), (.90, -.42, -.10), LEFT)
BACK = A((0, .82, .05), (-14, 2), (-34, -4), (-4, 0), (.62, -.40, .67), (.20, -.20, .96), (-.62, -.02, .78), (-.70, .30, .65), (-.72, .42, .55), RIGHT)
BACK2 = A((0, .84, .03), (-20, 0), (-44, -8), (-6, -4), (.62, -.35, .70), (.20, -.10, .97), (-.86, .15, .48), (-.80, .52, .30), (-.88, .46, -.10), RIGHT)
HIGH = A((0, 1.22, .04), (0, -4), (0, -16), (0, 4), (.42, .72, .55), (-.74, .62, -.26), (-.36, .86, .36), (.34, .90, -.27), (.02, .30, -.95), TUCK)
CHOP = A((0, .68, .12), (6, 18), (8, 32), (0, 0), (.22, -.74, .64), (-.72, -.28, .62), (-.40, -.68, .62), (.62, -.30, .72), (.02, -.26, .97), LEFT)
CHOP2 = A((0, .70, .10), (6, 16), (8, 29), (0, 0), (.22, -.73, .65), (-.72, -.24, .62), (-.40, -.67, .63), (.62, -.26, .74), (.02, -.18, .98), LEFT)
one = play([(0, WIND, "s"), (9, WIND, "s"), (15, CUT, "i"), (21, CUT2, "o"), (24, CUT2, "s"), (30, BACK, "i"), (36, BACK2, "o"), (47, HIGH, "s"), (52, HIGH, "s"), (58, CHOP, "i"), (63, CHOP2, "o"), (84, CHOP2, "s")], 85)

swing, wheel = moved(1, 1.02, 30), moved(0, 1.25, 28)
two = swing + play([(0, swing[-1], "s"), (8, wheel[0], "s")], 9)[1:] + wheel[1:] + play([(0, wheel[-1], "s"), (5, row(CHOP), "i"), (10, row(CHOP2), "o"), (22, row(CHOP2), "s")], 23)[1:]

COIL = A((0, .66, 0), (38, 12), (62, 16), (6, 0), (.55, -.40, .73), (-.50, -.20, .84), (.30, -.42, .86), (.88, -.10, .46), (.88, .02, -.47), CROUCH)
OUT = A((0, .72, 0), (0, 8), (-14, 8), (0, 0), (.80, -.25, .55), (.90, -.05, .43), (-.96, -.12, .26), (-.99, -.06, .12), (-.93, .04, .36), CROUCH)
UNDER = A((0, .62, .02), (-30, 14), (-48, 22), (-4, 4), (.60, -.50, .62), (.30, -.50, .81), (-.62, -.72, -.30), (-.45, -.86, .22), (-.42, -.76, -.50), LEFT)
RISE = A((0, 1.12, .10), (14, -4), (24, -14), (4, -6), (.70, -.55, .45), (.50, -.60, -.62), (-.10, .62, .78), (.22, .90, .37), (.18, .86, .48), TUCK)
RISE2 = A((0, 1.00, .08), (20, -4), (32, -14), (6, -6), (.72, -.55, .42), (.50, -.60, -.62), (.02, .80, .60), (.28, .95, .05), (.30, .90, -.31), LEFT)
WHIRL = ((.30, .34, .89), (.10, -.80, -.59), (.12, -.62, .77), (-.34, -.40, -.85), (-.16, .10, -.98), (-.20, -.75, -.63))  # one knee high, the other leg trails
three = play([(0, COIL, "s"), (10, COIL, "s")], 11); turn = 4 * np.pi
for t in range(1, 33):
    u = t / 32; v = u * u * (3 - 2 * u); a = mix(row(COIL), row(OUT), min(1, t / 6)); a = mix(a, row(UNDER), max(0, (t - 25) / 7))
    # the whirl is a leap: he goes on at full speed, and on the road he could not turn round on his feet (user, 2026-12-30)
    up = np.sin(np.pi * min(1, max(0, (t - 1) / 29))) ** .6; tuck = min(1, up / .7); a[1] += .56 * up
    for i, d in enumerate(WHIRL): j = 47 + 3 * i; a[j:j + 3] = unit(a[j:j + 3] * (1 - tuck) + np.array(d) * tuck)
    three.append(spun(a, -v * turn))
three += play([(0, row(UNDER), "s"), (4, row(UNDER), "s"), (11, row(RISE), "i"), (17, row(RISE2), "o"), (24, row(CHOP2), "s"), (34, HOLD, "s")], 35)[1:]

PULL = A((0, .84, -.08), (-24, 4), (-42, 4), (0, 0), (.42, -.20, .88), (.06, .06, 1.0), (-.52, -.42, -.74), (-.16, .30, .94), (.02, .06, 1.0), LEFT)
STAB = A((0, .80, .16), (24, 8), (50, 8), (4, 0), (.70, -.45, -.55), (.40, -.55, -.73), (-.06, -.05, 1.0), (.08, .04, 1.0), (.02, .05, 1.0), RIGHT)
STAB2 = A((0, .78, .18), (26, 10), (54, 12), (4, 0), (.70, -.45, -.55), (.40, -.55, -.73), (-.02, .12, .99), (.10, .16, .98), (.02, .20, .98), RIGHT)
DEEP = A((0, .70, -.16), (-34, 6), (-58, 6), (-4, 0), (.36, -.12, .92), (.04, .10, 1.0), (-.50, -.32, -.80), (-.20, .42, .88), (.03, .08, 1.0), CROUCH)
LUNGE = A((0, .64, .34), (30, 16), (58, 16), (4, -4), (.72, -.30, -.62), (.45, -.30, -.84), (-.02, -.02, 1.0), (.08, .04, 1.0), (.01, .03, 1.0), RIGHT)
four = play([(0, PULL, "s"), (6, PULL, "s"), (11, STAB, "i"), (14, STAB, "s"), (21, PULL, "s"), (26, STAB2, "i"), (29, STAB2, "s"), (41, DEEP, "s"), (48, DEEP, "s"), (53, LUNGE, "i"), (70, LUNGE, "s"), (80, HOLD, "s")], 81)
if __name__ == "__main__":
    blob = b""
    for n, r in (("cuts", one), ("swing and wheel", two), ("spins", three), ("thrusts", four)):
        a = np.array(r, "<f4"); assert a.shape[1] == 65 and np.isfinite(a).all(); blob += struct.pack("<If", len(a), 60.0) + a.tobytes(); print(n, len(a), "steps")
    open(sys.argv[2], "wb").write(b"RFL1" + struct.pack("<2I", 4, 65) + blob)
