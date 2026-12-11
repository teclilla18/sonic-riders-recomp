"""Blender: write the meshes of a .blend as JSON for tools/build_boost_fx.py (triangles, UVs, vertex colours).

blender -b <mesh library.blend> --python tools/export_fx_meshes.py -- <out.json>
Positions are written Y-up (x, z, -y): the layout the effect definitions use. Local files only.
"""
import json
import sys

import bpy

out = {}
for obj in bpy.data.objects:
    if obj.type != "MESH":
        continue
    mesh = obj.data
    mesh.calc_loop_triangles()
    uv = mesh.uv_layers.active.data if mesh.uv_layers.active else None
    color = mesh.color_attributes.active_color if mesh.color_attributes else None
    vertices = []
    for tri in mesh.loop_triangles:
        for loop_index, vertex_index in zip(tri.loops, tri.vertices):
            p = mesh.vertices[vertex_index].co
            u = uv[loop_index].uv if uv else (0.0, 0.0)
            c = (1.0, 1.0, 1.0, 1.0)
            if color:
                c = color.data[loop_index if color.domain == "CORNER" else vertex_index].color
            vertices.append([round(p.x, 5), round(p.z, 5), round(-p.y, 5), round(u[0], 5), round(1.0 - u[1], 5)] +
                            [round(v, 4) for v in c])
    name = obj.name[:-5] if obj.name.endswith("_Mesh") else obj.name
    out[name] = vertices
    print("mesh", name, len(vertices) // 3, "triangles")
with open(sys.argv[sys.argv.index("--") + 1], "w") as f:
    json.dump(out, f)
