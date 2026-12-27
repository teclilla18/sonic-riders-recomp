#!/usr/bin/env python3
"""Super Sonic's flight clips from an Unreal Engine 5 mod (IoStore .utoc / .ucas, uncompressed, ACL animation data)
to super-sonic/flight.rrflight. Optional developer tool: players get the finished file.

    clang++ -std=c++17 -O2 -DNDEBUG -I<acl>/includes -I<rtm>/includes acl_dump.cpp -o acl_dump   (ACL 2.1+, RTM: MIT)
    python convert.py <mod.utoc> <mod.ucas> <acl_dump> <work folder> <out.rrflight>            (needs numpy)

The mod does not hold its skeleton (Normal_Skeleton), and a bone that keeps its rest pose has no data in it. What the
clips do hold is enough for a body: the order of the bones (parents first), the length of each limb bone (its local
+Z axis points at its child) and the sides (+X left). Bone frame: X left, Y front, Z up; model space there: X left,
-Y up, Z front (the root's own rotation is one of the missing ones). Checked by drawing every clip as a stick figure.

Output "RFL1": u32 clips, u32 floats per row; per clip u32 rows, float rows per second, the rows. A row is laid out
like rr_run.c's drift rows (hips offset, 8 turns away from the rest pose, 10 limb directions); game model space:
X left, Y up, Z front.
"""
import os
import struct
import subprocess
import sys

import numpy as np

CLIPS = ("ride_idle_high_loop", "ride_grip_left_loop", "ride_grip_right_loop", "ride_drift_left_loop",
         "ride_drift_right_loop", "goal_win_01_loop", "start_dash_high")
FPS = 60.0
TO_GAME = np.diag([1.0, -1.0, 1.0])                              # their model space -> ours
REST = np.array([[1.0, 0, 0], [0, 0, 1.0], [0, 1.0, 0]])         # our axes in their bone frame
DOWN = np.diag([1.0, -1.0, -1.0])                                # the bone between hips and thighs (never moves)
CLAVICLE = {75: (-0.07, 0.70, 0.07, 0.70), 99: (-0.07, -0.70, -0.07, 0.70)}  # their rest turn (other clips have it)
PARENT = {1: 0, 2: 1, 3: 2, 4: 3, 5: 4, 75: 3, 77: 75, 79: 77, 99: 3, 101: 99, 103: 101,
          130: 1, 132: 130, 134: 132, 135: 134, 137: 1, 139: 137, 141: 139, 142: 141}


def assets(utoc, ucas):
    """clip name -> bytes, for each package of an uncompressed container"""
    t, c = open(utoc, "rb").read(), open(ucas, "rb").read()
    head, entries, blocks, _, methods = struct.unpack_from("<5I", t, 20)
    size, = struct.unpack_from("<I", t, 44)
    if t[:16] != b"-==--==--==--==-" or methods:
        raise SystemExit("not an uncompressed IoStore container")
    pos = head + 12 * entries
    where = [(int.from_bytes(t[pos + 10 * i:pos + 10 * i + 5], "big"),
              int.from_bytes(t[pos + 10 * i + 5:pos + 10 * i + 10], "big")) for i in range(entries)]
    pos += 10 * entries
    start = [int.from_bytes(t[pos + 12 * i:pos + 12 * i + 5], "little") for i in range(blocks)]
    for off, length in where:
        data = b"".join(c[start[b]:start[b] + size] for b in range(off // size, (off + length + size - 1) // size))
        yield data[:length]


def turn(q):
    x, y, z, w = np.asarray(q, float) / np.linalg.norm(q)
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def quat(m):
    k = np.array([[m[0, 0] - m[1, 1] - m[2, 2], 0, 0, 0], [m[1, 0] + m[0, 1], m[1, 1] - m[0, 0] - m[2, 2], 0, 0],
                  [m[2, 0] + m[0, 2], m[2, 1] + m[1, 2], m[2, 2] - m[0, 0] - m[1, 1], 0],
                  [m[2, 1] - m[1, 2], m[0, 2] - m[2, 0], m[1, 0] - m[0, 1], m[0, 0] + m[1, 1] + m[2, 2]]]) / 3.0
    q = np.linalg.eigh(k)[1][:, 3]
    return q if q[3] >= 0 else -q


def row(frame):
    w = {0: np.eye(3)}
    for i in sorted(PARENT):
        q = frame[i, :4]
        if i in CLAVICLE and np.abs(q - (0, 0, 0, 1)).max() < 1e-6:
            q = CLAVICLE[i]
        w[i] = w[PARENT[i]] @ (DOWN if i in (130, 137) else np.eye(3)) @ turn(q)
    away = lambda i, rest=np.eye(3): quat(TO_GAME @ w[i] @ rest.T @ REST)
    aim = lambda i: TO_GAME @ w[i][:, 2]
    out = [0.0, 0.0, 0.0]
    out += [*away(1), *away(2), *away(3), *away(5)]
    for c in (75, 99):
        out += [*away(c, turn(CLAVICLE[c])), 0, 0, 0, 1]          # the hand's turn is not known: the game keeps its own
    for chain in ((77, 79), (101, 103), (130, 132, 135), (137, 139, 142)):
        for i in chain:
            out += [*aim(i)]
    return out


def main(utoc, ucas, dump, work, target):
    os.makedirs(work, exist_ok=True)
    data = b""
    found = {}
    for asset in assets(utoc, ucas):
        for name in CLIPS:
            if f"supersonic_{name}".encode() in asset.lower():
                found[name] = asset
    for name in CLIPS:
        raw, dec = os.path.join(work, name + ".bin"), os.path.join(work, name + ".f32")
        with open(raw, "wb") as f:
            f.write(found[name])
        subprocess.run([dump, raw, dec, "2"], check=True, stdout=subprocess.DEVNULL)
        seconds = struct.unpack_from("<f", open(dec, "rb").read(), 8)[0]
        n = round(seconds * FPS)
        subprocess.run([dump, raw, dec, str(n + 1)], check=True, stdout=subprocess.DEVNULL)
        frames = np.frombuffer(open(dec, "rb").read(), "<f4", offset=12).reshape(n + 1, -1, 10)
        rows = [row(f) for f in frames[:n]]                       # the last frame is the first again
        data += struct.pack("<If", n, FPS) + np.array(rows, "<f4").tobytes()
        print(f"{name}: {n} frames")
    with open(target, "wb") as f:
        f.write(b"RFL1" + struct.pack("<2I", len(CLIPS), 65) + data)


if __name__ == "__main__":
    if len(sys.argv) != 6:
        raise SystemExit(__doc__)
    main(*sys.argv[1:])
