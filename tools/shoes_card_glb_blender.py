"""Blender script: the footwear of a rigged .glb figure as a model of its own, for the Running Shoes' gear card.

    blender -b -P tools/shoes_card_glb_blender.py -- <in.glb> <out shoes.glb> [<fur material>,<fur material>...]

Keeps what the foot, toe and sock bones carry (bone names starting Foot, Toe, Socks), without the skeleton. The card
drawing takes pictures only and does not cut them out: a plain material colour becomes a small picture of that colour,
and see-through fur pictures are laid over near-white. Of the fur's shell materials only the named ones are kept (all
of them when none is named). Local use only: the model is its creator's and is not part of this repository."""
import bpy, sys
a = sys.argv[sys.argv.index("--") + 1:]
src, out = a[0], a[1]
fur_keep = set(a[2].split(",")) if len(a) > 2 else None
KEEP = ("Foot", "Toe", "Socks")
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.gltf(filepath=src)
def fur(mat):   # a see-through material: its alpha comes from a picture
    if not mat or not mat.use_nodes:
        return False
    bsdf = next((n for n in mat.node_tree.nodes if n.type == "BSDF_PRINCIPLED"), None)
    return bool(bsdf and bsdf.inputs["Alpha"].is_linked)


for o in [o for o in bpy.data.objects if o.type == "MESH"]:
    names = {g.index: g.name for g in o.vertex_groups}
    me = o.data
    keep_v = set()
    for v in me.vertices:
        if v.groups:
            g = max(v.groups, key=lambda x: x.weight)
            if names[g.group].startswith(KEEP):
                keep_v.add(v.index)
    see_through = any(fur(s.material) for s in o.material_slots)
    if not keep_v or (see_through and fur_keep is not None and not any(s.material and s.material.name in fur_keep for s in o.material_slots)):
        bpy.data.objects.remove(o, do_unlink=True)
        continue
    bpy.context.view_layer.objects.active = o
    for m in list(o.modifiers):
        o.modifiers.remove(m)
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_all(action="DESELECT")
    bpy.ops.object.mode_set(mode="OBJECT")
    for v in me.vertices:
        v.select = v.index not in keep_v
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.delete(type="VERT")
    bpy.ops.object.mode_set(mode="OBJECT")
    world = o.matrix_world.copy()
    o.parent = None
    o.matrix_world = world
for o in [o for o in bpy.data.objects if o.type != "MESH"]:
    bpy.data.objects.remove(o, do_unlink=True)


def shown(v):
    return 12.92 * v if v <= 0.0031308 else 1.055 * v ** (1 / 2.4) - 0.055


for mat in bpy.data.materials:
    if not mat.use_nodes:
        continue
    bsdf = next((n for n in mat.node_tree.nodes if n.type == "BSDF_PRINCIPLED"), None)
    if not bsdf:
        continue
    base = bsdf.inputs["Base Color"]
    if base.is_linked:
        img = base.links[0].from_node.image if base.links[0].from_node.type == "TEX_IMAGE" else None
        if img and fur(mat):   # fur: over near-white, solid
            px = list(img.pixels)
            for i in range(0, len(px), 4):
                al = px[i + 3]
                for k in range(3):
                    px[i + k] = px[i + k] * al + 0.92 * (1 - al)
                px[i + 3] = 1.0
            img.pixels = px
            img.pack()
            for l in list(bsdf.inputs["Alpha"].links):
                mat.node_tree.links.remove(l)
            bsdf.inputs["Alpha"].default_value = 1.0
    else:
        c = base.default_value
        img = bpy.data.images.new(mat.name + "_colour", 8, 8)
        img.pixels = [shown(c[0]), shown(c[1]), shown(c[2]), 1.0] * 64   # the factor is linear light; the picture holds the shown colour
        img.pack()
        tex = mat.node_tree.nodes.new("ShaderNodeTexImage")
        tex.image = img
        mat.node_tree.links.new(tex.outputs["Color"], base)
bpy.ops.export_scene.gltf(filepath=out, export_format="GLB", export_animations=False, export_yup=True, export_skins=False)
