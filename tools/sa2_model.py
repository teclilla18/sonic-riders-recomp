"""Readers for Sonic Adventure 2 (PC) model mods: PRS files, chunk models, their motions and .pak picture sets.
Used by tools/blazy_mix.py; the files stay on the machine of whoever runs it."""
import struct
import numpy as np


def prs(d):
    o=bytearray();p=0;bits=0;nb=0
    def bit():
        nonlocal p,bits,nb
        if nb==0: bits=d[p];p+=1;nb=8
        b=bits&1;bits>>=1;nb-=1;return b
    while True:
        if bit(): o.append(d[p]);p+=1;continue
        if bit():
            v=d[p]|d[p+1]<<8;p+=2
            if v==0:break
            off=(v>>3)-8192;n=v&7
            if n:n+=2
            else:n=d[p]+1;p+=1
        else:
            n=bit()*2;n+=bit();n+=2;off=d[p]-256;p+=1
        for _ in range(n):o.append(o[off] if off<0 else 0)
    return bytes(o)


class M:
    def __init__(s,d,be=True): s.d=d;s.e='>' if be else '<';s.i={}
    def u(s,o,f='I'): return struct.unpack_from(s.e+f,s.d,o)
    def table(s):
        o=0
        while s.u(o,'i')[0]!=-1: a,b=s.u(o,'iI');s.i[a]=b;o+=8
        return s.i
def tree(m,o,par=-1,out=None):
    out=[] if out is None else out
    while o:
        fl,at,px,py,pz,ax,ay,az,sx,sy,sz,ch,sib=m.u(o,'IIfffiiifffII');i=len(out)
        out.append(dict(ea=o,flags=fl,att=at,pos=(px,py,pz),ang=(ax,ay,az),scl=(sx,sy,sz),par=par))
        if ch: tree(m,ch,i,out)
        o=sib
    return out
def rmat(a,zyx=False):
    x,y,z=[v*2*np.pi/65536 for v in a];c,s=np.cos,np.sin
    X=np.array([[1,0,0],[0,c(x),-s(x)],[0,s(x),c(x)]]);Y=np.array([[c(y),0,s(y)],[0,1,0],[-s(y),0,c(y)]]);Z=np.array([[c(z),-s(z),0],[s(z),c(z),0],[0,0,1]])
    return Z@Y@X if not zyx else Y@X@Z if 0 else X@Y@Z
def local(n,pos=None,ang=None):
    m=np.eye(4);m[:3,:3]=rmat(n['ang'] if ang is None else ang,bool(n['flags']&32))*np.array(n['scl']);m[:3,3]=n['pos'] if pos is None else pos;return m
def worlds(T,poses=None):
    W=[]
    for i,n in enumerate(T):
        L=local(n,*(poses[i] if poses else ()));W.append(W[n['par']]@L if n['par']>=0 else L)
    return W
def mesh(m,T):
    """vertices (bind, model space), weights to nodes, corner lists: (vertex, uv) x3, texture"""
    W=worlds(T);cache={};tris=[];
    st=dict(tex=-1,dif=(255,255,255,255),blend=0);plists={}
    V=[];           # each: pos, nrm, [(node,w)]
    def strips(o,end=None):
        while True:
            h=m.u(o,'H')[0];ty=h&255;fl=h>>8;o+=2
            if ty==255: return
            if ty==0: continue
            if 1<=ty<=5: st['blend']=fl;  
            if ty==4: plists[fl]=o;return
            if ty==5:
                if fl in plists: strips(plists[fl])
                continue
            if 1<=ty<=5: continue
            if 8<=ty<=9: st['tex']=m.u(o,'H')[0]&0x1fff;o+=2;continue
            if 16<=ty<=31:
                sz=m.u(o,'H')[0];
                if ty&1: a=m.u(o+2,'HH');v=a[0]|a[1]<<16; st['dif']=(v>>16&255,v>>8&255,v&255,v>>24)
                o+=2+2*sz;continue
            if 56<=ty<=58: o+=2+2*m.u(o,'H')[0];continue
            if 64<=ty<=75:
                sz=m.u(o,'H')[0];e=o+2+2*sz;hd=m.u(o+2,'H')[0];n=hd&0x3fff;uo=hd>>14;p=o+4
                uvn={0:0,1:1,2:1,3:0,4:1,5:1,6:0,7:1,8:1,9:0,10:2,11:2}[ty-64];k=1023. if ty-64 in(2,5,8,11) else 255.
                for _ in range(n):
                    l=m.u(p,'h')[0];p+=2;c=[]
                    for q in range(abs(l)):
                        ix=m.u(p,'H')[0];p+=2;uv=(0,0)
                        if uvn: uv=tuple(x/k for x in m.u(p,'hh'));p+=4*uvn
                        if 3<=ty-64<=5: p+=6
                        if 6<=ty-64<=8: p+=4
                        if q>=2: p+=2*uo
                        c.append((ix,uv))
                    for q in range(len(c)-2):
                        t=[c[q],c[q+1],c[q+2]]
                        if (q&1)^(l<0): t=[t[1],t[0],t[2]]
                        if all(i in cache for i,_ in t): tris.append((tuple((cache[i],uv) for i,uv in t),st['tex'],st['dif'],fl))
                o=e;continue
            raise Exception('poly %d at %x'%(ty,o))
    for i,n in enumerate(T):
        if not n['att']: continue
        vl,pl=m.u(n['att'],'II');o=vl
        if vl:
            while True:
                h,sz=m.u(o,'I')[0],0;ty=h&255;fl=h>>8&255;sz=h>>16
                if ty==255: break
                if ty==0: o+=4;continue
                ix,cnt=m.u(o+4,'I')[0]&0xffff,m.u(o+4,'I')[0]>>16;p=o+8
                nrm=ty in(33,41,42,43,44,45,46,47); st4=ty in(32,33)
                for k in range(cnt):
                    v=np.array(m.u(p,'fff'));q=p+(16 if st4 else 12);nn=np.zeros(3)
                    if nrm: nn=np.array(m.u(q,'fff'));q+=16 if st4 else 12
                    w=1.;j=ix+k
                    if ty in(35,36,37,38,39,42,43,44,45,46): x=m.u(q,'I')[0];q+=4
                    if ty in(37,44): w=(x>>16)/255.;j=ix+(x&0xffff)
                    P=(W[i]@np.append(v,1))[:3];N=W[i][:3,:3]@nn
                    if ty in(37,44) and fl&3:
                        if j in cache: a=V[cache[j]];a[0]=a[0]+P*w;a[1]=a[1]+N*w;a[2]=a[2]+[(i,w)]
                        else: V.append([P*w,N*w,[(i,w)]]);cache[j]=len(V)-1
                    else: V.append([P*w,N*w,[(i,w)]]);cache[j]=len(V)-1
                    p=q
                o+=4+4*sz
        if pl: strips(pl)
    return V,tris,W
def pak(p):
    d=open(p,'rb').read();n=struct.unpack_from('<I',d,0x39)[0];o=0x3d;R=[]
    for _ in range(n):
        a=struct.unpack_from('<I',d,o)[0];s=d[o+4:o+4+a].decode('latin1');o+=4+a;b=struct.unpack_from('<I',d,o)[0];o+=4+b;z=struct.unpack_from('<I',d,o)[0];o+=8;R.append((s,z))
    F={}
    for s,z in R: F[s.replace('\\','/').split('/')[-1]]=d[o:o+z];o+=z
    return F


def motions(d):
    m=M(d);o=0;R={}
    while True:
        i,n=m.u(o,'HH');p,=m.u(o+4,'I')
        if i==0xffff: break
        R[i]=(n,p);o+=8
    return m,R
def load(m,n,p):
    md,nf,ty,inp=m.u(p,'IIHH');nc=inp&15;st=8*nc;out=[]
    lab=[b for b in range(16) if ty>>b&1]
    for i in range(n):
        q=md+st*i;ptr=m.u(q,'%dI'%nc);cnt=m.u(q+4*nc,'%dI'%nc);c={}
        for b,a,k in zip(lab,ptr,cnt):
            if not a or not k: continue
            if b==1: # angles
                small=True
                c[1]=[(lambda r:(r[0],r[1:]))(m.u(a+8*j,'Hhhh')) for j in range(k)]
                fr=[x[0] for x in c[1]]
                if any(y<=x for x,y in zip(fr,fr[1:])) or max(fr)>nf+2: c[1]=[(lambda r:(r[0],r[1:]))(m.u(a+16*j,'Iiii')) for j in range(k)]
            else: c[b]=[(m.u(a+16*j,'I')[0],m.u(a+16*j+4,'fff')) for j in range(k)]
        out.append(c)
    return nf,ty,inp,out
def samp(keys,t,ang):
    if t<=keys[0][0]: return keys[0][1]
    for (a,x),(b,y) in zip(keys,keys[1:]):
        if a<=t<=b:
            u=(t-a)/(b-a)
            if ang: return tuple(p+(((q-p+32768)%65536)-32768)*u for p,q in zip(x,y))
            return tuple(p+(q-p)*u for p,q in zip(x,y))
    return keys[-1][1]
def pose(T,ch,t): return [(samp(c[0],t,0) if 0 in c else None, samp(c[1],t,1) if 1 in c else None) for c in ch]
