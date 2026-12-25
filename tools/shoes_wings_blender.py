"""Blender script: a pair of wings (.fbx, folded, no animation) as the wings a racer wears on its Running Shoes
(running-shoes/<Name>/wings/character.glb), held open and still but for a slow sway, dripping something black.

    blender -b -P tools/shoes_wings_blender.py -- <wings.fbx> <textures folder> <hold.json> <out.glb> <spine height>
            <spine depth> <size> [<faces 9000>] [<preview prefix>]

hold.json: {"fly": {"Dwing1": [x, y, z], ...}, "boost": {...}} = how far each joint of the left wing is turned from the folded
model against the joint before it, in degrees about the model's own axes (+X up the back, -Y his left, +Z the way he looks);
the right wing is its mirror image. Clips: "fly" (4 s) and "boost" (2 s, a quick shiver at the tips). The black drops are made
here: strands that stay on the feathers and drops that come off them and trail behind. Local use only: the wings are their
creator's and are not part of this repository."""
import bpy, sys, os, math, mathutils, json, random
V, M3 = mathutils.Vector, mathutils.Matrix
a = sys.argv[sys.argv.index("--") + 1:]
wings, tex_dir, hold_file, out = a[:4]
chest_y, chest_z, size = map(float, a[4:7])
faces = int(a[7]) if len(a) > 7 else 9000
hold = json.load(open(hold_file))
bpy.ops.wm.read_factory_settings(use_empty=True)
sc = bpy.context.scene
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

FPS = 30
sc.render.fps = FPS
Wr = arm.matrix_world.to_3x3()
bpy.context.view_layer.objects.active = arm
rest = {b.name: (Wr @ b.matrix_local.to_3x3()).normalized() for b in arm.data.bones}
heads = {b.name: arm.matrix_world @ b.head_local for b in arm.data.bones}
tails = {b.name: arm.matrix_world @ b.tail_local for b in arm.data.bones}
wing_bones = [b.name for b in arm.data.bones if b.name.startswith("Dwing")]
mirror = M3.Diagonal(V((1, -1, 1)))
def turned(clip, name):
    e = hold[clip].get(name[:-2], (0, 0, 0))
    m = mathutils.Euler([math.radians(x) for x in e], "XYZ").to_matrix()
    return m if name.endswith("_L") else mirror @ m @ mirror

# ---- the black drops: a strand on every feather's end and two drops that come off it, one after the other ----
AWAY = V((-0.94, 0.0, -0.34))    # behind him: he flies and boosts leaning about 70 degrees forward
DOWN = V((-0.34, 0.0, 0.94))
random.seed(7)
ends = []
for s in "LR":
    for x in ("Dwing9", "Dwingsub3_F", "Dwingsub3_E", "Dwingsub3_D", "Dwingsub3_C", "Dwingsub3_B", "Dwingsub2_A", "Dwingsub2_D", "Dwingsub2_F"):
        n = x + "_" + s
        if n in heads: ends.append(n)
verts = [o.matrix_world @ v.co for o in meshes for v in o.data.vertices]
def tip_of(n):   # the feather's edge near that joint, not the bone in the air behind it
    t = tails[n] if (tails[n] - heads[n]).length < 0.6 else heads[n]
    return min(verts, key=lambda v: (v - t).length_squared)
bpy.ops.object.mode_set(mode="EDIT")
inv = arm.matrix_world.inverted()
goo = []       # (bone, kind, phase, length)
for q, n in enumerate(ends):
    at = tip_of(n)
    for k in range(3):
        b = arm.data.edit_bones.new("goo%d_%d" % (q, k))
        b.head = inv @ at; b.tail = inv @ (at + V((0, 0, 0.05))); b.parent = arm.data.edit_bones[n]; b.use_connect = False
        goo.append((b.name, k, random.random() if k == 0 else (goo[-1][2] if k == 2 else random.random()) + 0.5 * (k == 2), random.uniform(0.8, 1.25), n, at))
bpy.ops.object.mode_set(mode="OBJECT")
for g in goo: rest[g[0]] = (Wr @ arm.data.bones[g[0]].matrix_local.to_3x3()).normalized()
black = bpy.data.materials.new("goo"); black.use_nodes = True
pic = bpy.data.images.new("goo", 32, 32)
px = []
for y in range(32):     # nearly black, with a dull red glint on one side
    for x in range(32):
        g = max(0.0, 1.0 - abs(x - 9) / 3.5) * 0.30 * (0.5 + 0.5 * math.sin(y * 0.5)); px += [0.016 + g, 0.008 + g * 0.10, 0.016 + g * 0.16, 1.0]
pic.pixels = px; pic.pack()
nt = black.node_tree; tx = nt.nodes.new("ShaderNodeTexImage"); tx.image = pic
nt.links.new(tx.outputs["Color"], next(n for n in nt.nodes if n.type == "BSDF_PRINCIPLED").inputs["Base Color"])
def blob(name, at, kind, scale):
    """A drop drawn out along AWAY: round in front, a thin tail; the strand is the other way round, thick where it hangs on."""
    R = AWAY.to_track_quat("X", "Z").to_matrix(); rings, seg = 10, 6; vs, fs, uv = [], [], []
    for i in range(rings + 1):
        t = i / rings
        if kind == 0: x, r = 0.38 * t - 0.10, 0.026 * math.sin(math.pi * t ** 0.45) * (1 - 0.55 * t) + 0.012 * math.exp(-((t - 0.8) / 0.09) ** 2) + 0.001
        else: x, r = 0.20 * t - 0.05, 0.030 * math.sin(math.pi * min(1.0, t * 1.02) ** 0.55) + 0.0015
        bend = 0.012 * math.sin(6 * t + at.x * 40)      # never quite straight
        for j in range(seg):
            an = 2 * math.pi * j / seg; vs.append(at + (R @ V((x, r * math.cos(an) + bend, r * math.sin(an)))) * scale); uv.append((j / seg, t))
    for i in range(rings):
        for j in range(seg): fs.append((i * seg + j, i * seg + (j + 1) % seg, (i + 1) * seg + (j + 1) % seg, (i + 1) * seg + j))
    return vs, fs, uv
vs, fs, uvs, owner = [], [], [], []
for name, kind, phase, length, n, at in goo:
    v, f, u = blob(name, at, kind, (1.25 if kind == 0 else 1.0) * length); k = len(vs)
    vs += v; fs += [tuple(x + k for x in q) for q in f]; uvs += u; owner.append((name, k, k + len(v)))
me = bpy.data.meshes.new("goo"); me.from_pydata([tuple(v) for v in vs], [], fs); me.materials.append(black)
lay = me.uv_layers.new(name="UVMap")
for l in me.loops: lay.data[l.index].uv = uvs[l.vertex_index]
for p in me.polygons: p.use_smooth = True
goo_ob = bpy.data.objects.new("goo", me); sc.collection.objects.link(goo_ob)
for name, k0, k1 in owner: goo_ob.vertex_groups.new(name=name).add(range(k0, k1), 1.0, "REPLACE")
goo_ob.parent = arm; goo_ob.matrix_parent_inverse = arm.matrix_world.inverted()
goo_ob.modifiers.new("a", "ARMATURE").object = arm

def make(clip, seconds, sway, shiver, drops):
    n = int(seconds * FPS); act = bpy.data.actions.new(clip)
    if not arm.animation_data: arm.animation_data_create()
    arm.animation_data.action = act
    still = {b: turned(clip, b) for b in wing_bones}
    for i in range(n + 1):
        p = 2 * math.pi * i / n; full = {}
        for name in wing_bones:
            pb = arm.pose.bones[name]; e = still[name]; sg = 1.0 if name.endswith("_L") else -1.0
            k = int(name[5]) if name[5].isdigit() else int(name[8]) + 5
            d = math.radians(sway * (1.0 if k == 1 else 0.35)) * math.sin(p - 0.45 * k)
            if k >= 5: d += math.radians(shiver) * math.sin(p * round(3.0 * seconds) - 0.9 * k)
            e = e @ M3.Rotation(sg * d, 3, "X")
            par = pb.parent.name if pb.parent and pb.parent.name in full else None
            full[name] = (full[par] if par else M3.Identity(3)) @ e
            pb.rotation_mode = "QUATERNION"; pb.rotation_quaternion = (rest[name].inverted() @ e @ rest[name]).to_quaternion()
            pb.keyframe_insert("rotation_quaternion", frame=i)
        for name, kind, phase, length, on, at in goo:
            pb = arm.pose.bones[name]; back = full[on].inverted()      # the feather's own turn undone: always straight behind him
            pb.rotation_mode = "QUATERNION"; pb.rotation_quaternion = (rest[name].inverted() @ back @ rest[name]).to_quaternion()
            if kind == 0:
                w = math.sin(p * drops + 2 * math.pi * phase); go = V((0, 0, 0)); sc_ = (0.85 + 0.15 * w,) * 3
                pb.rotation_quaternion = (rest[name].inverted() @ back @ M3.Rotation(math.radians(9) * w, 3, "Y") @ rest[name]).to_quaternion()
            else:
                t = (i / n * drops + phase) % 1.0
                go = back @ (AWAY * (0.08 + 1.15 * t * (0.6 + 0.4 * t)) + DOWN * (0.42 * t * t) + V((0, 1, 0)) * 0.05 * math.sin(5 * t + 9 * phase))
                g = min(1.0, t / 0.12) * (1.0 - t) ** 0.6; sc_ = (max(0.001, g),) * 3
            pb.location = rest[name].inverted() @ go; pb.scale = sc_
            pb.keyframe_insert("rotation_quaternion", frame=i); pb.keyframe_insert("location", frame=i); pb.keyframe_insert("scale", frame=i)
    act.use_fake_user = True
    tr = arm.animation_data.nla_tracks.new(); tr.name = clip; st = tr.strips.new(clip, 0, act); st.name = clip; tr.mute = True
    arm.animation_data.action = None
make("fly", 4.0, 1.5, 0.6, 5)
make("boost", 2.0, 1.5, 1.4, 4)
root = bpy.data.objects.new("wings", None); sc.collection.objects.link(root)
for o in [o for o in bpy.data.objects if o.parent is None and o is not root]: o.parent = root
# the model's axes (up the back, his right, the way he looks) to ours (Blender: his left +X, he looks at -Y, up +Z)
root.matrix_world = M3.Translation((0, -chest_z, chest_y)) @ (M3(((0, -1, 0), (0, 0, -1), (1, 0, 0))) * size).to_4x4()
for t in arm.animation_data.nla_tracks: t.mute = t.name != "fly"
sc.frame_set(0)
if len(a) > 8:
    sc.render.engine = "BLENDER_WORKBENCH"; sc.display.shading.light = "STUDIO"; sc.display.shading.color_type = "TEXTURE"
    sc.render.resolution_x = sc.render.resolution_y = 420
    for q, (c, d) in enumerate((c, d) for c in ("fly", "boost") for d in ((0, 6, 1.5), (5, 1, 0.5), (0.01, 0.6, 6))):
        for t in arm.animation_data.nla_tracks: t.mute = t.name != c
        sc.frame_set(9); cam = bpy.data.objects.new("c", bpy.data.cameras.new("c")); sc.collection.objects.link(cam)
        at = V((0, 0, chest_y)); cam.location = at + V(d); cam.rotation_euler = (at - cam.location).to_track_quat("-Z", "Y").to_euler()
        sc.camera = cam; sc.render.filepath = a[8] + "%d.png" % q; bpy.ops.render.render(write_still=True)
    for t in arm.animation_data.nla_tracks: t.mute = t.name != "fly"
    sc.frame_set(0)
# the Player Entry card's picture beside the model: both wings raised, square to the feathers, on nothing
sc.render.engine = "BLENDER_WORKBENCH"; sc.display.shading.light = "STUDIO"; sc.display.shading.color_type = "TEXTURE"
sc.render.film_transparent = True; sc.render.resolution_x = sc.render.resolution_y = 512; sc.render.image_settings.color_mode = "RGBA"
pts = []; dg = bpy.context.evaluated_depsgraph_get()
for o in meshes: e = o.evaluated_get(dg); pts += [e.matrix_world @ v.co for v in e.data.vertices]
at = (mathutils.Vector(map(min, *pts)) + mathutils.Vector(map(max, *pts))) / 2
cam = bpy.data.objects.new("card", bpy.data.cameras.new("card")); sc.collection.objects.link(cam); cam.data.type = "ORTHO"
way = mathutils.Vector((0, 1.0, 0.25)); cam.location = at + way * 6; cam.rotation_euler = (-way).to_track_quat("-Z", "Y").to_euler()
bpy.context.view_layer.update(); inv = cam.matrix_world.inverted(); q = [inv @ p for p in pts]
cam.data.ortho_scale = 1.12 * max(max(p.x for p in q) - min(p.x for p in q), max(p.y for p in q) - min(p.y for p in q))
sc.camera = cam; sc.render.filepath = os.path.join(os.path.dirname(os.path.abspath(out)), "card.png"); bpy.ops.render.render(write_still=True)
img = bpy.data.images.load(sc.render.filepath); img.scale(128, 128); img.save(); bpy.data.images.remove(img)
bpy.data.objects.remove(cam, do_unlink=True)
for t in arm.animation_data.nla_tracks: t.mute = False
bpy.ops.export_scene.gltf(filepath=out, export_format="GLB", export_animations=True, export_animation_mode="NLA_TRACKS", export_yup=True, export_skins=True, export_force_sampling=True)
print("WINGS", len(goo), "drops", len(arm.data.bones), "joints")
