"""Blender script: an animated creature (.fbx with one flying loop) as the figure an added character becomes while it
flies (character.ini flight_model).

    blender -b -P tools/flight_model_blender.py -- <in.fbx> <textures folder> <out character.glb> <size> <turn degrees>

Gives every material its picture from the folder (the file whose name holds the material's name tail and "_D": colour
with see-through edges), names the loop "fly", sizes and turns the figure (ours face +Z with Y up; the turn is about
the up axis) and writes a .glb with the animation. Local use only: the model is its creator's and is not part of
this repository."""
import bpy, sys, os, math
a = sys.argv[sys.argv.index("--") + 1:]
src, tex_dir, out, size, turn = a[0], a[1], a[2], float(a[3]), float(a[4])
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.fbx(filepath=src)
pics = os.listdir(tex_dir)
for mat in bpy.data.materials:
    tail = mat.name.split("_")[-1].lower()   # "...01a"
    f = next((p for p in pics if tail in p.lower() and "_d" in p.lower()), None)
    if not f:
        continue
    mat.use_nodes = True
    nt = mat.node_tree
    bsdf = next(n for n in nt.nodes if n.type == "BSDF_PRINCIPLED")
    img = bpy.data.images.load(os.path.join(tex_dir, f))
    if max(img.size) > 512:
        img.scale(512, 512)
    tex = nt.nodes.new("ShaderNodeTexImage")
    tex.image = img
    for inp in ("Base Color", "Alpha"):
        for l in list(bsdf.inputs[inp].links):
            nt.links.remove(l)
    nt.links.new(tex.outputs["Color"], bsdf.inputs["Base Color"])
    nt.links.new(tex.outputs["Alpha"], bsdf.inputs["Alpha"])
    mat.blend_method = "CLIP" if hasattr(mat, "blend_method") else mat.blend_method
for ac in bpy.data.actions:
    ac.name = "fly"
root = bpy.data.objects.new("figure", None)
bpy.context.scene.collection.objects.link(root)
for o in list(bpy.data.objects):
    if o is not root and o.parent is None:
        o.parent = root
root.scale = (size, size, size)
root.rotation_euler = (0, 0, math.radians(turn))
bpy.ops.export_scene.gltf(filepath=out, export_format="GLB", export_animations=True, export_yup=True, export_skins=True,
                          export_force_sampling=True, export_frame_range=False)
