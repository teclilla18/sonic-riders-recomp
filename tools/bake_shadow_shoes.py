"""Bake supplied Blender actions for the native Shadow skate skeleton."""
import argparse
from pathlib import Path
import struct
import sys

import bpy
from mathutils import Matrix, Quaternion

sys.path.insert(0, str(Path(__file__).resolve().parent))
from blender_rrmot import load_skeleton

CLIPS = ("Idle", "Normal Dash", "Ground Boost", "Ground Boost Left", "Ground Boost Right",
         "Boost Brake", "Boost Brake Exit", "Normal Fall", "Aerial Boost")
BONES = {4: "Hips", 6: "Spine", 7: "Spine1", 8: "Neck", 9: "Head"}
for arm, leg, side in ((30, 60, "_L"), (40, 65, "_R")):
    for start, names in ((arm, ("Shoulder", "UpperArm", "ForeArm", "Hand")),
                         (leg, ("Thigh", "Calf", "Foot", "Toe"))):
        BONES.update({start + offset: name + side for offset, name in enumerate(names)})
AXES = Matrix(((1, 0, 0), (0, 0, 1), (0, -1, 0))).to_quaternion()


def target_rig(scene, parents, rest):
    armature = bpy.data.armatures.new("Native Shadow skate skeleton")
    target = bpy.data.objects.new("Riders skate preview", armature)
    scene.collection.objects.link(target)
    bpy.ops.object.select_all(action="DESELECT")
    bpy.context.view_layer.objects.active = target
    target.select_set(True)
    bpy.ops.object.mode_set(mode="EDIT")
    basis = AXES.inverted().to_matrix().to_4x4()
    for i, parent in enumerate(parents):
        bone = armature.edit_bones.new(f"Joint {i}")
        bone.head, bone.tail = (0, 0, 0), (0, 0.06, 0)
        bone.matrix = basis @ rest[i]
        if parent >= 0:
            bone.parent = armature.edit_bones[f"Joint {parent}"]
    bpy.ops.object.mode_set(mode="OBJECT")
    target.show_in_front = True
    target.animation_data_create()
    return target


def bake(args):
    signature, parents, bind = load_skeleton(args.target.read_bytes())
    if signature != 3738174205 or len(parents) != 71:
        raise ValueError("Unexpected native Shadow skate skeleton")
    scene = bpy.context.scene
    source = next(obj for obj in scene.objects if obj.type == "ARMATURE")
    source.animation_data_create()
    sa2 = None
    if args.sa2_dash:
        with bpy.data.libraries.load(str(args.sa2_dash)) as (available, selected):
            selected.objects = [name for name in available.objects if name == "chr_shadow_skeleton"]
        sa2 = selected.objects[0]
        scene.collection.objects.link(sa2)
        if len(sa2.data.bones) != 183:
            raise ValueError("Expected the exact SA2 animation source skeleton")

    rest = [Matrix(matrix) for matrix in bind]
    local_rotation = [(rest[parent].inverted() @ matrix if parent >= 0 else matrix).to_quaternion()
                      for parent, matrix in zip(parents, rest)]
    rest_rotation = [matrix.to_quaternion() for matrix in rest]
    target = target_rig(scene, parents, rest)
    stream = bytearray(struct.pack("<4sIII", b"RSK2", signature, len(BONES), len(CLIPS)))
    stream.extend(sorted(BONES))
    for name in CLIPS:
        if args.clip and name != args.clip:
            stream.extend(struct.pack("<If", 0, 0))
            continue
        actor = sa2 if sa2 and name == "Normal Dash" else source
        if actor == sa2:
            action = sa2.animation_data.action
        else:
            with bpy.data.libraries.load(str(args.actions / (name + ".blend"))) as (available, selected):
                if len(available.actions) != 1:
                    raise ValueError(f"{name}: expected a single animation")
                selected.actions = available.actions
            action = selected.actions[0]
        actor.animation_data.action = action
        actor.animation_data.action_slot = action.slots[0]
        basis = actor.matrix_world.to_quaternion()
        first, last = map(int, action.frame_range)
        stream.extend(struct.pack("<If", last - first + 1, args.fps))
        output = bpy.data.actions.new("Riders - " + name)
        output.use_fake_user = True
        target.animation_data.action = output
        previous = {}
        heights = []
        for frame in range(first, last + 1):
            scene.frame_set(frame)
            heights.append((actor.matrix_world @ actor.pose.bones["Hips"].head).z)
            world = []
            for i, parent in enumerate(parents):
                parent_rotation = world[parent] if parent >= 0 else Quaternion()
                rotation = local_rotation[i]
                if i in BONES:
                    source_bone = actor.pose.bones[BONES[i]]
                    delta = source_bone.matrix.to_quaternion() @ source_bone.bone.matrix_local.to_quaternion().inverted()
                    orientation = AXES @ basis
                    desired = orientation @ delta @ orientation.inverted() @ rest_rotation[i]
                    rotation = (parent_rotation.inverted() @ desired).normalized()
                    if i in previous:
                        rotation.make_compatible(previous[i])
                    previous[i] = rotation.copy()
                    stream.extend(struct.pack("<4f", rotation.x, rotation.y, rotation.z, rotation.w))
                    target_bone = target.pose.bones[f"Joint {i}"]
                    target_bone.rotation_quaternion = local_rotation[i].inverted() @ rotation
                    target_bone.keyframe_insert("rotation_quaternion", frame=frame - first, group=target_bone.name)
                world.append(parent_rotation @ rotation)
        if name == "Normal Dash" and len(heights) > 1:
            # Preserve periodic vertical motion; remove any vertical offset between the seam samples.
            span = len(heights) - 1
            drift = heights[-1] - heights[0]
            body = [(h - drift * i / span) for i, h in enumerate(heights)]
            center = sum(body[:-1]) / span
            offsets = [1.18 * (h - center) for h in body]
        else:
            offsets = [0.0] * len(heights)
        stream.extend(struct.pack(f"<{len(offsets)}f", *offsets))
        print(f"Baked {name} at {args.fps:g} fps, {last - first + 1} samples")
    args.out.write_bytes(stream)
    target.animation_data.action = bpy.data.actions["Riders - " + (args.clip or "Normal Dash")]
    source.animation_data.action = None
    for obj in scene.objects:
        if obj != target:
            obj.hide_set(True)
    scene.frame_start = 0
    scene.frame_end = int(target.animation_data.action.frame_range[1])
    scene.render.fps = round(args.fps)
    scene.frame_set(0)
    bpy.ops.wm.save_as_mainfile(filepath=str(args.project))


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    for name in ("actions", "target", "out", "project"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--sa2-dash", type=Path)
    parser.add_argument("--clip", choices=CLIPS)
    parser.add_argument("--fps", type=float, default=60)
    bake(parser.parse_args(sys.argv[sys.argv.index("--") + 1:]))
