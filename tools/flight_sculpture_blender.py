"""Blender script: a solid sculpture of a bird (one .stl: no skeleton, no pictures) as a flying figure, its wings moved
with the flap of another creator's animated bird (.fbx).

    blender -b -P tools/flight_sculpture_blender.py -- <in.stl> <flap.fbx> <tip bone> <shoulder bone> <out.glb>
            [<faces 20000>] [<size 3.0>] [<tilt degrees 55>]

The sculpture (upright, facing +X, wings spread along Y, Z up) is thinned to the face count, leaned forward by the
tilt, coloured like fire (deep red at the tail, orange, yellow at the wing tips: one small picture) and given five
bones: body, two wings hinged at the shoulders, tail, head. The flap is read from the .fbx, frame by frame: how far
its wing tip stands above its shoulder. The wings take that angle around their rest pose; the tail sways with it.
Written as a .glb with the loop "fly", facing +Z with Y up. Local use only: both works are their creators' and are
not part of this repository."""
import bpy, sys, math, mathutils
a = sys.argv[sys.argv.index("--") + 1:]
stl, fbx, tip_name, shoulder_name, out = a[:5]
faces = int(a[5]) if len(a) > 5 else 20000
size = float(a[6]) if len(a) > 6 else 3.0
tilt = float(a[7]) if len(a) > 7 else 55.0
bpy.ops.wm.read_factory_settings(use_empty=True)
sc = bpy.context.scene

# the flap: the angle of the wing (tip above shoulder) in every frame of the other bird's loop
bpy.ops.import_scene.fbx(filepath=fbx)
src = next(o for o in bpy.data.objects if o.type == "ARMATURE")
act = bpy.data.actions[0]
f0, f1 = int(act.frame_range[0]), int(act.frame_range[1])
fps = sc.render.fps
flap = []
for f in range(f0, f1 + 1):
    sc.frame_set(f)
    t = src.matrix_world @ src.pose.bones[tip_name].head
    s = src.matrix_world @ src.pose.bones[shoulder_name].head
    flap.append(math.atan2(t.z - s.z, math.hypot(t.x - s.x, t.y - s.y)))
mean = sum(flap) / len(flap)
flap = [(x - mean) * 0.6 for x in flap]   # the sculpture's wings are stiff: a smaller sweep reads better
print("FLAP frames", len(flap), "range deg", round(math.degrees(min(flap)), 1), round(math.degrees(max(flap)), 1))
for o in list(bpy.data.objects):
    bpy.data.objects.remove(o, do_unlink=True)
for ac in list(bpy.data.actions):
    bpy.data.actions.remove(ac)

# the sculpture
bpy.ops.wm.stl_import(filepath=stl)
ob = bpy.context.selected_objects[0]
bpy.context.view_layer.objects.active = ob
m = ob.modifiers.new("d", "DECIMATE")
m.ratio = min(1.0, faces / max(1, len(ob.data.polygons)))
bpy.ops.object.modifier_apply(modifier="d")
me = ob.data
co = [ob.matrix_world @ v.co for v in me.vertices]
mn = mathutils.Vector((min(c.x for c in co), min(c.y for c in co), min(c.z for c in co)))
mx = mathutils.Vector((max(c.x for c in co), max(c.y for c in co), max(c.z for c in co)))
span = mx.y - mn.y
k = size / span
ctr = mathutils.Vector(((mn.x + mx.x) / 2, (mn.y + mx.y) / 2, mn.z))
lean = mathutils.Matrix.Rotation(math.radians(tilt), 4, "Y")   # up leans towards +X (forward)
height = (mx.z - mn.z) * k
pts = []
for v, c in zip(me.vertices, co):
    p = (c - ctr) * k
    p.z -= height * 0.55          # turn about the chest
    p = lean @ p
    v.co = p
    pts.append((c - ctr) * k)     # the upright place: what part of the bird a point is
ob.matrix_world = mathutils.Matrix.Identity(4)
for p in me.polygons:
    p.use_smooth = True

# fire colours by a planar picture: u = how far out on the wing, v = how high on the upright bird
img = bpy.data.images.new("fire", 64, 64)
px = []
for y in range(64):
    for x in range(64):
        h = y / 63.0 * 0.75 + x / 63.0 * 0.45        # higher and further out: hotter
        h = min(1.0, h)
        r = 0.55 + 0.45 * min(1.0, h * 2.2)
        g = 0.05 + 0.80 * max(0.0, h - 0.15) ** 1.2
        b = 0.02 + 0.25 * max(0.0, h - 0.75)
        px += [r, min(1.0, g), b, 1.0]
img.pixels = px
img.pack()
uv = me.uv_layers.new(name="UVMap")
half = span * k / 2
for loop in me.loops:
    p = pts[loop.vertex_index]
    uv.data[loop.index].uv = (min(1.0, abs(p.y) / half), min(1.0, max(0.0, p.z / height)))
mat = bpy.data.materials.new("fire")
mat.use_nodes = True
bsdf = next(n for n in mat.node_tree.nodes if n.type == "BSDF_PRINCIPLED")
tex = mat.node_tree.nodes.new("ShaderNodeTexImage")
tex.image = img
mat.node_tree.links.new(tex.outputs["Color"], bsdf.inputs["Base Color"])
me.materials.append(mat)

# five bones
body_half = 0.07 * span * k            # where the wings start
def leaned(p):
    q = mathutils.Vector(p); q.z -= height * 0.55
    return lean @ q
arm_d = bpy.data.armatures.new("rig")
arm = bpy.data.objects.new("rig", arm_d)
sc.collection.objects.link(arm)
bpy.context.view_layer.objects.active = arm
bpy.ops.object.mode_set(mode="EDIT")
def bone(name, head, tail, parent=None):
    b = arm_d.edit_bones.new(name)
    b.head, b.tail = leaned(head), leaned(tail)
    if parent:
        b.parent = arm_d.edit_bones[parent]
    return b
sh = height * 0.62                      # shoulder height on the upright bird
bone("body", (0, 0, height * 0.35), (0, 0, height * 0.70))
bone("wing_L", (0, body_half, sh), (0, half, sh + height * 0.25), "body")
bone("wing_R", (0, -body_half, sh), (0, -half, sh + height * 0.25), "body")
bone("tail", (0, 0, height * 0.36), (0, 0, 0), "body")
bone("head", (0, 0, height * 0.72), (0, 0, height * 0.90), "body")
bpy.ops.object.mode_set(mode="OBJECT")
groups = {n: ob.vertex_groups.new(name=n) for n in ("body", "wing_L", "wing_R", "tail", "head")}
ramp = 0.10 * span * k
for v in me.vertices:
    p = pts[v.index]
    w = max(0.0, min(1.0, (abs(p.y) - body_half) / ramp))
    w = w * w * (3 - 2 * w)
    t = 0.0 if w > 0.5 else max(0.0, min(1.0, (height * 0.38 - p.z) / (height * 0.14)))
    hd = 0.0 if w > 0.2 else max(0.0, min(1.0, (p.z - height * 0.70) / (height * 0.06)))
    rest = 1.0 - w
    if w > 0: groups["wing_L" if p.y > 0 else "wing_R"].add([v.index], w, "REPLACE")
    if rest * t > 0: groups["tail"].add([v.index], rest * t, "REPLACE")
    if rest * hd > 0: groups["head"].add([v.index], rest * hd, "REPLACE")
    b = rest * (1 - t) * (1 - hd)
    if b > 0: groups["body"].add([v.index], b, "REPLACE")
ob.parent = arm
mod = ob.modifiers.new("Armature", "ARMATURE")
mod.object = arm

# the loop
sc.render.fps = fps
sc.frame_start, sc.frame_end = 1, len(flap)
bpy.context.view_layer.objects.active = arm
bpy.ops.object.mode_set(mode="POSE")
fwd = lean @ mathutils.Vector((0, 0, 1))          # the bird's long axis after the lean: wings turn about it
side = mathutils.Vector((0, 1, 0))
for i, ang in enumerate(flap):
    f = i + 1
    for name, sgn in (("wing_L", 1.0), ("wing_R", -1.0)):
        pb = arm.pose.bones[name]
        pb.rotation_mode = "QUATERNION"
        rest_m = pb.bone.matrix_local
        turn = mathutils.Matrix.Rotation(sgn * ang, 4, fwd)
        head = rest_m.translation
        pb.matrix = mathutils.Matrix.Translation(head) @ turn @ mathutils.Matrix.Translation(-head) @ rest_m
        bpy.context.view_layer.update()
        pb.keyframe_insert("rotation_quaternion", frame=f)
        pb.keyframe_insert("location", frame=f)
    for name, amount in (("tail", -0.35), ("head", 0.12)):
        pb = arm.pose.bones[name]
        pb.rotation_mode = "QUATERNION"
        rest_m = pb.bone.matrix_local
        turn = mathutils.Matrix.Rotation(amount * ang, 4, side)
        head = rest_m.translation
        pb.matrix = mathutils.Matrix.Translation(head) @ turn @ mathutils.Matrix.Translation(-head) @ rest_m
        pb.keyframe_insert("rotation_quaternion", frame=f)
        pb.keyframe_insert("location", frame=f)
    bpy.context.view_layer.update()
bpy.ops.object.mode_set(mode="OBJECT")
arm.animation_data.action.name = "fly"
root = bpy.data.objects.new("figure", None)
sc.collection.objects.link(root)
arm.parent = root
root.rotation_euler = (0, 0, math.radians(-90))   # +X forward -> ours (+Z in the .glb)
if len(a) > 8:                                     # a preview picture pair: <prefix>
    sc.render.engine = "BLENDER_WORKBENCH"
    sc.display.shading.light = "STUDIO"; sc.display.shading.color_type = "TEXTURE"
    sc.render.resolution_x = sc.render.resolution_y = 480
    lo, hi = flap.index(min(flap)) + 1, flap.index(max(flap)) + 1
    for fi, (f, where) in enumerate(((lo, (size * 2.2, 0, 0.3)), (hi, (size * 2.2, 0, 0.3)), (lo, (size * 1.3, -size * 1.8, size * 0.8)), (hi, (size * 1.3, -size * 1.8, size * 0.8)))):
        sc.frame_set(f)
        cam = bpy.data.objects.new("c", bpy.data.cameras.new("c")); sc.collection.objects.link(cam)
        cam.location = where
        cam.rotation_euler = (mathutils.Vector((0, 0, 0.1)) - cam.location).to_track_quat("-Z", "Y").to_euler()
        sc.camera = cam
        sc.render.filepath = a[8] + "%d.png" % fi
        bpy.ops.render.render(write_still=True)
bpy.ops.export_scene.gltf(filepath=out, export_format="GLB", export_animations=True, export_yup=True, export_skins=True,
                          export_force_sampling=True, export_frame_range=True)
