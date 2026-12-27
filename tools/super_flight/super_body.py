# Blender: DrewsDigitalDesigns' "Super Sonic (Sonic Riders)" -> super-sonic/body.rrbody. The model stands on the game's own
# 71-joint racer skeleton, so it takes any pose of ours. Left out: the hands (six whole shapes a side), the legs and the
# shoes; those stay the player's own.   blender -b -P super_body.py -- <model.fbx> <out.rrbody>
# "RSB1", u32 textures, u32 vertices; per texture u32 w h, u32 first, u32 count, RGBA; per vertex pos3 nrm3 uv2 weight4 (f32) joint4 (u8)
import bpy,mathutils,sys,struct,os
src,out=sys.argv[-2:]
bpy.ops.wm.read_factory_settings(use_empty=True);bpy.ops.import_scene.fbx(filepath=src)
KEEP={13,14,15,17,18,27,29,30,31,33,34,37,39,40,41,42,43,44,45,46,47,49,50,53,54}
part={0:[],1:[]}
for o in bpy.data.objects:
    if o.type!='MESH' or int(o.name.split('_')[-1]) not in KEEP: continue
    me=o.data;me.calc_loop_triangles();M=o.matrix_world;N=M.to_3x3().inverted().transposed();uv=me.uv_layers[0].data if me.uv_layers else None
    name=[int(g.name.split('_')[-1]) for g in o.vertex_groups]; tex=1 if me.materials[0].name.endswith('_0') else 0
    for t in me.loop_triangles:
        for li,vi in zip(t.loops,t.vertices):
            v=me.vertices[vi];p=M@v.co;n=(N@me.corner_normals[li].vector).normalized();u=uv[li].uv if uv else mathutils.Vector((.5+.45*n.x,.5+.45*n.z))  # the lenses: a reflection map
            g=sorted(((e.weight,name[e.group]) for e in v.groups if e.weight>0),reverse=True)[:4];s=sum(w for w,_ in g) or 1;g=[(w/s,j) for w,j in g]+[(0,0)]*(4-len(g))
            part[tex].append(struct.pack('<12f4B',p.x,p.z,-p.y,n.x,n.z,-n.y,u.x,1-u.y,*[w for w,_ in g],*[j for _,j in g]))
d=os.path.dirname(src);blob=b'';first=0
for k,f in enumerate(('ssn_00.png','sps_b.png')):
    im=bpy.data.images.load(os.path.join(d,f));im.colorspace_settings.name='Non-Color';w,h=im.size;px=list(im.pixels);rows=[px[r*w*4:(r+1)*w*4] for r in range(h)][::-1]
    blob+=struct.pack('<4I',w,h,first,len(part[k]))+bytes(min(255,max(0,round(x*255))) for r in rows for x in r);first+=len(part[k])
open(out,'wb').write(b'RSB1'+struct.pack('<2I',2,first)+blob+b''.join(part[0]+part[1]));print('OUT',first,'vertices')
