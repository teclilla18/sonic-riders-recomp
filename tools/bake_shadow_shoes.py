"""Bake supplied Blender actions for the native Shadow skate skeleton."""
import json
import argparse
import math
from pathlib import Path
import struct
import sys

import bpy
from mathutils import Matrix, Quaternion

sys.path.insert(0, str(Path(__file__).resolve().parent))
from blender_rrmot import load_skeleton

CLIPS = ("Idle", "Normal Dash", "Ground Boost", "Ground Boost Left", "Ground Boost Right",
         "Boost Brake", "Boost Brake Exit", "Normal Fall", "Aerial Boost",
         "SA2 Run", "SA2 Dash Left", "SA2 Dash Right", "Modern Dash")
# "Normal Dash" (clip 1) holds Anonymaus's SA2 dash when --sa2-dash is given; "Modern Dash" (clip 12) is always the
# user's own Shadow Generations-style skating from Animations/Normal Dash.blend (user, 2026-12-09).
SOURCE_FILE = {"Modern Dash": "Normal Dash"}
# Anonymaus's SA2-style skating clips (imported from PXD by the private importer), by clip name
SA2 = {"Normal Dash": "sa2_dash", "SA2 Run": "sa2_run", "SA2 Dash Left": "sa2_dash_l", "SA2 Dash Right": "sa2_dash_r"}
# Ground clips turned back to face the racing direction: their mean body yaw (hips and shoulders) is removed, so a
# directional clip leans and turns the head without pivoting the whole body sideways (user, 2026-12-09).
DUMP = ("Normal Dash", "SA2 Run", "Modern Dash", "Walk", "Run", "Dash")  # loops traced by --dump
# --profile sonic: Running Sonic (Sonic's Shoes). The .blend holds one armature per scene and every action, named
# "<clip> [<source id>]"; the source rig uses the same bone names as BONES. Clip order = the runtime's Sonic set.
SONIC_CLIPS = ("Idle", "Walk", "Run", "Dash", "Ground Boost", "Boost Left", "Boost Right", "Boost Brake Loop",
               "Aerial Boost", "Fall", "Jump Loop", "Landing")
SONIC_FORWARD = {"Walk", "Run", "Dash", "Ground Boost", "Boost Left", "Boost Right"}
SONIC_VERTICAL = {"Walk", "Run", "Dash", "Ground Boost"}
SIGNATURES = {"shadow": 3738174205, "sonic": 0x1D2D669A}
FACE_FORWARD = {"Normal Dash", "Ground Boost", "Ground Boost Left", "Ground Boost Right",
                "SA2 Run", "SA2 Dash Left", "SA2 Dash Right", "Modern Dash"}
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
    sonic = args.profile == "sonic"
    clips = SONIC_CLIPS if sonic else CLIPS
    forward = SONIC_FORWARD if sonic else FACE_FORWARD
    if signature != SIGNATURES[args.profile] or len(parents) != 71:
        raise ValueError("Unexpected native skeleton for this profile")
    scene = bpy.context.scene
    source = next(obj for obj in scene.objects if obj.type == "ARMATURE")
    source.animation_data_create()
    sa2 = None
    sa2_actions = {}
    if args.sa2_dash:
        with bpy.data.libraries.load(str(args.sa2_dash)) as (available, selected):
            selected.objects = [name for name in available.objects if name == "chr_shadow_skeleton"]
        sa2 = selected.objects[0]
        scene.collection.objects.link(sa2)
        if len(sa2.data.bones) != 183:
            raise ValueError("Expected the exact SA2 animation source skeleton")
        sa2_actions["Normal Dash"] = sa2.animation_data.action
        for name, arg in SA2.items():
            path = getattr(args, arg)
            if name == "Normal Dash" or not path:
                continue
            with bpy.data.libraries.load(str(path)) as (available, selected):
                if len(available.actions) != 1:
                    raise ValueError(f"{name}: expected a single animation")
                selected.actions = available.actions
            sa2_actions[name] = selected.actions[0]

    rest = [Matrix(matrix) for matrix in bind]
    local_rotation = [(rest[parent].inverted() @ matrix if parent >= 0 else matrix).to_quaternion()
                      for parent, matrix in zip(parents, rest)]
    rest_rotation = [matrix.to_quaternion() for matrix in rest]
    target = target_rig(scene, parents, rest)
    dump = {}
    boost_spine = 0.0
    stream = bytearray(struct.pack("<4sIII", b"RSK2", signature, len(BONES), len(clips)))
    stream.extend(sorted(BONES))
    for name in clips:
        if (args.clip and name != args.clip) or (not sonic and name in SA2 and name != "Normal Dash" and name not in sa2_actions):
            stream.extend(struct.pack("<If", 0, 0))
            continue
        actor = sa2 if name in sa2_actions else source
        if actor == sa2:
            action = sa2_actions[name]
        elif sonic:
            action = next((a for a in bpy.data.actions if a.name.startswith(name + " [")), None)
            if action is None:
                stream.extend(struct.pack("<If", 0, 0))
                print(f"{name}: no action in this file, left empty")
                continue
        else:
            with bpy.data.libraries.load(str(args.actions / (SOURCE_FILE.get(name, name) + ".blend"))) as (available, selected):
                if len(available.actions) != 1:
                    raise ValueError(f"{name}: expected a single animation")
                selected.actions = available.actions
            action = selected.actions[0]
        actor.animation_data.action = action
        actor.animation_data.action_slot = action.slots[0]
        basis = actor.matrix_world.to_quaternion()
        first, last = map(int, action.frame_range)
        stream.extend(struct.pack("<If", last - first + 1, args.fps))
        facing = Quaternion()
        if name in forward:
            yaws = []
            for frame in range(first, last + 1):
                scene.frame_set(frame)
                for left, right in (("Thigh_L", "Thigh_R"), ("UpperArm_L", "UpperArm_R")):
                    v = (actor.matrix_world @ actor.pose.bones[left].head) - (actor.matrix_world @ actor.pose.bones[right].head)
                    yaws.append(math.atan2(v.y, v.x))
            mean = math.atan2(sum(map(math.sin, yaws)), sum(map(math.cos, yaws)))
            if name == "Ground Boost":
                # The straight boost twists hips and shoulders opposite ways, so their mean faces forward while the
                # spine (hips to head) still points a little to one side: he looked off-centre to the right going
                # straight (user, 2026-12-10). The spine's own heading is taken out too, and the same amount from
                # the left / right boosts so they stay symmetric about it.
                spines = []
                for frame in range(first, last + 1):
                    scene.frame_set(frame)
                    v = (actor.matrix_world @ actor.pose.bones["Head"].head) - (actor.matrix_world @ actor.pose.bones["Hips"].head)
                    spines.append(math.atan2(v.y, v.x) + math.pi / 2)
                spine = math.atan2(sum(map(math.sin, spines)), sum(map(math.cos, spines)))
                boost_spine = math.atan2(math.sin(spine - mean), math.cos(spine - mean))
                print(f"{name}: spine heading {math.degrees(boost_spine):+.1f} degrees off the body's mean")
            if name.startswith("Ground Boost") or (sonic and name.startswith("Boost ")):
                mean += boost_spine
            facing = Quaternion((0, 0, 1), -mean)
            print(f"{name}: body yaw {math.degrees(mean):+.1f} degrees removed")
        output = bpy.data.actions.new("Riders - " + name)
        output.use_fake_user = True
        target.animation_data.action = output
        previous = {}
        heights = []
        traced = dump.setdefault(name, []) if name in DUMP else None
        for frame in range(first, last + 1):
            scene.frame_set(frame)
            if traced is not None:  # source joints for the comparison previews (x right, y up, z forward after AXES)
                row = {}
                for bone_name in set(BONES.values()):
                    point = AXES @ facing @ (actor.matrix_world @ actor.pose.bones[bone_name].head)
                    row[bone_name] = [round(v, 5) for v in point]
                traced.append(row)
            heights.append((actor.matrix_world @ actor.pose.bones["Hips"].head).z)
            world = []
            for i, parent in enumerate(parents):
                parent_rotation = world[parent] if parent >= 0 else Quaternion()
                rotation = local_rotation[i]
                if i in BONES:
                    source_bone = actor.pose.bones[BONES[i]]
                    delta = source_bone.matrix.to_quaternion() @ source_bone.bone.matrix_local.to_quaternion().inverted()
                    orientation = AXES @ basis
                    desired = AXES @ facing @ basis @ delta @ orientation.inverted() @ rest_rotation[i]
                    rotation = (parent_rotation.inverted() @ desired).normalized()
                    if i in previous:
                        rotation.make_compatible(previous[i])
                    previous[i] = rotation.copy()
                    stream.extend(struct.pack("<4f", rotation.x, rotation.y, rotation.z, rotation.w))
                    target_bone = target.pose.bones[f"Joint {i}"]
                    target_bone.rotation_quaternion = local_rotation[i].inverted() @ rotation
                    target_bone.keyframe_insert("rotation_quaternion", frame=frame - first, group=target_bone.name)
                world.append(parent_rotation @ rotation)
        if name in (SONIC_VERTICAL if sonic else ("Normal Dash", "SA2 Run", "Modern Dash")) and len(heights) > 1:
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
    if args.dump:
        args.dump.write_text(json.dumps(dump))
    target.animation_data.action = bpy.data.actions["Riders - " + (args.clip or ("Run" if sonic else "Normal Dash"))]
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
    for name in ("target", "out", "project"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--actions", type=Path, help="folder of one-action .blend files (profile shadow)")
    for name in ("sa2-dash", "sa2-run", "sa2-dash-l", "sa2-dash-r"):
        parser.add_argument("--" + name, type=Path)
    parser.add_argument("--dump", type=Path, help="write the source joints of the skating loops (comparison previews)")
    parser.add_argument("--clip", choices=CLIPS + SONIC_CLIPS)
    parser.add_argument("--profile", choices=("shadow", "sonic"), default="shadow")
    parser.add_argument("--fps", type=float, default=60)
    bake(parser.parse_args(sys.argv[sys.argv.index("--") + 1:]))
