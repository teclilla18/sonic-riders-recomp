"""Blender script: a rigged .glb figure as the model an added character wears on its Running Shoes.

    blender -b -P tools/shoes_model_glb_blender.py -- <in.glb> <out character.glb> <tail degrees, e.g. -58> [<fur white 0-1>] [nohead] [head=<size>]

Hangs the tail down (bone "Tail" lies level in the reference pose), makes that the rest pose, pictures 512 px at most.
head=0.9: the head (bone "Head" and what hangs on it) at nine tenths of its size.
nohead: everything the bone "Head" and the bones under it carry is left out (the game draws the head itself).
Fur white: the see-through fur pictures (cuffs) are lifted that far towards white (0.75 = three quarters of the way).
Then tools/glb_display_colors.py (plain material colours) and tools/shoes_model_follow.py (the joint list). Local use
only: the model is its creator's and is not part of this repository."""
import bpy, sys, math
a = sys.argv[sys.argv.index("--") + 1:]
src, out, hang = a[0], a[1], float(a[2])
fur_white = float(a[3]) if len(a) > 3 else 0.0
no_head = "nohead" in a[4:]
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.gltf(filepath=src)
arm = next(o for o in bpy.data.objects if o.type == "ARMATURE")
meshes = [o for o in bpy.data.objects if o.type == "MESH"]
if no_head:
    head = {b.name for b in arm.data.bones if b.name == "Head" or any(p.name == "Head" for p in b.parent_recursive)}
    for o in list(meshes):
        names = {g.index: g.name for g in o.vertex_groups}
        # the neck stays: what the bone "Head" itself carries below a little above its joint
        hz = (arm.matrix_world @ arm.data.bones["Head"].head_local).z
        top = hz + 0.035 * max((arm.matrix_world @ b.head_local).z for b in arm.data.bones)
        def off(v):
            g = names[max(v.groups, key=lambda x: x.weight).group]
            return g in head and not (g == "Head" and (o.matrix_world @ v.co).z < top)
        gone = [v.index for v in o.data.vertices if v.groups and off(v)]
        if len(gone) == len(o.data.vertices):
            meshes.remove(o); bpy.data.objects.remove(o, do_unlink=True); continue
        if gone:
            import bmesh
            bm = bmesh.new(); bm.from_mesh(o.data); bm.verts.ensure_lookup_table()
            bmesh.ops.delete(bm, geom=[bm.verts[i] for i in gone], context="VERTS")
            bm.to_mesh(o.data); bm.free()
    meshes = [o for o in meshes if o.type == "MESH" and o.data.vertices]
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
head_size = next((float(x[5:]) for x in a[4:] if x.startswith("head=")), 1.0)
if head_size != 1.0:
    arm.pose.bones["Head"].scale = (head_size,) * 3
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
if fur_white:
    done = set()
    for mat in bpy.data.materials:
        if not mat.use_nodes:
            continue
        bsdf = next((n for n in mat.node_tree.nodes if n.type == "BSDF_PRINCIPLED"), None)
        if not bsdf or not bsdf.inputs["Alpha"].is_linked or not bsdf.inputs["Base Color"].is_linked:
            continue
        node = bsdf.inputs["Base Color"].links[0].from_node
        img = node.image if node.type == "TEX_IMAGE" else None
        if not img or img.name in done:
            continue
        done.add(img.name)
        px = list(img.pixels)
        for i in range(0, len(px), 4):
            for k in range(3):
                px[i + k] += (1.0 - px[i + k]) * fur_white
        img.pixels = px
        img.pack()
for img in bpy.data.images:
    if img.size[0] > 512 or img.size[1] > 512:
        img.scale(min(512, img.size[0]), min(512, img.size[1]))
bpy.ops.export_scene.gltf(filepath=out, export_format="GLB", export_animations=False, export_yup=True, export_skins=True)
