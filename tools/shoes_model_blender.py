"""Blender script: a character model made for another program (a .blend with an armature of bip_* bones, as J.C. Thornton's
Blaze) as the model an added character wears on its Running Shoes, and its footwear as the card picture's model.

    blender -b <file.blend> -P tools/shoes_model_blender.py -- <textures folder> <out character.glb> <out shoes.glb> <scale>

Keeps the listed objects, makes mirrored halves real, keeps one level of smoothing, drops outline hulls and face
shapes, gives every material its picture by name (512 px), hangs the tail down, sizes the figure (0.0335 puts the
pelvis of that Blaze at a racer's height). Then tools/shoes_model_follow.py writes the joint list. Local use only: the
model itself is the creator's and is not part of this repository."""
import bpy, sys, os
argv = sys.argv[sys.argv.index("--") + 1:]
tex_dir, out_body, out_shoes, scale = argv[0], argv[1], argv[2], float(argv[3])
head_glb = argv[4] if len(argv) > 4 else None   # a racer-sized character.glb whose head and tail are worn instead
KEEP = {"Blaze", "Hair", "gloves", "o_regular", "shoes", "Tail", "Torso", "ankle_bracelet"}
if head_glb:
    KEEP -= {"Blaze", "Hair", "Tail"}
arm = bpy.data.objects["Armature2.002"]
for o in list(bpy.data.objects):
    if o is arm or (o.type == "MESH" and o.name in KEEP):
        continue
    bpy.data.objects.remove(o, do_unlink=True)
# textures: by the material's name
def image_for(name):
    n = name.lower()
    f = "outfit.png" if n.startswith("outfit") else "eye.jpg" if n.startswith("eye") else "mouth.png" if n.startswith("mouth") else "body.png" if n.startswith("body") else None
    if not f:
        return None
    img = bpy.data.images.load(os.path.join(tex_dir, f), check_existing=True)
    if max(img.size) > 512:   # plain colours: a small picture is enough (and the card drawing takes 1024 at most)
        img.scale(512, 512)
    return img
for o in bpy.data.objects:
    if o.type != "MESH":
        continue
    o.hide_set(False); o.hide_viewport = False; o.hide_render = False
    me = o.data
    # the black outline hull is not wanted: its faces go
    drop = [i for i, s in enumerate(o.material_slots) if s.material and "outline" in s.material.name.lower()]
    if drop:
        import bmesh
        bm = bmesh.new(); bm.from_mesh(me)
        bmesh.ops.delete(bm, geom=[f for f in bm.faces if f.material_index in drop], context="FACES")
        bm.to_mesh(me); bm.free()
    for s in o.material_slots:
        m = s.material
        if not m or "outline" in m.name.lower():
            continue
        img = image_for(m.name)
        m.use_nodes = True
        nt = m.node_tree
        nt.nodes.clear()
        out = nt.nodes.new("ShaderNodeOutputMaterial")
        bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
        nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])
        if img:
            t = nt.nodes.new("ShaderNodeTexImage"); t.image = img
            nt.links.new(t.outputs["Color"], bsdf.inputs["Base Color"])
        print("material", o.name, m.name, "->", img.name if img else None)
    # clothes a little looser and the body under them a little slimmer, so the body does not show through
    grow = {"o_regular": 0.14, "Torso": -0.10, "gloves": 0.04}.get(o.name, 0.0)
    if grow:
        for v in me.vertices:
            v.co = v.co + v.normal * grow
    # mirrored halves become real, one level of smoothing is kept; face shapes (shape keys) are not used
    if me.shape_keys:
        o.shape_key_clear()
    for md in list(o.modifiers):
        if md.type == "SUBSURF":
            md.levels = 1
        if md.type in ("MIRROR", "SUBSURF"):
            with bpy.context.temp_override(object=o, active_object=o, selected_objects=[o]):
                bpy.ops.object.modifier_apply(modifier=md.name)
        elif md.type != "ARMATURE":
            o.modifiers.remove(md)
    if o.name == "Tail":  # it lies straight back in the rest pose and has no joints to follow here: hung down behind her
        import math
        c, sn = math.cos(math.radians(-58)), math.sin(math.radians(-58))
        py, pz = 0.62, 17.27
        for v in o.data.vertices:
            y, z = v.co.y - py, v.co.z - pz
            v.co.y, v.co.z = py + c * y - sn * z, pz + sn * y + c * z
print("kept", sorted(o.name for o in bpy.data.objects))
if head_glb:
    # The head and the tail of another model of the same character (its joints "Joint 7".."Joint 26" are the head, ears
    # and hair; "Joint 54".."Joint 62" the tail), already at a racer's size: put on this armature's head and pelvis.
    import bmesh
    from mathutils import Matrix
    before = set(bpy.data.objects)
    bpy.ops.import_scene.gltf(filepath=head_glb)
    new = [o for o in bpy.data.objects if o not in before]
    zarm = next(o for o in new if o.type == "ARMATURE")
    src = max((o for o in new if o.type == "MESH"), key=lambda o: len(o.data.vertices))
    parts = (("bip_head", "Joint 7", set(range(7, 27))), ("bip_pelvis", "Joint 3", set(range(54, 63))))
    M = src.matrix_world.copy()
    owner = {}
    for v in src.data.vertices:
        if v.groups:
            name = src.vertex_groups[max(v.groups, key=lambda g: g.weight).group].name
            try:
                owner[v.index] = int(name.split()[-1])
            except ValueError:
                pass
    made = []
    for bone, joint, joints in parts:
        o = src.copy(); o.data = src.data.copy()
        bpy.context.scene.collection.objects.link(o)
        bm = bmesh.new(); bm.from_mesh(o.data)
        bm.verts.ensure_lookup_table()
        bmesh.ops.delete(bm, geom=[v for v in bm.verts if owner.get(v.index, -1) not in joints], context="VERTS")
        bm.to_mesh(o.data); bm.free()
        at = zarm.matrix_world @ zarm.data.bones[joint].head_local
        to = arm.data.bones[bone].head_local
        for v in o.data.vertices:
            w = M @ v.co
            v.co = (w - at) / scale + to
        o.parent = arm
        o.matrix_parent_inverse = Matrix.Identity(4)
        o.matrix_basis = Matrix.Identity(4)
        o.vertex_groups.clear()
        o.vertex_groups.new(name=bone).add(list(range(len(o.data.vertices))), 1.0, "REPLACE")
        for md in list(o.modifiers):
            o.modifiers.remove(md)
        o.modifiers.new("Armature", "ARMATURE").object = arm
        o.name = "worn_" + bone
        made.append(o)
        print("worn part", bone, len(o.data.vertices), "vertices")
    for o in new:
        if o not in made:
            bpy.data.objects.remove(o, do_unlink=True)
    # one colour family: the worn head's fur is brought to the clothing's purple, a little lighter (fur over coat)
    import numpy as np
    def purple(img):
        a = np.array(img.pixels[:], dtype=np.float32).reshape(-1, 4)[:, :3]
        mx, mn = a.max(1), a.min(1)
        pick = (mx - mn > 0.12) & (a[:, 2] > a[:, 1]) & (a[:, 0] > a[:, 1]) & (a[:, 2] >= a[:, 0] * 0.8)
        return a[pick].mean(0) if pick.sum() > 50 else None
    coat = next((purple(i) for i in bpy.data.images if i.name.startswith("outfit") and i.size[0]), None)
    worn = {sl.material for o in made for sl in o.material_slots if sl.material}
    for m in worn:
        for n in (m.node_tree.nodes if m.node_tree else []):
            if n.type == "TEX_IMAGE" and n.image and n.image.size[0]:
                fur = purple(n.image)
                if coat is None or fur is None:
                    continue
                gain = np.clip(coat * 1.18 / np.maximum(fur, 1e-3), 0.7, 2.2)
                px = np.array(n.image.pixels[:], dtype=np.float32).reshape(-1, 4)
                px[:, :3] = np.clip(px[:, :3] * gain, 0.0, 1.0)
                n.image.pixels[:] = px.reshape(-1)
                n.image.update()
                n.image.pack()
                print("fur colour", n.image.name, [round(float(x), 2) for x in fur], "->", [round(float(x), 2) for x in np.clip(fur * gain, 0, 1)])
# size: the armature and everything on it
bpy.context.view_layer.objects.active = arm
arm.scale = (scale, scale, scale)
def select(names):
    for o in list(bpy.data.objects):
        try:
            o.select_set(names is None or o.name in names)
        except RuntimeError:
            # not in the view layer: link it to the scene first
            bpy.context.scene.collection.objects.link(o)
            o.select_set(names is None or o.name in names)
kw = dict(export_format="GLB", export_yup=True, export_apply=False, export_animations=False, export_morph=False, export_skins=True,
          use_selection=True, export_image_format="AUTO")
select(None)
bpy.ops.export_scene.gltf(filepath=out_body, **kw)
select({"shoes", "ankle_bracelet"})
bpy.ops.export_scene.gltf(filepath=out_shoes, **dict(kw, export_skins=False))
print("EXPORTED")
