"""Convert one evaluated Blender frame into a compiled rrmot pose.

Inputs are the private Blender inspection JSON and an unpacked native racer pack.
Only authored corrections, the visual root offset and a skeleton hash are emitted.
"""

import argparse
import json
import math
from pathlib import Path
import struct


IDENTITY = [[float(i == j) for j in range(4)] for i in range(4)]
AXES = [[1, 0, 0, 0], [0, 0, 1, 0], [0, -1, 0, 0], [0, 0, 0, 1]]


def multiply(a, b):
    return [[sum(x * y for x, y in zip(row, col)) for col in zip(*b)] for row in a]


def inverse(matrix):
    work = [list(row) + IDENTITY[i] for i, row in enumerate(matrix)]
    for i in range(4):
        pivot = max(range(i, 4), key=lambda j: abs(work[j][i]))
        work[i], work[pivot] = work[pivot], work[i]
        divisor = work[i][i]
        if abs(divisor) < 1e-10:
            raise ValueError("singular transform")
        work[i] = [value / divisor for value in work[i]]
        for j in range(4):
            if j != i:
                factor = work[j][i]
                work[j] = [a - factor * b for a, b in zip(work[j], work[i])]
    return [row[4:] for row in work]


def error(a, b):
    return max(abs(x - y) for row, ref in zip(a, b) for x, y in zip(row, ref))


def load_skeleton(data):
    word = lambda at: struct.unpack_from(">I", data, at)[0]
    header = next((i for i in range(0, len(data) - 8, 16)
                   if data[i:i + 4] == b"NGIF"), None)
    if header is None:
        raise ValueError("no NGIF header in unpacked racer pack")
    base = header + 8 + struct.unpack_from("<I", data, header + 4)[0]
    chunk = base
    while data[chunk:chunk + 4] != b"NGOB":
        if chunk + 12 > len(data) or data[chunk:chunk + 4] == b"NEND":
            raise ValueError("no NGOB object in unpacked racer pack")
        chunk += 8 + struct.unpack_from("<I", data, chunk + 4)[0]
    obj = base + word(chunk + 8)
    count, nodes = word(obj + 40), base + word(obj + 48)
    if not 0 < count <= 160 or nodes + count * 128 > len(data):
        raise ValueError("invalid node table")

    parents = []
    binds = []
    signature = (2166136261 ^ count) * 16777619 & 0xFFFFFFFF
    for i in range(count):
        node = nodes + i * 128
        parent = struct.unpack_from(">h", data, node + 6)[0]
        if not -1 <= parent < i:
            raise ValueError(f"invalid native parent at node {i}")
        parents.append(parent)
        # Hash native parent, flags and inverse-bind words. Ignore signed zero.
        for value in (parent & 0xFFFF, word(node), *struct.unpack_from(">12I", data, node + 48)):
            if value == 0x80000000:
                value = 0
            signature = (signature ^ value) * 16777619 & 0xFFFFFFFF
        matrix = [list(struct.unpack_from(">4f", data, node + 48 + row * 16))
                  for row in range(3)] + [IDENTITY[3]]
        binds.append(inverse(matrix))
    return signature, parents, binds


def convert(reference, skeleton):
    signature, parents, binds = skeleton
    bones = reference["bones"]
    if set(bones) != {f"Joint {i}" for i in range(len(parents))}:
        raise ValueError("Blender joint IDs do not match the native skeleton")
    axis_inverse = inverse(AXES)
    object_matrix = reference["rig"]["matrix_world"]
    offset = [sum(AXES[i][j] * object_matrix[j][3] for j in range(3)) for i in range(3)]
    if not all(math.isfinite(v) for row in object_matrix for v in row) or any(
        abs(object_matrix[i][j] - IDENTITY[i][j]) > 1e-6
        for i in range(4) for j in range(4) if i == 3 or j < 3
    ):
        raise ValueError("visual root channel supports translation only")
    corrections = {}
    cumulative = []
    for i, parent in enumerate(parents):
        bone = bones[f"Joint {i}"]
        if bone["parent"] != (None if parent < 0 else f"Joint {parent}"):
            raise ValueError(f"hierarchy mismatch at native node {i}")
        rest = bone["rest_matrix_armature"]
        basis = bone["matrix_basis"]
        if not all(math.isfinite(v) for m in (rest, basis) for row in m for v in row):
            raise ValueError(f"nonfinite input at native node {i}")
        game_rest = multiply(AXES, rest)
        if math.dist([row[3] for row in game_rest[:3]], [row[3] for row in binds[i][:3]]) > 1e-5:
            raise ValueError(f"rest position mismatch at native node {i}")

        # Conjugate only the author's local change. Native bind axes remain in the game.
        correction = multiply(multiply(game_rest, basis), inverse(game_rest))
        if error(basis, IDENTITY) > 1e-6:
            corrections[i] = correction
        parent_deform = IDENTITY if parent < 0 else cumulative[parent]
        cumulative.append(multiply(parent_deform, corrections.get(i, IDENTITY)))
        authored = multiply(multiply(AXES, bone["pose_matrix_armature"]), inverse(rest))
        expected = multiply(authored, axis_inverse)
        if error(expected, cumulative[i]) > 1e-5:
            raise ValueError(f"unsupported inheritance or constraints at native node {i}")
        if i in corrections:
            local = multiply(correction, binds[i])
            if parent >= 0:
                local = multiply(inverse(binds[parent]), local)
            columns = [list(col[:3]) for col in zip(*local)][:3]
            lengths = [math.hypot(*column) for column in columns]
            a, b, c = columns
            cross = (b[1] * c[2] - b[2] * c[1], b[2] * c[0] - b[0] * c[2],
                     b[0] * c[1] - b[1] * c[0])
            if min(lengths) <= 1e-6 or sum(x * y for x, y in zip(a, cross)) <= 0 or any(
                abs(sum(x * y for x, y in zip(columns[a], columns[b]))) > 1e-5 * lengths[a] * lengths[b]
                for a, b in ((0, 1), (0, 2), (1, 2))
            ):
                raise ValueError(f"native TRS cannot represent scale/shear at node {i}")
    return signature, len(parents), offset, corrections


def emit(result):
    signature, count, offset, corrections = result

    def floats(values):
        return ", ".join(f"{value:.9e}f" for value in values)

    text = [
        "/* Generated by tools/blender_rrmot.py from an authored Blender pose. */",
        f"#define SONIC_START_SIGNATURE 0x{signature:08X}u",
        f"#define SONIC_START_NODE_COUNT {count}",
        f"static const float sonic_start_root[3] = {{{floats(offset)}}};",
        "static const RrMotTrack sonic_start_tracks[] = {",
    ]
    for joint, correction in corrections.items():
        rows = ", ".join("{" + floats(row) + "}" for row in correction[:3])
        text.append(f"    {{{joint}, {{{rows}}}}},")
    return "\n".join([*text, "};", ""])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("inspection", type=Path)
    parser.add_argument("reference", help="file name in inspection JSON")
    parser.add_argument("unpacked_racer", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    reference = json.loads(args.inspection.read_text(encoding="utf-8"))["files"][args.reference]
    result = convert(reference, load_skeleton(args.unpacked_racer.read_bytes()))
    args.output.write_text(emit(result), encoding="utf-8", newline="\n")
    print(f"Matched {result[1]} native nodes, converted {len(result[3])} authored tracks.")


if __name__ == "__main__":
    main()
