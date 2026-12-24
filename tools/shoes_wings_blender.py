"""Blender script: a pair of wings (.fbx, folded, no animation) as the wings a racer wears while it flies on its Running
Shoes (running-shoes/<Name>/wings/character.glb), flapping with the timing of another creator's bird (.fbx).

    blender -b -P tools/shoes_wings_blender.py -- <wings.fbx> <textures folder> <bird.fbx> <tip bone> <shoulder bone>
            <out.glb> <chest height> <chest depth> [<size 0.75>] [<faces 9000>] [<preview prefix>]

The wings hang down from their root (Dwing1_L / _R ...), backwards = +X. They are turned to our axes, sized, put on the
chest (model units of the racer at rest), opened to the sides, and moved in one loop named "fly": the whole wing by the
bird's flap angle, the joints further out a little later each, so the wing bends. Local use only: both works are their
creators' and are not part of this repository."""
import bpy, sys, os, math, mathutils
a = sys.argv[sys.argv.index("--") + 1:]
wings, tex_dir, bird, tip, shoulder, out = a[:6]
chest_y, chest_z = float(a[6]), float(a[7])
size = float(a[8]) if len(a) > 8 else 0.75
faces = int(a[9]) if len(a) > 9 else 9000
bpy.ops.wm.read_factory_settings(use_empty=True)
sc = bpy.context.scene
bpy.ops.import_scene.fbx(filepath=bird)
src = next(o for o in bpy.data.objects if o.type == "ARMATURE")
ac = bpy.data.actions[0]
flap = []
for f in range(int(ac.frame_range[0]), int(ac.frame_range[1]) + 1):
    sc.frame_set(f)
    t, s = src.matrix_world @ src.pose.bones[tip].head, src.matrix_world @ src.pose.bones[shoulder].head
    flap.append(math.atan2(t.z - s.z, math.hypot(t.x - s.x, t.y - s.y)))
fps, mean = sc.render.fps, sum(flap) / len(flap)
flap = [x - mean for x in flap]
for o in list(bpy.data.objects): bpy.data.objects.remove(o, do_unlink=True)
for x in list(bpy.data.actions): bpy.data.actions.remove(x)
for x in list(bpy.data.materials): bpy.data.materials.remove(x)

bpy.ops.import_scene.fbx(filepath=wings)
arm = next(o for o in bpy.data.objects if o.type == "ARMATURE")
meshes = [o for o in bpy.data.objects if o.type == "MESH"]
total = sum(len(o.data.polygons) for o in meshes)
for o in meshes:
    bpy.context.view_layer.objects.active = o
    m = o.modifiers.new("d", "DECIMATE"); m.ratio = min(1.0, faces / max(1, total))
    while o.modifiers[0] != m: bpy.ops.object.modifier_move_up(modifier="d")
    bpy.ops.object.modifier_apply(modifier="d")
    for p in o.data.polygons: p.use_smooth = True
files = os.listdir(tex_dir)
for mat in bpy.data.materials:
    part = "body01" if "body01" in mat.name else "body02"
    base = next((f for f in files if part in f and "_abd" in f), None)
    glow = next((f for f in files if part in f and "_ems" in f), None)
    if not base: continue
    img = bpy.data.images.load(os.path.join(tex_dir, base)); img.scale(512, 512)
    px = list(img.pixels)
    if glow:   # its own light is added to the colour: these parts shine red
        g = bpy.data.images.load(os.path.join(tex_dir, glow)); g.scale(512, 512); gx = list(g.pixels)
        for i in range(0, len(px), 4):
            for k in range(3): px[i + k] = min(1.0, px[i + k] * 1.25 + gx[i + k] * 0.8)
        bpy.data.images.remove(g)
    img.pixels = px; img.pack()
    mat.use_nodes = True
    nt = mat.node_tree; bsdf = next(n for n in nt.nodes if n.type == "BSDF_PRINCIPLED")
    for inp in bsdf.inputs:
        for l in list(inp.links): nt.links.remove(l)
    tx = nt.nodes.new("ShaderNodeTexImage"); tx.image = img
    nt.links.new(tx.outputs["Color"], bsdf.inputs["Base Color"])
    if min(px[3::4]) < 0.5: nt.links.new(tx.outputs["Alpha"], bsdf.inputs["Alpha"])

sc.render.fps = fps; sc.frame_start, sc.frame_end = 1, len(flap)
W = arm.matrix_world.copy(); n = len(flap)
chain = {s: ["Dwing%d_%s" % (k, s) for k in range(1, 10)] for s in "LR"}
subs = {s: [b.name for b in arm.data.bones if b.name.startswith("Dwingsub1") and b.name.endswith("_" + s)] for s in "LR"}
back = mathutils.Vector((1, 0, 0))   # the wings' own axes: +X back, +Z up, L = -Y
# He flies leaning about 70 degrees forward (measured in the game): his chest's up is the way he flies, its back is the sky.
# The wing's arm is its +X edge, the feathers are at -X: turned like this the arm leads, the feathers trail behind him, and the
# wings beat up and down in the air (an angle over 90 at the shoulder = below his back).
TILT = math.radians(-114)
beat = mathutils.Matrix.Rotation(TILT, 3, "Y") @ back
for i in range(n):
    for pb in arm.pose.bones: pb.matrix_basis = mathutils.Matrix.Identity(4)
    bpy.context.view_layer.update()
    for s, sg in (("L", -1.0), ("R", 1.0)):
        def turn(name, axis, ang):
            pb = arm.pose.bones[name]; m = W @ pb.matrix; h = m.translation.copy()
            R = mathutils.Matrix.Translation(h) @ mathutils.Matrix.Rotation(ang, 4, axis) @ mathutils.Matrix.Translation(-h)
            pb.matrix = W.inverted() @ R @ m; bpy.context.view_layer.update()
        late = lambda k: flap[(i - k) % n]
        turn(chain[s][0], mathutils.Vector((0, 0, 1)), -sg * math.radians(38))   # front edge up: a camera behind sees the feathers, not the edge
        turn(chain[s][0], back, sg * (math.radians(92) - 0.46 * late(0)))
        turn(chain[s][0], mathutils.Vector((0, 1, 0)), TILT)
        for k in (3, 4, 5, 6, 7): turn(chain[s][k], beat, -sg * (math.radians(3.0) + 0.10 * (late(2 * (k - 2)) - late(2 * (k - 3)) * 0.2)))
        for q in subs[s]: turn(q, beat, -sg * 0.12 * late(7))
    for name in chain["L"] + chain["R"] + subs["L"] + subs["R"]:
        pb = arm.pose.bones[name]; pb.rotation_mode = "QUATERNION"
        pb.keyframe_insert("rotation_quaternion", frame=i + 1); pb.keyframe_insert("location", frame=i + 1)
arm.animation_data.action.name = "fly"
root = bpy.data.objects.new("wings", None); sc.collection.objects.link(root)
for o in [o for o in bpy.data.objects if o.parent is None and o is not root]: o.parent = root
root.scale = (size,) * 3
root.rotation_euler = (0, 0, math.radians(90))        # back +X -> +Y (ours faces -Y before the export's turn)
root.location = (0, -chest_z, chest_y)
if len(a) > 10:
    sc.render.engine = "BLENDER_WORKBENCH"; sc.display.shading.light = "STUDIO"; sc.display.shading.color_type = "TEXTURE"
    sc.render.resolution_x = sc.render.resolution_y = 420
    hi, lo = flap.index(max(flap)) + 1, flap.index(min(flap)) + 1
    for q, (f, d) in enumerate(((hi, (0, 4, 0.6)), (lo, (0, 4, 0.6)), (hi, (3, 2.6, 1.2)), (hi, (0, 0.5, 4)))):
        sc.frame_set(f); cam = bpy.data.objects.new("c", bpy.data.cameras.new("c")); sc.collection.objects.link(cam)
        at = mathutils.Vector((0, 0, chest_y)); cam.location = at + mathutils.Vector(d); cam.rotation_euler = (at - cam.location).to_track_quat("-Z", "Y").to_euler()
        sc.camera = cam; sc.render.filepath = a[10] + "%d.png" % q; bpy.ops.render.render(write_still=True)
# the Player Entry card's picture beside the model: both wings raised, square to the feathers, on nothing
sc.render.engine = "BLENDER_WORKBENCH"; sc.display.shading.light = "STUDIO"; sc.display.shading.color_type = "TEXTURE"
sc.render.film_transparent = True; sc.render.resolution_x = sc.render.resolution_y = 512; sc.render.image_settings.color_mode = "RGBA"
sc.frame_set(min(range(n), key=lambda i: abs(flap[i] - 0.85 * max(flap))) + 1)
pts = []; dg = bpy.context.evaluated_depsgraph_get()
for o in meshes: e = o.evaluated_get(dg); pts += [e.matrix_world @ v.co for v in e.data.vertices]
at = (mathutils.Vector(map(min, *pts)) + mathutils.Vector(map(max, *pts))) / 2
cam = bpy.data.objects.new("card", bpy.data.cameras.new("card")); sc.collection.objects.link(cam); cam.data.type = "ORTHO"
way = mathutils.Vector((0, 0.79, -0.62)); cam.location = at + way * 6; cam.rotation_euler = (-way).to_track_quat("-Z", "Y").to_euler()
bpy.context.view_layer.update(); inv = cam.matrix_world.inverted(); q = [inv @ p for p in pts]
cam.data.ortho_scale = 1.12 * max(max(p.x for p in q) - min(p.x for p in q), max(p.y for p in q) - min(p.y for p in q))
sc.camera = cam; sc.render.filepath = os.path.join(os.path.dirname(os.path.abspath(out)), "card.png"); bpy.ops.render.render(write_still=True)
img = bpy.data.images.load(sc.render.filepath); img.scale(128, 128); img.save(); bpy.data.images.remove(img)
bpy.data.objects.remove(cam, do_unlink=True)
bpy.ops.export_scene.gltf(filepath=out, export_format="GLB", export_animations=True, export_yup=True, export_skins=True, export_force_sampling=True, export_frame_range=True)
print("FLAP", len(flap), round(math.degrees(min(flap)), 1), round(math.degrees(max(flap)), 1))
