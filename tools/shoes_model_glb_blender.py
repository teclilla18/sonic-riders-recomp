"""Blender script: a rigged .glb figure as the model an added character wears on its Running Shoes.

    blender -b -P tools/shoes_model_glb_blender.py -- <in.glb> <out character.glb> <tail degrees, e.g. -58>

Hangs the tail down (bone "Tail" lies level in the reference pose), makes that the rest pose, pictures 512 px at most.
Then tools/glb_display_colors.py (plain material colours) and tools/shoes_model_follow.py (the joint list). Local use
only: the model is its creator's and is not part of this repository."""
import bpy, sys, math
a = sys.argv[sys.argv.index("--") + 1:]
src, out, hang = a[0], a[1], float(a[2])
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.gltf(filepath=src)
arm = next(o for o in bpy.data.objects if o.type == "ARMATURE")
meshes = [o for o in bpy.data.objects if o.type == "MESH"]
bpy.context.view_layer.objects.active = arm
bpy.ops.object.mode_set(mode="POSE")
pb = arm.pose.bones.get("Tail")
if pb and hang:
    pb.rotation_mode = "XYZ"
    import mathutils
    # turn about the world's left-right axis (X), whatever the bone's own axes are
    rest = arm.matrix_world @ pb.bone.matrix_local
    turn = mathutils.Matrix.Rotation(math.radians(hang), 4, "X")
    pb.matrix = arm.matrix_world.inverted() @ (mathutils.Matrix.Translation(rest.translation) @ turn @ mathutils.Matrix.Translation(-rest.translation) @ rest)
bpy.ops.object.mode_set(mode="OBJECT")
for o in meshes:   # the posed shape becomes the mesh, then the pose becomes the rest pose
    bpy.context.view_layer.objects.active = o
    for m in [m for m in o.modifiers if m.type == "ARMATURE"]:
        bpy.ops.object.modifier_apply(modifier=m.name)
    m = o.modifiers.new("Armature", "ARMATURE"); m.object = arm
bpy.context.view_layer.objects.active = arm
bpy.ops.object.mode_set(mode="POSE")
bpy.ops.pose.armature_apply(selected=False)
bpy.ops.object.mode_set(mode="OBJECT")
for img in bpy.data.images:
    if img.size[0] > 512 or img.size[1] > 512:
        img.scale(min(512, img.size[0]), min(512, img.size[1]))
bpy.ops.export_scene.gltf(filepath=out, export_format="GLB", export_animations=False, export_yup=True, export_skins=True)
