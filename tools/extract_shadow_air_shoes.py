"""Extract the supplied bind-pose model's Air Shoes for local preview and rendering."""
import argparse
from pathlib import Path
import sys
import struct
import bpy
from mathutils import Vector

sys.path.insert(0, str(Path(__file__).resolve().parent))
from blender_rrmot import load_skeleton

parser = argparse.ArgumentParser()
parser.add_argument("--target", type=Path, required=True)
parser.add_argument("--out", type=Path, required=True)
args = parser.parse_args(sys.argv[sys.argv.index("--") + 1:])
signature, _, bind = load_skeleton(args.target.read_bytes())
if signature != 3738174205:
    raise ValueError("Expected Shadow's native skate bind")
rig = next(obj for obj in bpy.context.scene.objects if obj.type == "ARMATURE")
source = bpy.data.objects["chr_shadow_Mesh"]
source.data.calc_loop_triangles()
source_uv = source.data.uv_layers.active.data
material = bpy.data.materials.new("Air Shoes")
material.use_nodes = True
shader = next(node for node in material.node_tree.nodes if node.type == "BSDF_PRINCIPLED")
shader.inputs["Roughness"].default_value = 0.68
texture = material.node_tree.nodes.new("ShaderNodeTexImage")
texture.image = bpy.data.images["chr_shadow_handfoot_abd"]
material.node_tree.links.new(texture.outputs["Color"], shader.inputs["Base Color"])

cuffs = material.copy()
cuffs.name = "Air Shoe cuffs"

bpy.ops.object.select_all(action="DESELECT")
outlets = bytearray(b"AJT1")
for side, node in (("L", 62), ("R", 67)):
    ankle = rig.matrix_world @ rig.data.bones["Foot_" + side].head_local
    anchor = Vector(tuple(bind[node][axis][3] for axis in (0, 2, 1)))
    anchor.y *= -1
    positions, faces, uvs, normals, is_cuff = [], [], [], [], []
    pieces = set()
    for tri in source.data.loop_triangles:
        name = source.material_slots[tri.material_index].name
        if name not in {"chr_shadow_shoes", "chr_shadow_ring", "chr_shadow_handparts"}:
            continue
        coords = [source.matrix_world @ source.data.vertices[i].co for i in tri.vertices]
        # Both shoes extend across the centerline in the source bind. Geometry
        # position cannot identify the foot. The original skin groups do.
        stems = {"Foot", "Toe"} if name == "chr_shadow_shoes" else {"Socks", "SocksRing"}
        weights = {foot: 0.0 for foot in ("L", "R")}
        for index in tri.vertices:
            for influence in source.data.vertices[index].groups:
                group, _, foot = source.vertex_groups[influence.group].name.rpartition("_")
                if group in stems and foot in weights:
                    weights[foot] += influence.weight
        other = "R" if side == "L" else "L"
        if weights[side] <= weights[other]:
            continue
        pieces.add(name)
        is_cuff.append(name != "chr_shadow_shoes")
        faces.append(tuple(range(len(positions), len(positions) + 3)))
        positions.extend(anchor + 1.18 * (co - ankle) for co in coords)
        uvs.extend(source_uv[i].uv[:] for i in tri.loops)
        normals.extend(source.data.corner_normals[i].vector[:] for i in tri.loops)
    if pieces != {"chr_shadow_shoes", "chr_shadow_ring", "chr_shadow_handparts"}:
        raise ValueError(f"Incomplete Air Shoe {side}: {sorted(pieces)}")
    mesh = bpy.data.meshes.new("Air Shoe " + side)
    mesh.from_pydata(positions, [], faces)
    mesh.update()
    mesh.materials.append(material)
    mesh.materials.append(cuffs)
    for face, cuff in zip(mesh.polygons, is_cuff):
        face.use_smooth = True
        face.material_index = int(cuff)
    mesh.normals_split_custom_set(normals)
    uv = mesh.uv_layers.new(name="Air Shoes UV").data
    for i, value in enumerate(uvs):
        uv[i].uv = value
    obj = bpy.data.objects.new("shoe_" + side, mesh)
    bpy.context.scene.collection.objects.link(obj)
    obj.select_set(True)
    for jet in range(1, 6):
        marker = rig.data.bones[f"EffectJet{jet}_{side}"]
        position = anchor + 1.18 * ((rig.matrix_world @ marker.head_local) - ankle)
        outlets.extend(struct.pack("<3f", position.x, position.z, -position.y))
    print(f"Air Shoe {side}: {len(faces)} textured triangles")
bpy.ops.export_scene.gltf(filepath=str(args.out), export_format="GLB", use_selection=True,
                          export_image_format="AUTO")

args.out.with_suffix(".rrjets").write_bytes(outlets)
