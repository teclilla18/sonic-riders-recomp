"""Bake the local remake with semantic skin weights and separate local PS00 footwear."""
from pathlib import Path
import bpy
import struct
import sys
from mathutils import Matrix, Vector

body, folder = map(Path, sys.argv[sys.argv.index('--')+1:])
nodes = (4, 7, 9, 31, 32, 33, 41, 42, 43, 60, 61, 62, 63, 65, 66, 67, 68)
origin = Path(bpy.data.filepath).parent
axes = Matrix(((0,1,0),(0,0,1),(1,0,0)))
parts = [bytearray() for _ in range(4)]

def joint(obj, name):
    if name.startswith('Joint '):
        return int(name[6:])
    if not name.startswith('Bone'):
        return 9
    if name == 'Bone':
        return 7
    i = int(name[5:])
    if i<10:
        return [0,4,60,61,62,63,65,66,67,68][i]
    return min(i-10,2)+(41 if obj.parent.name=='Armature.001' else 31)

def bake(obj, native=False):
    mesh = obj.data
    mesh.calc_loop_triangles()
    m = obj.matrix_world
    normal = m.to_3x3().inverted().transposed()
    for tri in mesh.loop_triangles:
        if native:
            idx = int(mesh.materials[tri.material_index].name.split('_')[1].split('.')[0])
            if idx not in (17,18,19,20,21,22,23,24,26,27) or (idx==26 and tri.center.z>.31):
                continue
            part = 3 if idx in (21,22,23,24,27) else 2
        else:
            part = int(obj.name in ('Sphere.016','Sphere.017'))
        for ix in tri.loops:
            v = mesh.vertices[mesh.loops[ix].vertex_index]
            p = m @ v.co
            n = (normal @ mesh.corner_normals[ix].vector).normalized()
            uv = mesh.uv_layers.active.data[ix].uv
            if native:
                p = Vector((p.x,p.z,-p.y))
                n = Vector((n.x,n.z,-n.y))
            else:
                p = (axes @ p)*.254
                p.y -= .014
                n = axes @ n
            weights = {}
            for group in v.groups:
                if group.weight < .0001:
                    continue
                node = joint(obj,obj.vertex_groups[group.group].name)
                j = nodes.index(node)
                weights[j] = weights.get(j,0)+group.weight
            pairs = sorted(weights.items(),key=lambda a:-a[1])[:4]
            if not pairs:
                pairs = [(2,1.)]
            total = sum(w for _,w in pairs)
            pairs += [(0,0.)]*(4-len(pairs))
            parts[part].extend(struct.pack('<12f4B',*p,*n,uv.x,1-uv.y,
                                            *(w/total for _,w in pairs),*(j for j,_ in pairs)))

for o in bpy.context.scene.objects:
    if o.type=='MESH' and not o.name.startswith('Cube'):
        bake(o)
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.gltf(filepath=str(body.resolve()))
bake(bpy.data.objects['Mesh_0'],True)
raw = body.read_bytes()
import json
size = struct.unpack_from('<I',raw,12)[0]
glb = json.loads(raw[20:20+size])
view = glb['bufferViews'][glb['images'][0]['bufferView']]
start = 28+size+view.get('byteOffset',0)
native = raw[start:start+view['byteLength']]
view = glb['bufferViews'][glb['images'][1]['bufferView']]
start = 28+size+view.get('byteOffset',0)
red = raw[start:start+view['byteLength']]
for name, textures, meshes in [('sa2.rrskin',[(origin/'body.png').read_bytes(),(origin/'eyetex.png').read_bytes()],parts[:2]),
                               ('riders-feet.rrskin',[native,red],parts[2:])]:
    with (folder/name).open('wb') as f:
        f.write(b'RSM1')
        for tex, mesh in zip(textures,meshes):
            print(name,len(mesh)//52,len(tex))
            f.write(struct.pack('<II',len(mesh)//52,len(tex)))
            f.write(tex)
            f.write(mesh)
