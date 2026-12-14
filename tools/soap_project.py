"""Build editable PS00 actions from the installed samples in a separate Blender project."""
from pathlib import Path
import sys,struct,bpy,bmesh
from mathutils import Matrix, Quaternion
sys.path.insert(0,str(Path(__file__).resolve().parent))
from bake_shadow_shoes import target_rig, load_skeleton, SONIC_CLIPS

model,body,folder,output=map(Path,sys.argv[sys.argv.index('--')+1:])
scene=bpy.context.scene
scene.name='Riders • Sonic / source comparison'
scene.render.fps=60
source=scene.objects['Sonic']
source.scale*=.105
source.location.x=-.88
source.rotation_euler.z=1.570796327
source.hide_set(True)
# Preserve every source action. Retime a copy for this comparison only.
a=source.animation_data.action.copy()
a.name='Study • 009 Run (phase comparison)'
for layer in a.layers:
    for strip in layer.strips:
        for cb in strip.channelbags:
            for curve in cb.fcurves:
                for k in curve.keyframe_points:
                    k.co.x*=80/30
                curve.update()
source.animation_data.action=a
sig,parents,bind=load_skeleton(model.read_bytes())
rest=list(map(Matrix,bind))
local=[(rest[p].inverted()@m if p>=0 else m).to_quaternion() for p,m in zip(parents,rest)]
target=target_rig(scene,parents,rest)
target.name='Riders Sonic'
target.data.name='PS00 • 71 joints'
target.show_in_front=False
target.data.display_type='STICK'
target.location.x=.85
bpy.ops.import_scene.gltf(filepath=str(body.resolve()))
mesh=bpy.data.objects['Mesh_0']
old=mesh.parent
mesh.parent=target
mesh.matrix_parent_inverse=Matrix.Identity(4)
for mod in mesh.modifiers:
    if mod.type=='ARMATURE':mod.object=target
bm=bmesh.new()
bm.from_mesh(mesh.data)
def stock(f):
    idx=int(mesh.data.materials[f.material_index].name.split('_')[1].split('.')[0])
    return idx in (*range(17,25),27) or (idx==26 and f.calc_center_median().z<.296)
bmesh.ops.delete(bm,geom=[f for f in bm.faces if stock(f)],context='FACES')
bm.to_mesh(mesh.data)
bm.free()
bpy.data.objects.remove(old,do_unlink=True)
bpy.ops.import_scene.gltf(filepath=str((folder/'shoes.glb').resolve()))
for i,name in enumerate(('shoe_L','shoe_R')):
    shoe=bpy.data.objects[name]
    shoe.parent=target
    mod=shoe.modifiers.new('Foot + cuff','ARMATURE')
    mod.object=target
    ankle=shoe.vertex_groups.new(name=f'Joint {62+i*5}')
    shin=shoe.vertex_groups.new(name=f'Joint {61+i*5}')
    h=max(v.co.z for v in shoe.data.vertices)
    for v in shoe.data.vertices:
        w=min(1,max(0,(v.co.z/h-.50)/.24))
        w=w*w*(3-2*w)
        ankle.add([v.index],1-w,'REPLACE')
        shin.add([v.index],w,'REPLACE')
# Include the runtime proof meshes as alternate collections on the same pose.
def option(name):
    col=bpy.data.collections.new(name)
    scene.collection.children.link(col)
    return col

def move(o,coll):
    for oldcol in list(o.users_collection):
        oldcol.objects.unlink(o)
    coll.objects.link(o)

native=option('01 • Riders body')
remake=option('02 • Sonicvoir body')
stock=option('03 • Riders footwear')
soaps=option('04 • Sonicvoir Soap Shoes')
move(mesh,native)
for name in ('shoe_L','shoe_R'):
    move(bpy.data.objects[name],soaps)
import tempfile
order=(4,7,9,31,32,33,41,42,43,60,61,62,63,65,66,67,68)
for fname,collection,names in [('sa2.rrskin',remake,['Sonicvoir • body','Sonicvoir • eyes']),
                               ('riders-feet.rrskin',stock,['Riders • shoes','Riders • red panels'])]:
    with (folder/fname).open('rb') as f:
        assert f.read(4)==b'RSM1'
        for name in names:
            count,size=struct.unpack('<II',f.read(8))
            with tempfile.TemporaryDirectory() as d:
                imagepath=Path(d)/'color.png'
                imagepath.write_bytes(f.read(size))
                image=bpy.data.images.load(str(imagepath))
                image.pack()
            mat=bpy.data.materials.new(name)
            mat.use_nodes=True
            tex=mat.node_tree.nodes.new('ShaderNodeTexImage')
            tex.image=image
            mat.node_tree.links.new(tex.outputs[0],mat.node_tree.nodes.get('Principled BSDF').inputs[0])
            values=list(struct.iter_unpack('<12f4B',f.read(count*52)))
            m=bpy.data.meshes.new(name)
            m.from_pydata([(v[0],-v[2],v[1]) for v in values],[],[(j,j+1,j+2) for j in range(0,count,3)])
            m.materials.append(mat)
            u=m.uv_layers.new()
            for k,v in enumerate(values):
                u.data[k].uv=(v[6],1-v[7])
            m.normals_split_custom_set([(v[3],-v[5],v[4]) for v in values])
            o=bpy.data.objects.new(name,m)
            collection.objects.link(o)
            o.parent=target
            o.modifiers.new('Sampled pose','ARMATURE').object=target
            groups=[o.vertex_groups.new(name=f'Joint {j}') for j in order]
            for k,v in enumerate(values):
                for weight,g in zip(v[8:12],v[12:]):
                    if weight:groups[g].add([k],weight,'REPLACE')
for col in (native,stock):
    col.hide_render=True
    col.hide_viewport=True


bank=(folder/'skate.rrskate').read_bytes()
ids=list(bank[16:37])
offset=37
clips=[]
for i,label in enumerate(SONIC_CLIPS+('Speedwalk','Jog')):
    n,fps=struct.unpack_from('<If',bank,offset)
    offset+=8
    q=[]
    for k in range(n):
        row=[]
        for j in ids:
            x,y,z,w=struct.unpack_from('<4f',bank,offset)
            offset+=16
            row.append(local[j].inverted()@Quaternion((w,x,y,z)))
        q.append(row)
    y=struct.unpack_from(f'<{n}f',bank,offset)
    offset+=4*n
    clips.append((q,y))
    act=bpy.data.actions.new('RR • '+label)
    act.use_fake_user=True
    target.animation_data.action=act
    last={}
    for k,row in enumerate(q):
        for j,r in zip(ids,row):
            p=target.pose.bones[f'Joint {j}']
            if j in last:r.make_compatible(last[j])
            last[j]=r.copy()
            p.rotation_quaternion=r
            p.keyframe_insert('rotation_quaternion',frame=k,group=p.name)
        target.location.z=y[k]
        target.keyframe_insert('location',index=2,frame=k)
assert offset==len(bank)
# A scrub preview of the same phase shared by adjacent gaits, before runtime steering.
transition = bpy.data.actions.new('Preview • Walk to sprint')
transition.use_fake_user = True
target.animation_data.action = transition
order = [1,12,13,2,3]
for k in range(321):
    pair = min(k//80,3)
    t = k/80-pair
    w = t*t*(3-2*t)
    frame = k%80
    qa,ya = clips[order[pair]]
    qb,yb = clips[order[pair+1]]
    for j,ra,rb in zip(ids,qa[frame],qb[frame]):
        p = target.pose.bones[f'Joint {j}']
        r = ra.slerp(rb,w)
        if k:
            r.make_compatible(last[j])
        last[j]=r.copy()
        p.rotation_quaternion=r
        p.keyframe_insert('rotation_quaternion',frame=k,group=p.name)
    target.location.z = ya[frame]*(1-w)+yb[frame]*w
    target.keyframe_insert('location',index=2,frame=k)


target.animation_data.action=bpy.data.actions['RR • Run']
scene.frame_start=0
scene.frame_end=79
scene.frame_set(0)
bpy.ops.object.select_all(action='DESELECT')
target.select_set(True)
bpy.context.view_layer.objects.active=target
for screen in bpy.data.screens:
    for area in screen.areas:
        if area.type=='VIEW_3D':
            v=area.spaces.active
            v.region_3d.view_location=(0,0,.53)
            v.region_3d.view_distance=3.9
            v.region_3d.view_rotation=Quaternion((1,0,0),1.42)@Quaternion((0,0,1),.35)
            v.region_3d.view_perspective='ORTHO'
            v.clip_start=.001
            v.shading.type='SOLID'
            v.shading.color_type='TEXTURE'
            v.overlay.show_overlays=False
bpy.data.texts.new('READ ME • Soap Shoes').write((folder/'Credits.txt').read_text()+'\nUse the Action Editor on Riders Sonic. RR actions use 60 samples/s. Preview the five locomotion loops at 0–79, with key 80 closing the loop. The study at left uses a retimed Run copy. Runtime adds ground height and directional corrections. See Rebuild.ps1 and Export.ps1 beside the project.')
bpy.ops.file.pack_all()
bpy.context.preferences.filepaths.save_version=0
bpy.ops.wm.save_as_mainfile(filepath=str(output.resolve()))
