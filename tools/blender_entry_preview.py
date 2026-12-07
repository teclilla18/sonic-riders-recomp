"""Export a local Blender-authored Shoes Player Entry preview.

Usage: blender -b framed.blend --python tools/blender_entry_preview.py -- \
       /path/to/unpacked/PS00 /path/to/private/output
       --corrections runtime/src/rr_entry_preview.h
"""
import argparse
import json
from pathlib import Path
import struct
import sys

import bpy
from bpy_extras.object_utils import world_to_camera_view
from mathutils import Matrix

sys.path.insert(0, str(Path(__file__).resolve().parent))
from blender_rrmot import load_skeleton


GAME_FROM_BLENDER = Matrix(((1, 0, 0, 0), (0, 0, 1, 0), (0, -1, 0, 0), (0, 0, 0, 1)))


def pack_matrix(matrix):
    return struct.pack("<12f", *(value for row in matrix[:3] for value in row))


def write_corrections(path, scene, rig, camera, bones, view, rig_world, camera_world, start, end):
    """Serialize the artist's pose/rest deltas. The game supplies each joint's bind."""
    basis = GAME_FROM_BLENDER
    basis_inverse = basis.inverted()
    inverse_rest = [bone.bone.matrix_local.inverted() @ basis_inverse for bone in bones]

    def row(matrix):
        values = [f"{value:.8g}" for line in matrix[:3] for value in line]
        floats = [v + ("f" if "." in v or "e" in v else ".0f") for v in values]
        return "{" + ",".join("{" + ",".join(floats[i:i + 4]) + "}" for i in range(0, 12, 4)) + "}"

    lines = [
        "/* Authored Shoes preview. Exported without game data by tools/blender_entry_preview.py. */",
        "static const Mtx shoes_preview_camera = " + row(view) + ";",
        "static const Mtx shoes_preview_delta[][ENTRY_NODES] = {",
    ]
    for frame in range(start, end + 1):
        scene.frame_set(frame)
        if rig.matrix_world != rig_world or camera.matrix_world != camera_world:
            raise ValueError("animating the presentation controller or preview camera is unsupported")
        evaluated = rig.evaluated_get(bpy.context.evaluated_depsgraph_get())
        lines.append("    {")
        for bone, inverse in zip(bones, inverse_rest):
            delta = basis @ evaluated.pose.bones[bone.name].matrix @ inverse
            lines.append("        " + row(delta) + ",")
        lines.append("    },")
    lines.append("};")
    path.write_text("\n".join(lines) + "\n", encoding="ascii")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("skeleton", type=Path, nargs="?")
    parser.add_argument("out", type=Path, nargs="?")
    parser.add_argument("--corrections", type=Path,
                        help="export only the authored animation and camera, without reading a disc")
    args = parser.parse_args(sys.argv[sys.argv.index("--") + 1:])
    if args.corrections:
        if args.skeleton or args.out:
            parser.error("--corrections takes no skeleton or private output directory")
    elif not args.skeleton or not args.out:
        parser.error("provide both an unpacked skeleton and a private output directory")
    scene = bpy.context.scene
    rig = bpy.data.objects["Sonic rig"]
    camera = scene.camera
    count = len(rig.pose.bones)
    start, end = scene.frame_start, scene.frame_end
    tick_count = end - start + 1
    if (count != 71 or not 2 <= tick_count <= 240
            or scene.render.fps / scene.render.fps_base != 60 or scene.use_preview_range):
        raise ValueError("expected the 71-joint PS00 rig and a full 60 Hz playback range")
    if camera.data.type != "ORTHO":
        raise ValueError("the Player Entry profile expects an orthographic camera")
    render = scene.render
    width = render.resolution_x * render.pixel_aspect_x
    height = render.resolution_y * render.pixel_aspect_y
    if abs(width / height - 185 / 188) > 1e-6:
        raise ValueError("camera aspect must match the Player Entry card")

    bones = [rig.pose.bones[f"Joint {node}"] for node in range(count)]
    basis = GAME_FROM_BLENDER
    basis_inverse = basis.inverted()
    corners = camera.data.view_frame(scene=scene)
    left, right = min(p.x for p in corners), max(p.x for p in corners)
    bottom, top = min(p.y for p in corners), max(p.y for p in corners)
    normalize = Matrix((
        (2 / (right - left), 0, 0, -(right + left) / (right - left)),
        (0, 2 / (top - bottom), 0, -(top + bottom) / (top - bottom)),
        (0, 0, 1, 0),
        (0, 0, 0, 1),
    ))
    scene.frame_set(start)
    camera_world, rig_world = camera.matrix_world.copy(), rig.matrix_world.copy()
    view = normalize @ camera_world.inverted() @ rig_world @ basis_inverse
    if args.corrections:
        write_corrections(args.corrections, scene, rig, camera, bones, view,
                          rig_world, camera_world, start, end)
        return

    signature, parents, native_binds = load_skeleton(args.skeleton.read_bytes())
    if len(parents) != count:
        raise ValueError("PS00 joint count does not match the author's rig")
    for node, parent in enumerate(parents):
        if bones[node].parent != (None if parent < 0 else bones[parent]):
            raise ValueError(f"PS00 hierarchy mismatch at Joint {node}")
    to_native_bind = [
        bone.bone.matrix_local.inverted() @ basis_inverse @ Matrix(native_bind)
        for bone, native_bind in zip(bones, native_binds)
    ]
    profile = b"RFP1" + pack_matrix(view)

    motion = bytearray(struct.pack("<4s4I", b"RMP1", signature, count, 60, tick_count))
    bounds = [1., 1., 0., 0.]
    meshes = [obj for obj in scene.objects if obj.type == "MESH" and not obj.hide_render]
    for frame in range(start, end + 1):
        scene.frame_set(frame)
        if rig.matrix_world != rig_world or camera.matrix_world != camera_world:
            raise ValueError("animating the presentation controller or preview camera is unsupported")
        graph = bpy.context.evaluated_depsgraph_get()
        evaluated = rig.evaluated_get(graph)
        for bone, bind in zip(bones, to_native_bind):
            motion += pack_matrix(basis @ evaluated.pose.bones[bone.name].matrix @ bind)
        for obj in meshes:
            model = obj.evaluated_get(graph)
            for vertex in model.data.vertices:
                x, y, _ = world_to_camera_view(scene, camera, model.matrix_world @ vertex.co)
                bounds = [min(bounds[0], x), min(bounds[1], y), max(bounds[2], x), max(bounds[3], y)]

    args.out.mkdir(parents=True, exist_ok=True)
    (args.out / "sonic-shoes-preview.rrmot").write_bytes(motion)
    (args.out / "sonic-shoes-preview.rrprofile").write_bytes(profile)
    print(json.dumps({
        "signature": f"{signature:08x}",
        "frames": [start, end],
        "camera_matrix": [list(row) for row in camera_world],
        "presentation_matrix": [list(row) for row in rig.parent.matrix_world],
        "orthographic_scale": camera.data.ortho_scale,
        "normalized_mesh_bounds": bounds,
    }))


if __name__ == "__main__":
    main()
