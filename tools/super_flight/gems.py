# bakes Jackal Phantom's seven emeralds to flat coloured triangles: "RGM1", u32 gems; per gem f32 rgb, u32 vertices, f32 x y z nx ny nz
import bpy,sys,struct
from mathutils import Vector
tex,out=sys.argv[-2:]
COL={'b':(0.10,0.30,1.0),'g':(0.05,0.85,0.25),'p':(0.62,0.12,0.95),'r':(1.0,0.08,0.10),'s':(0.25,0.90,1.0),'w':(0.92,0.95,1.0),'y':(1.0,0.85,0.08)}
ms=[o for o in bpy.data.objects if o.type=='MESH']
for o in ms:
    im=[n.image.name for m in o.data.materials if m and m.node_tree for n in m.node_tree.nodes if n.type=='TEX_IMAGE' and n.image]
    print('GEM',o.name,im)
order='bgprswy'; d=bytearray(b'RGM1'+struct.pack('<I',7))
for k,o in enumerate(sorted(ms,key=lambda o:o.name)):
    me=o.data; me.calc_loop_triangles(); M=o.matrix_world.to_3x3()
    ps=[M@v.co for v in me.vertices]; lo=[min(p[i] for p in ps) for i in range(3)];hi=[max(p[i] for p in ps) for i in range(3)]
    c=Vector([(a+b)/2 for a,b in zip(lo,hi)]);s=1/max(b-a for a,b in zip(lo,hi))
    t=[]
    for tr in me.loop_triangles:
        q=[(ps[i]-c)*s for i in tr.vertices]; n=(q[1]-q[0]).cross(q[2]-q[0])
        if n.length<1e-9: continue
        n.normalize()
        if n.dot(sum(q,Vector()))<0: n=-n
        for p in q: t+=[p.x,p.z,-p.y,n.x,n.z,-n.y]
    d+=struct.pack('<3fI',*COL[order[k]],len(t)//6)+struct.pack('<%df'%len(t),*t)
open(out,'wb').write(d);print('OUT',len(d))
