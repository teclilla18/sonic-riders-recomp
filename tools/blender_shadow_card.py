"""Export a Blender-authored Player Entry stance for Super Shadow (local file, never shipped).

Usage: blender -b pose.blend --python tools/blender_shadow_card.py -- <output folder>

The pose is stored independently of the model it was authored on: for every joint, its rotation away from the rest
pose (world space, game axes) and any extra movement the pose adds to the joint's position. The game applies those
to the model it actually draws on the card (Shadow's skates model), keeping that model's own bone lengths, and keeps
its own card placement (the same size and framing as with his other gears). Bone transforms are read exactly as
authored; nothing is approximated.

Hand shapes: the visible (eye icon on) hand_L_pose_N / hand_R_pose_N objects pick the shape joint shown on each hand.

File super-shadow-card.rrpose (little endian): "RSC1", count, left hand joint, right hand joint (-1 = game's),
then per joint: rotation quaternion x y z w, extra translation x y z.
"""
import struct
import sys
from pathlib import Path

import bpy
from mathutils import Matrix, Quaternion, Vector

GAME_FROM_BLENDER = Matrix(((1, 0, 0), (0, 0, 1), (0, -1, 0)))


def main():
    out = Path(sys.argv[sys.argv.index("--") + 1])
    rig = bpy.data.objects["Shadow rig"]
    graph = bpy.context.evaluated_depsgraph_get()
    evaluated = rig.evaluated_get(graph)
    count = len(rig.pose.bones)
    bones = [rig.pose.bones[f"Joint {i}"] for i in range(count)]
    index = {bone.name: i for i, bone in enumerate(bones)}
    parents = [index[b.parent.name] if b.parent else -1 for b in bones]

    basis = GAME_FROM_BLENDER
    basis_q = basis.to_quaternion()
    world = rig.matrix_world
    rotations, rest_pos, pose_pos = [], [], []
    for i, bone in enumerate(bones):
        rest = world @ bone.bone.matrix_local
        pose = world @ evaluated.pose.bones[bone.name].matrix
        rest_pos.append(basis @ rest.to_translation())
        pose_pos.append(basis @ pose.to_translation())
        loc, rot, scale = pose.decompose()
        if min(abs(s) for s in scale) < 1e-6:  # a hidden joint (scale 0): it turns with its parent
            rotations.append(rotations[parents[i]] if parents[i] >= 0 else Quaternion())
            continue
        delta = rot @ rest.to_quaternion().inverted()
        rotations.append((basis_q @ delta @ basis_q.inverted()).normalized())

    extras = []
    for i in range(count):
        p = parents[i]
        if p < 0:
            expected = rest_pos[i]
        else:
            expected = pose_pos[p] + rotations[p] @ (rest_pos[i] - rest_pos[p])
        extras.append(pose_pos[i] - expected)

    hands = {"L": -1, "R": -1}
    for obj in bpy.context.view_layer.objects:
        name = obj.name
        if obj.type == "MESH" and name.startswith(("hand_L_pose_", "hand_R_pose_")) and not obj.hide_get():
            side = name[5]
            if hands[side] >= 0:
                raise ValueError(f"more than one visible {side} hand shape")
            hands[side] = index[obj.parent_bone]

    data = bytearray(struct.pack("<4s3i", b"RSC1", count, hands["L"], hands["R"]))
    for q, e in zip(rotations, extras):
        data += struct.pack("<7f", q.x, q.y, q.z, q.w, e.x, e.y, e.z)
    out.mkdir(parents=True, exist_ok=True)
    (out / "super-shadow-card.rrpose").write_bytes(data)
    moved = [i for i, e in enumerate(extras) if e.length > 1e-4]
    turned = [i for i, q in enumerate(rotations) if abs(q.w) < 0.9999]
    print(f"RSC1 written: {count} joints, hands L {hands['L']} R {hands['R']}, moved {moved}, turned {len(turned)}")


main()
