"""Blender background bake. Preserve the modern bank's sample count, stride clock and boost slots."""
import sys, struct
from pathlib import Path
import bpy
import numpy as np
from mathutils import Matrix, Vector, Quaternion
sys.path.insert(0, str(Path(__file__).resolve().parent))
from bake_shadow_shoes import BONES, load_skeleton
import align_shadow_skate

model, modern, out = map(Path, sys.argv[sys.argv.index('--')+1:][:3])
signature, parents, binds = load_skeleton(model.read_bytes())
rest = list(map(Matrix, binds))
bones = sorted(BONES)
data = bytearray(modern.read_bytes())
assert signature == 0x1D2D669A and data[:37] == struct.pack('<4sIII21B', b'RSK2', signature, 21, 12, *bones)
scene = bpy.context.scene
src = scene.objects['Sonic']
names = {int(p.name[:3]):p.name for p in src.pose.bones}
assert len(names) == 62
axes = Matrix(((0,-1,0),(0,0,1),(-1,0,0)))
limbs = {31:(37,38),32:(38,39),41:(56,57),42:(57,58),
         60:(17,19),61:(19,23),65:(7,9),66:(9,13)}
local = [(rest[p].inverted() @ m if p >= 0 else m).to_quaternion() for p,m in zip(parents,rest)]
def sample(t):
    scene.frame_set(int(t),subframe=t-int(t))
    rig = src.evaluated_get(bpy.context.evaluated_depsgraph_get())
    pts = {i:axes @ (rig.matrix_world @ rig.pose.bones[name].head) for i,name in names.items()}
    def aim(i,a,b):
        return (rest[i+1].translation-rest[i].translation).rotation_difference(pts[b]-pts[a])
    world = []
    q = []
    for i,p in enumerate(parents):
        parent = world[p] if p>=0 else Quaternion()
        r = local[i]
        delta = None
        if i in limbs:
            delta = aim(i,*limbs[i])
        elif i in (62,67):
            a = 24 if i==62 else 14
            toe = pts[a+1]-pts[a]
            delta = Quaternion((1,0,0), -np.arctan2(toe.y,toe.z))
        elif i in (4,6,7,8):
            delta = Vector((0,1,0)).rotation_difference(pts[34]-pts[2])
        elif i == 9:
            delta = Vector((0,0,1)).rotation_difference(pts[45]-pts[44])
        if delta is not None:
            r = (parent.inverted() @ delta @ rest[i].to_quaternion()).normalized()
        world.append(parent @ r)
        if i in bones:
            q.append([r.x,r.y,r.z,r.w])
    return q,pts[2].y

def bake(slot,number):
    action = next(a for a in bpy.data.actions if a.name.startswith(f'{number:03} -'))
    src.animation_data.action = action
    lo,hi = action.frame_range
    offset = 37
    for i in range(slot+1):
        n,fps = struct.unpack_from('<If',data,offset)
        offset += 8
        if i!=slot:
            offset += n*340
    assert n==81 and fps==60
    q,y = zip(*(sample(lo+(hi-lo)*k/(n-1)) for k in range(n)))
    y = np.array(y)
    y -= np.linspace(0,y[-1]-y[0],n)
    y = .098*(y-y[:-1].mean())
    data[offset:offset+n*340] = np.asarray(q,'<f4').tobytes()+y.astype('<f4').tobytes()
    print(action.name,n,y.min(),y.max())
# Insert the intermediate gaits after the original 12 entries.
data[12] = 14
data.extend((struct.pack('<If',81,60.) + bytes(81*340))*2)
for slot,number in [(1,6),(12,7),(13,8),(2,9),(3,10)]:
    bake(slot,number)
tmp = out.with_suffix('.raw')
# Use the original modern dash as reference, including for the new sprint.
reference = modern.read_bytes()
at = 37+8+161*340+2*(8+81*340)
data[12] = 15
data.extend(reference[at:at+8+81*340])
tmp.write_bytes(data)
align_shadow_skate.main(tmp,model,out,14,(1,2,3,12,13))
tmp.unlink()
data = bytearray(out.read_bytes()[:-(8+81*340)])
data[12] = 14

def tracks(bank,slot):
    offset = 37
    for i in range(slot+1):
        n,fps = struct.unpack_from('<If',bank,offset)
        offset += 8
        if i!=slot:
            offset += n*340
    return (np.frombuffer(bank,'<f4',n*84,offset).reshape(n,21,4),
            np.frombuffer(bank,'<f4',n,offset+n*336))

for slot in (1,12,13,2,3):
    q,y = tracks(data,slot)
    modern_q,modern_y = tracks(reference,{12:1,13:2}.get(slot,slot))
    # Keep modern hand carriage, blend the faster upper body further toward
    # modern dash. Never change the directional or aerial boost samples.
    weight = np.array([(.48 if i<60 else .23) if slot==3 else
                       (.30 if i<60 else .10) for i in bones])[None,:,None]
    q[:] = (1-weight)*q + weight*modern_q*np.where((q*modern_q).sum(-1,keepdims=True)<0,-1,1)
    q[:] /= np.linalg.norm(q,axis=-1,keepdims=True)
    y[:] = .72*y + .28*modern_y
    # Mild circular smoothing, including the last-to-first interval.
    for _ in range(3):
        a = q[:-1].copy()
        q[:-1] = .5*a
        for shift in [-1,1]:
            neighbor = np.roll(a,shift,axis=0)
            q[:-1] += .25*neighbor*np.where((neighbor*a).sum(-1,keepdims=True)<0,-1,1)
        q[:-1] /= np.linalg.norm(q[:-1],axis=-1,keepdims=True)
    q[-1],y[-1] = q[0],y[0]
    print(slot,'peak angular step',np.degrees(2*np.arccos(np.clip(abs((q[1:]*q[:-1]).sum(-1)).min(),0,1))))
out.write_bytes(data)
