"""Blaze on her Running Gear from DarkyBenji's "Blazy Mix" (a Sonic Adventure 2 skin; its files stay on this machine).
  python tools/blazy_mix.py <the mod's BlazeTheCat_OverSonic/gd_pc> <characters/Blaze/shoes-body.rest> <out folder>
Writes for characters/Blaze/running-shoes/:
  character.glb    her model, turned to the game's axes and bound with its arms out as the game's bodies are, with the mod's pictures
  motion-map.ini   which joint of the racer skeleton every one of her 62 joints follows
  skate.rrskate    her own fourteen running clips (rr_anim.c run_set_ready) from the mod's motions: turns against that pose on the
                   21 joints the game blends, and the hips' height over the road, measured on her soles"""
import io, json, os, struct, sys
import numpy as np
from PIL import Image
from sa2_model import M, tree, worlds, mesh, pak, prs, motions, load, pose
MOD, REST_FILE, OUT = sys.argv[1:4]
os.makedirs(OUT, exist_ok=True)


def read(name):
    return prs(open(os.path.join(MOD, name + ".prs"), "rb").read())


def pictures(q):
    F = pak(os.path.join(MOD, 'PRS', q + '.pak'));d=F[q+'.inf'];return [np.asarray(Image.open(io.BytesIO(F[d[i*60:i*60+28].split(b'\0')[0].decode()+'.dds'])).convert('RGBA')) for i in range(len(d)//60)]
class Fig:
    def __init__(s,mdl='sonicmdl',k=0,tex='sonictex'):
        s.m=M(read(mdl));s.T=tree(s.m,s.m.table()[k]);s.V,s.tr,s.W0=mesh(s.m,s.T);s.tex=pictures(tex);n=len(s.T)
        s.P=np.array([v[0] for v in s.V]);s.Wt=np.zeros((len(s.V),n))
        for i,v in enumerate(s.V):
            for a,w in v[2]: s.Wt[i,a]+=w
        s.Wt/=np.maximum(s.Wt.sum(1,keepdims=True),1e-6);s.inv=[np.linalg.inv(w) for w in s.W0]
    def skin(s,W):
        A=np.array([w@i for w,i in zip(W,s.inv)]);h=np.c_[s.P,np.ones(len(s.P))];return np.einsum('va,aij,vj->vi',s.Wt,A,h)[:,:3]


REST=np.frombuffer(open(REST_FILE, 'rb').read(),'>f4').reshape(71,3,4)
Rr=[]
for m in REST: h=np.eye(4);h[:3]=m;Rr.append(np.linalg.inv(h))
Rr=np.array(Rr)
PAR={4:3,5:3,6:5,7:6,8:7,9:8,30:8,31:30,32:31,33:32,40:8,41:40,42:41,43:42,60:5,61:60,62:61,63:62,65:5,66:65,67:66,68:67}
BONES=[4,6,7,8,9,30,31,32,33,40,41,42,43,60,61,62,63,65,66,67,68]
C=np.array([[0,0,-1],[0,1,0],[-1,0,0]],float)   # their front -x, up y, her left +z -> the game's front z, up y, her left -x (as it is drawn)
S=0.111
# her joints: (first, second, end) of each limb; A = the game's +x side
LIMB={'armA':(56,58,60,31),'armB':(37,39,41,41),'legA':(7,9,13,60),'legB':(17,19,23,65)}
def ft(a,b):
    a=a/np.linalg.norm(a);b=b/np.linalg.norm(b);v=np.cross(a,b);c=a@b
    if c<-.9999: return np.diag([1,-1,-1.])
    K=np.array([[0,-v[2],v[1]],[v[2],0,-v[0]],[-v[1],v[0],0]]);return np.eye(3)+K+K@K/(1+c)
def quat(m):
    u,_,v=np.linalg.svd(m);m=u@v;K=np.array([[m[0,0]-m[1,1]-m[2,2],0,0,0],[m[1,0]+m[0,1],m[1,1]-m[0,0]-m[2,2],0,0],[m[2,0]+m[0,2],m[2,1]+m[1,2],m[2,2]-m[0,0]-m[1,1],0],[m[2,1]-m[1,2],m[0,2]-m[2,0],m[1,0]-m[0,1],np.trace(m)]])/3
    q=np.linalg.eigh(K)[1][:,3];return q if q[3]>=0 else -q
f=Fig();T=f.T;n=len(T)
def toR(W): # world matrices in the game's axes (mirrored: turns conjugated)
    o=[]
    for w in W: m=np.eye(4);m[:3,:3]=C@w[:3,:3]@C.T;m[:3,3]=C@w[:3,3]*S;o.append(m)
    return np.array(o)
B=toR(f.W0);loc=[np.linalg.inv(B[t['par']])@B[i] if t['par']>=0 else B[i] for i,t in enumerate(T)]
rp=lambda i:Rr[i][:3,3]
def tpose():
    W=[None]*n;turn={}
    for i,t in enumerate(T):
        W[i]=W[t['par']]@loc[i] if t['par']>=0 else B[i].copy()
        for L,(a,b,e,r) in LIMB.items():
            nx={a:a+1,a+1:b,b:e}.get(i)
            if i in(a,a+1,b):
                d=rp(r+1)-rp(r) if i!=b else rp(r+2)-rp(r+1)
                # where the next joint would be
                q=W[i].copy();j=nx;chain=[]
                while j!=i: chain.append(j);j=T[j]['par']
                for j in reversed(chain): q=q@loc[j]
                Q=ft(q[:3,3]-W[i][:3,3],d);W[i][:3,:3]=Q@W[i][:3,:3]
            if L[:3]=='leg' and i==e: W[i][:3,:3]=B[i][:3,:3]                       # the feet as they stand
            if L[:3]=='arm' and i==e: # the hand goes on along the forearm
                W[i][:3,:3]=ft(B[i][:3,3]-B[b][:3,3],rp(r+2)-rp(r+1))@B[i][:3,:3]
    return np.array(W)
WT=tpose();WT[0][:3,3]=rp(4)   # her first joint lies on the ground; the game puts a model's first joint on the skeleton's hips
RT=WT[:,:3,:3]/np.linalg.norm(WT[:,:3,0],axis=1)[:,None,None]
def eyes():                                                            # her pupils as the mod's motions hold them (the bare model looks down), turned out a little
    m,Mm=motions(read('blcommtn'));nf,ty,inp,ch=load(m,*Mm[0]);W=toR(worlds(T,pose(T,ch,0)))
    for i in(51,53):
        p=T[i]['par'];WT[i]=WT[p]@np.linalg.inv(W[p])@W[i];side=np.sign(np.mean([(WT[i]@np.linalg.inv(B[i])@np.append(C@v*S,1))[0] for v in f.P[f.Wt[:,i]>.5]]))
        g=np.radians(9*side);t=WT[i][:3,3].copy();WT[i][:3,:3]=np.array([[np.cos(g),0,np.sin(g)],[0,1,0],[-np.sin(g),0,np.cos(g)]])@WT[i][:3,:3];WT[i][:3,3]=t
def deltas(W):
    R=W[:,:3,:3]/np.linalg.norm(W[:,:3,0],axis=1)[:,None,None];D=lambda i:R[i]@RT[i].T;d={4:D(4),6:D(32),7:D(32),8:D(33),9:D(44),30:D(33),40:D(33)};P=lambda i:W[i][:3,3];Q=lambda i:WT[i][:3,3]
    for L,(a,b,e,r) in LIMB.items():
        x=D(a);d[r]=ft(x@(Q(b)-Q(a)),P(b)-P(a))@x;x=D(b);d[r+1]=ft(x@(Q(e)-Q(b)),P(e)-P(b))@x;d[r+2]=D(e)
        if L[:3]=='leg': d[r+3]=D(e+1)
    return d
def locals_(d,extra=None):
    RW={3:Rr[3][:3,:3],5:None};out=[]
    if extra is not None: d={k:extra@v for k,v in d.items()}
    pel=d[4];RW[5]=Rr[5][:3,:3]                                                       # node 5 (the hips' second joint) stays at rest
    for b in range(4,69):
        if b in d: RW[b]=d[b]@Rr[b][:3,:3]
    for b in BONES: out.append(quat(RW[PAR[b]].T@RW[b]))
    return np.array(out)
c,Cc=motions(read('blcommtn'))
def sample(mid,times):
    nf,ty,inp,ch=load(c,*Cc[mid]);return [toR(worlds(T,pose(T,ch,t*(nf-1)))) for t in times]
def stride(mid,N=80):
    Ws=sample(mid,np.arange(N)/N);z=np.array([w[13][2,3]-w[23][2,3] for w in Ws]);F=np.fft.fft(z);k=1+int(np.argmax(np.abs(F[1:6])));ph=np.angle(F[k])
    return k,ph,z
eyes();RT=WT[:,:3,:3]/np.linalg.norm(WT[:,:3,0],axis=1)[:,None,None]

# ---- clips
N=80
def gait(mid,ref=-1.55):
    k,ph,z=stride(mid);sh=(ref-ph)/(2*np.pi*k);t=(np.arange(N+1)/N+sh)
    return sample(mid,(t%1.0))
RISE=[]
def rows(Ws,extra=None,up=0,look=None):
    """up: her upper body straightened by so many degrees about the hips (the mod's own camera looks down on its flat run);
    look: her head's pitch on average, degrees down"""
    RISE.append(np.array([w[4][1,3]-B[4][1,3] for w in Ws]));D=[deltas(w) for w in Ws]
    if up:
        for d in D:
            d[4]=rot('x',-.35*up)@d[4]
            for k in(6,7,8,9,30,31,32,33,40,41,42,43): d[k]=rot('x',-up)@d[k]
    if look is not None:
        mean=np.mean([np.degrees(np.arctan2(d[9][2,1],d[9][1,1])) for d in D])
        for d in D: d[9]=rot('x',look-mean)@d[9]
    return np.array([locals_(d,extra(i) if extra else None) for i,d in enumerate(D)])
def rot(ax,deg):
    a=np.radians(deg);c,s=np.cos(a),np.sin(a);return {'x':np.array([[1,0,0],[0,c,-s],[0,s,c]]),'z':np.array([[c,-s,0],[s,c,0],[0,0,1]]),'y':np.array([[c,0,s],[0,1,0],[-s,0,c]])}[ax]
def loop(mid,n): return sample(mid,np.arange(n+1)/n)
def once(mid,n): return sample(mid,np.arange(n)/(n-1))
walk,fast,jog,run,dash=(gait(m) for m in(6,7,8,9,10));low=lambda e:(lambda i:e)
CL=[rows(loop(0,160)),rows(walk),rows(run,None,14,4),rows(dash,None,26,4),rows(dash,None,22,4),rows(dash,low(rot('z',14)),22,4),rows(dash,low(rot('z',-14)),22,4),
    rows(loop(18,24)),rows(loop(77,24)),rows(loop(15,24)),rows(loop(11,22)),rows(once(16,20)),rows(fast),rows(jog,None,6,4)]
# ---- model in the T pose
A=np.array([w@np.linalg.inv(b) for w,b in zip(WT,B)]);h=np.c_[f.P@C.T*S,np.ones(len(f.P))];P=np.einsum('va,aij,vj->vi',f.Wt,A,h)[:,:3]
nr=np.array([v[1] for v in f.V])@C.T;Nn=np.einsum('va,aij,vj->vi',f.Wt,A[:,:3,:3],nr);Nn/=np.maximum(np.linalg.norm(Nn,axis=1,keepdims=True),1e-6)
V=[];ix={};prim={}
for t,x,dif,fl in f.tr:
    l=prim.setdefault((x,bool(fl&0x40)),[])
    for a,uv in t:
        k=(a,uv)
        if k not in ix: ix[k]=len(V);V.append(k)
        l.append(ix[k])
print('prims',{k:len(v)//3 for k,v in prim.items()})
va=np.array([a for a,_ in V]);uv=np.array([u for _,u in V]);W4=np.zeros((len(V),4));J4=np.zeros((len(V),4),int)
for i,a in enumerate(va): o=np.argsort(-f.Wt[a])[:4];J4[i]=o;W4[i]=f.Wt[a][o]/f.Wt[a][o].sum()
bv=[];acc=[];buf=b''
def put(b,**k):
    global buf
    bv.append(dict(buffer=0,byteOffset=len(buf),byteLength=len(b)));buf+=b+b'\0'*(-len(b)%4)
    if k: acc.append(dict(bufferView=len(bv)-1,**k));return len(acc)-1
    return len(bv)-1
F3=dict(componentType=5126,type='VEC3',count=len(V));at=dict(POSITION=put(P[va].astype('<f4').tobytes(),min=P.min(0).tolist(),max=P.max(0).tolist(),**F3),NORMAL=put(Nn[va].astype('<f4').tobytes(),**F3),TEXCOORD_0=put(uv.astype('<f4').tobytes(),componentType=5126,type='VEC2',count=len(V)),
  JOINTS_0=put(J4.astype('<u2').tobytes(),componentType=5123,type='VEC4',count=len(V)),WEIGHTS_0=put(W4.astype('<f4').tobytes(),componentType=5126,type='VEC4',count=len(V)))
WTn=[np.array(w) for w in WT]
for w in WTn: w[:3,:3]/=np.linalg.norm(w[:3,0])
ib=np.array([np.linalg.inv(w).T for w in WTn]);sk=put(ib.astype('<f4').tobytes(),componentType=5126,type='MAT4',count=n)
imgs=[];mats=[];pr=[]
for (x,env),l in prim.items():
    im=Image.fromarray(f.tex[x]);b=io.BytesIO();
    if env: im=Image.new('RGBA',(8,8),tuple(int(q) for q in f.tex[x].reshape(-1,4).mean(0)[:3])+(255,))
    im.save(b,'PNG');imgs.append(dict(bufferView=put(b.getvalue()),mimeType='image/png'));mats.append(dict(name=f'tex{x}',pbrMetallicRoughness=dict(baseColorTexture=dict(index=len(imgs)-1),metallicFactor=0)))
    pr.append(dict(attributes=at,indices=put(np.array(l,'<u4').tobytes(),componentType=5125,type='SCALAR',count=len(l)),material=len(mats)-1))
nd=[]
for i,t in enumerate(T):
    L=np.linalg.inv(WTn[t['par']])@WTn[i] if t['par']>=0 else WTn[i];d=dict(name=f'n{i}',translation=L[:3,3].tolist(),rotation=quat(L[:3,:3]).tolist());ch=[j for j,q in enumerate(T) if q['par']==i]
    if ch:d['children']=ch
    nd.append(d)
nd.append(dict(name='Blaze',mesh=0,skin=0))
g=dict(asset=dict(version='2.0'),scene=0,scenes=[dict(nodes=[0,n])],nodes=nd,meshes=[dict(primitives=pr)],skins=[dict(joints=list(range(n)),inverseBindMatrices=sk)],textures=[dict(source=i) for i in range(len(imgs))],images=imgs,materials=mats,accessors=acc,bufferViews=bv,buffers=[dict(byteLength=len(buf))])
j=json.dumps(g).encode();j+=b' '*(-len(j)%4);open(OUT+'/character.glb','wb').write(struct.pack('<4s2I',b'glTF',2,28+len(j)+len(buf))+struct.pack('<I4s',len(j),b'JSON')+j+struct.pack('<I4s',len(buf),b'BIN\0')+buf)
FOL={0:4,1:4,2:4,3:4,4:4,5:4,31:6,32:6,33:8,34:8,43:9,44:9,45:9,54:30,55:30,35:40,36:40,26:4,27:4,28:4,29:4,30:4}
for a in range(46,54): FOL[a]=9
for a in range(6,16): FOL[a]=60 if a<9 else 61 if a<13 else 62 if a<14 else 63
for a in range(16,26): FOL[a]=65 if a<19 else 66 if a<23 else 67 if a<24 else 68
for a,b in((56,31),(57,31),(58,32),(59,32),(60,33),(61,33),(37,41),(38,41),(39,42),(40,42),(41,43),(42,43)): FOL[a]=b
open(OUT+'/motion-map.ini','w').write('# every joint takes the turn of a joint of the racer skeleton; its own bone lengths are kept (tools/blazy_mix.py)\n'+''.join('follow = '+' '.join(f'{a}:{FOL[a]}' for a in range(s,min(s+20,n)))+'\n' for s in range(0,n,20))+'follow_bones = own\n'+''.join(f'ruffle = {a} {b}\n' for a,b in((27,8),(28,10),(29,12),(47,6))))
print('box',P.min(0).round(2),P.max(0).round(2),'joint 4 at',WT[4][:3,3].round(3),'rest 4',rp(4).round(3))
def skin(q):
    RW={3:Rr[3][:3,:3],5:Rr[5][:3,:3]}
    for k,b in enumerate(BONES):
        x,yy,z,w=q[k];r=np.array([[1-2*(yy*yy+z*z),2*(x*yy-z*w),2*(x*z+yy*w)],[2*(x*yy+z*w),1-2*(x*x+z*z),2*(yy*z-x*w)],[2*(x*z-yy*w),2*(yy*z+x*w),1-2*(x*x+yy*yy)]]);RW[b]=RW[PAR[b]]@r
    D={b:RW[b]@Rr[b][:3,:3].T for b in BONES};W=[None]*n
    for i,t in enumerate(T):
        m=np.eye(4);m[:3,:3]=D[FOL[i]]@WTn[i][:3,:3];m[:3,3]=WTn[i][:3,3] if t['par']<0 else W[t['par']][:3,3]+D[FOL[t['par']]]@(WTn[i][:3,3]-WTn[t['par']][:3,3]);W[i]=m
    A=np.array([w@np.linalg.inv(b) for w,b in zip(W,WTn)]);return np.einsum('vij,vj->vi',np.tensordot(f.Wt,A,1),PH)[:,:3]
PH=np.c_[P,np.ones(len(P))];SOLE=P[P[:,1]<.12];floor=P[:,1].min()
# the hips over the road: her own rise and fall, set so that the lowest step of a clip stands on it (in the air: at rest height)
VERT=[]
ROOT=WT[0][1,3]-rp(4)[1]          # the game puts her first joint on the skeleton's hips
def smooth(v,n):                  # over a loop
    k=np.hanning(2*n+3)[1:-1];k/=k.sum();w=v[:-1];w=np.convolve(np.r_[w[-n:],w,w[:n]],k,'valid');return np.r_[w,w[:1]]
LEAP=.12                          # of the mod's leap between two steps: at this pace a whole one reads as floating
for i,q in enumerate(CL):
    low_=np.array([skin(x)[:,1].min() for x in q])-ROOT
    if i in(8,9,10): v=np.zeros(len(q))
    elif i in(7,11): v=-low_
    else:
        r=RISE[i];own=r-r.min();gap=own+low_-(own+low_).min();v=-low_+LEAP*gap;v=smooth(v,3 if i else 1)+.012
    VERT.append(v);print('clip',i,'hips %.3f..%.3f'%(v.min(),v.max()),'sole %.3f..%.3f'%((low_+v).min(),(low_+v).max()))
blob=struct.pack('<4I',0x324B5352,0x1D2D669A,21,14)+bytes(BONES)
for i,q in enumerate(CL):
    for b in range(21):
        for k in range(1,len(q)):
            if q[k,b]@q[k-1,b]<0: q[k,b]*=-1
    blob+=struct.pack('<If',len(q),60.)+q.astype('<f4').tobytes()+VERT[i].astype('<f4').tobytes();print(i,len(q),'biggest step %.1f deg'%np.degrees(2*np.arccos(np.clip(np.abs(np.einsum('tbi,tbi->tb',q[1:],q[:-1])).min(),0,1))))
open(OUT+'/skate.rrskate','wb').write(blob)
def skin(q):
    RW={3:Rr[3][:3,:3],5:Rr[5][:3,:3]}
    for k,b in enumerate(BONES):
        x,yy,z,w=q[k];r=np.array([[1-2*(yy*yy+z*z),2*(x*yy-z*w),2*(x*z+yy*w)],[2*(x*yy+z*w),1-2*(x*x+z*z),2*(yy*z-x*w)],[2*(x*z-yy*w),2*(yy*z+x*w),1-2*(x*x+yy*yy)]]);RW[b]=RW[PAR[b]]@r
    D={b:RW[b]@Rr[b][:3,:3].T for b in BONES};W=[None]*n
    for i,t in enumerate(T):
        m=np.eye(4);m[:3,:3]=D[FOL[i]]@WTn[i][:3,:3];m[:3,3]=WTn[i][:3,3] if t['par']<0 else W[t['par']][:3,3]+D[FOL[t['par']]]@(WTn[i][:3,3]-WTn[t['par']][:3,3]);W[i]=m
    A=np.array([w@np.linalg.inv(b) for w,b in zip(W,WTn)]);return np.einsum('vij,vj->vi',np.tensordot(f.Wt,A,1),PH)[:,:3]
PH=np.c_[P,np.ones(len(P))];SOLE=P[P[:,1]<.12];floor=P[:,1].min()
# the hips over the road: her own rise and fall, set so that the lowest step of a clip stands on it (in the air: at rest height)
VERT=[]
ROOT=WT[0][1,3]-rp(4)[1]          # the game puts her first joint on the skeleton's hips
def smooth(v,n):                  # over a loop
    k=np.hanning(2*n+3)[1:-1];k/=k.sum();w=v[:-1];w=np.convolve(np.r_[w[-n:],w,w[:n]],k,'valid');return np.r_[w,w[:1]]
LEAP=.12                          # of the mod's leap between two steps: at this pace a whole one reads as floating
for i,q in enumerate(CL):
    low_=np.array([skin(x)[:,1].min() for x in q])-ROOT
    if i in(8,9,10): v=np.zeros(len(q))
    elif i in(7,11): v=-low_
    else:
        r=RISE[i];own=r-r.min();gap=own+low_-(own+low_).min();v=-low_+LEAP*gap;v=smooth(v,3 if i else 1)+.012
    VERT.append(v);print('clip',i,'hips %.3f..%.3f'%(v.min(),v.max()),'sole %.3f..%.3f'%((low_+v).min(),(low_+v).max()))
blob=struct.pack('<4I',0x324B5352,0x1D2D669A,21,14)+bytes(BONES)
for i,q in enumerate(CL):
    for b in range(21):
        for k in range(1,len(q)):
            if q[k,b]@q[k-1,b]<0: q[k,b]*=-1
    blob+=struct.pack('<If',len(q),60.)+q.astype('<f4').tobytes()+VERT[i].astype('<f4').tobytes();print(i,len(q),'biggest step %.1f deg'%np.degrees(2*np.arccos(np.clip(np.abs(np.einsum('tbi,tbi->tb',q[1:],q[:-1])).min(),0,1))))
open(OUT+'/skate.rrskate','wb').write(blob)
