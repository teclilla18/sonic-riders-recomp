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
KEEP = {"Blaze", "Hair", "gloves", "o_regular", "shoes", "Tail", "Torso", "ankle_bracelet"}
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
# size: the armature and everything on it
bpy.context.view_layer.objects.active = arm
arm.scale = (scale, scale, scale)
def select(names):
    for o in bpy.data.objects:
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
