"""Run with Blender in the supplied remake scene. Write the optional PS00 shoe pair."""
import bpy as b
from pathlib import Path
from mathutils import Vector
import sys

out = Path(sys.argv[-1]).resolve()
b.ops.object.select_all(action='DESELECT')
mat = b.data.materials.new('Soap Shoes PS00')
mat.use_nodes = True
tex = mat.node_tree.nodes.new('ShaderNodeTexImage')
tex.image = b.data.images.load(str(Path(b.data.filepath).with_name('shoe.png')))
if max(tex.image.size) > 1024:
    tex.image.scale(1024, 1024)
mat.node_tree.links.new(tex.outputs[0], mat.node_tree.nodes.get('Principled BSDF').inputs[0])
for side, name in enumerate(['Cube.006', 'Cube.001_Cube.002']):
    original = b.data.objects[name]
    mesh = original.data.copy()
    mesh.transform(original.matrix_world)
    sign = 1 - 2*side
    for v in mesh.vertices:
        x, y, z = v.co
        # Remake faces +X. Follow PS00's outward ankle-to-toe yaw.
        v.co = Vector((.125*sign + .266*(y-.402*sign) + .068*sign*x,
                       .035 - .264*x + .068*sign*(y-.402*sign), .29*(z-.054)))
    mesh.materials.clear()
    mesh.materials.append(mat)
    mesh.update()
    obj = b.data.objects.new(('shoe_L', 'shoe_R')[side], mesh)
    b.context.collection.objects.link(obj)
    obj.select_set(True)
b.ops.export_scene.gltf(filepath=str(out), use_selection=True, export_animations=False,
                        export_image_format='AUTO', export_extras=True,
                        export_copyright='Soap Shoes from sonic adventure 2: sonic model remake (rigged) by Sonicvoir (@edieleneal22), adapted to PS00. CC BY 4.0 https://creativecommons.org/licenses/by/4.0/ https://sketchfab.com/3d-models/sonic-adventure-2-sonic-model-remake-rigged-3c3e74419d3e4521937aa21d7dfaa919')
