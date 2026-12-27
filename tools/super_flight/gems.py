# Blender: the Unity package "The 7 Chaos Emeralds 2" -> super-sonic/emeralds.rrgems (one gem, its facet lines, a burst of light)
#   blender -b -P gems.py -- <folder with emerald.fbx, white.png, Ring Lines.png> <out>
# "RGM2", u32 vertices, 7 x f32 rgb, vertices pos3 nrm3 uv2, then two 256 x 256 grey pictures: facet lines, burst
import bpy,sys,struct
d,out=sys.argv[-2:]
bpy.ops.wm.read_factory_settings(use_empty=True);bpy.ops.import_scene.fbx(filepath=d+'/emerald.fbx')
RGB=[(0.10,0.24,1.0),(0.10,1.0,0.32),(0.68,0.05,1.0),(1.0,0.12,0.06),(0.12,0.88,1.0),(0.88,0.90,0.96),(1.0,0.74,0.10)]
o=[o for o in bpy.data.objects if o.type=='MESH'][0];me=o.data;me.calc_loop_triangles();M=o.matrix_world;uv=me.uv_layers[0].data
P=[M@v.co for v in me.vertices];lo=[min(p[i] for p in P) for i in range(3)];hi=[max(p[i] for p in P) for i in range(3)];c=[(a+b)/2 for a,b in zip(lo,hi)];s=1/max(b-a for a,b in zip(lo,hi))
v=[]
for t in me.loop_triangles:
    q=[P[i].copy() for i in t.vertices];n=(q[1]-q[0]).cross(q[2]-q[0])
    if n.length<1e-12: continue
    n.normalize();m=(q[0]+q[1]+q[2])/3
    if sum(n[i]*(m[i]-c[i]) for i in range(3))<0: n=-n
    for p,l in zip(q,t.loops):
        x,y,z=((p[i]-c[i])*s for i in range(3));u=uv[l].uv;v+=[x,z,-y,n.x,n.z,-n.y,u.x,1-u.y]
def grey(f,fn):
    im=bpy.data.images.load(d+'/'+f);im.colorspace_settings.name='Non-Color';im.scale(256,256);px=list(im.pixels)
    return bytes(min(255,max(0,round(255*fn(*px[4*(r*256+x):4*(r*256+x)+4])))) for r in range(255,-1,-1) for x in range(256))
data=b'RGM2'+struct.pack('<I21f',len(v)//8,*[x for c3 in RGB for x in c3])+struct.pack('<%df'%len(v),*v)+grey('white.png',lambda r,g,b,a:max(0,(r-.72)/.28))+grey('Ring Lines.png',lambda r,g,b,a:r*a)
open(out,'wb').write(data);print('OUT',len(v)//8,len(data))
