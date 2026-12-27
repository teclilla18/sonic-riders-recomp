import bpy,sys,json
from mathutils import Vector
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.fbx(filepath=sys.argv[-2]);out=sys.argv[-1]
s=bpy.context.scene;arm=[o for o in bpy.data.objects if o.type=='ARMATURE'][0]
key=[1,2,3,6,7,8,9,10,11,12,14,15,18,22,24,25,26,27,30,35,36,37,38,41,46,47,48,49,52,53,56,57,58,59,62,63,66,67,70]
B={int(b.name[:3]):b.name for b in arm.data.bones if not b.name.endswith('_end')}
data={}
for f in range(1,33):
    s.frame_set(f);data[f]={i:[list(r) for r in (arm.matrix_world@arm.pose.bones[n].matrix)] for i,n in B.items()}
rest={i:[list(r) for r in (arm.matrix_world@arm.data.bones[n].matrix_local)] for i,n in B.items()}
json.dump({'frames':data,'rest':rest,'parent':{i:(int(arm.data.bones[n].parent.name[:3]) if arm.data.bones[n].parent else -1) for i,n in B.items()}},open(out+'.json','w'))
for i in B: print('P',i,data[1][i] and [round(data[1][i][k][3]*1000,1) for k in range(3)],'mv',round(max((Vector([data[f][i][k][3] for k in range(3)])-Vector([data[1][i][k][3] for k in range(3)])).length for f in data)*1000,1))
ms=[o for o in bpy.data.objects if o.type=='MESH']
cam=bpy.data.objects.new('c',bpy.data.cameras.new('c'));s.collection.objects.link(cam);s.camera=cam;cam.data.type='ORTHO';cam.data.clip_start=.0001
s.render.engine='BLENDER_WORKBENCH';s.display.shading.light='STUDIO';s.display.shading.color_type='RANDOM';s.render.resolution_x=s.render.resolution_y=420
for f in (1,16):
    s.frame_set(f);bpy.context.view_layer.update();dg=bpy.context.evaluated_depsgraph_get()
    ps=[o.evaluated_get(dg).matrix_world@Vector(c) for o in ms for c in o.evaluated_get(dg).bound_box];lo=Vector([min(p[k] for p in ps) for k in range(3)]);hi=Vector([max(p[k] for p in ps) for k in range(3)]);c=(lo+hi)/2;r=max(hi-lo)
    for n,d in (('y',Vector((0,-1,0))),('x',Vector((1,0,0)))):
        cam.location=c+d*r*3;cam.rotation_euler=(-d).to_track_quat('-Z','Y').to_euler();cam.data.ortho_scale=r*1.15
        s.render.filepath=f'{out}_{n}{f}.png';bpy.ops.render.render(write_still=True)
