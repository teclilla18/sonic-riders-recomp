# super-sonic/emeralds.rrgems (gems.py) -> ability-card.png, the "Chaos Emeralds" picture of the ability list (128 x 128)
#   python ability_card.py <emeralds.rrgems> <ability-card.png> [green]   (green: that one alone, large: Shadow's chaos/ability-card.png)
import sys,struct,math
import numpy as np
from PIL import Image,ImageFilter
src,out=sys.argv[1:3]; one=len(sys.argv)>3; b=open(src,'rb').read(); assert b[:4]==b'RGM2'
n=struct.unpack_from('<I',b,4)[0]; rgb=np.frombuffer(b,'<f4',21,8).reshape(7,3); v=np.frombuffer(b,'<f4',8*n,92).reshape(-1,8)
S=128*6; img=np.zeros((S,S,4)); z=np.full((S,S),-1e9)
order=[(47,42),(80,42),(31,61),(63.5,61),(96,61),(47,80),(80,80)]  # clear of the name above and the bar below
L=np.array([-.45,.62,.64]); L/=np.linalg.norm(L); H=np.array([-.25,.45,.86]); H/=np.linalg.norm(H)
if one: g=int(np.argmax(rgb[:,1]-rgb[:,0]-rgb[:,2])); order=[(63.5,66) if k==g else None for k in range(7)]
for k,at in enumerate(order):
    if at is None: continue
    cx,cy=at
    a=.35+.5*k; t=.32; R=np.array([[1,0,0],[0,math.cos(t),-math.sin(t)],[0,math.sin(t),math.cos(t)]])@np.array([[math.cos(a),0,math.sin(a)],[0,1,0],[-math.sin(a),0,math.cos(a)]])
    P=v[:,:3]@R.T; N=v[:,3:6]@R.T; size=(70 if one else 28 if np.ptp(v[:,0])>=np.ptp(v[:,1]) else 21)*6; X=cx*6+P[:,0]*size; Y=cy*6-P[:,1]*size
    for i in range(0,n,3):
        nn=N[i]
        if nn[2]<=0: continue
        x,y=X[i:i+3],Y[i:i+3]; x0,x1=int(max(0,x.min())),int(min(S-1,x.max()+1)); y0,y1=int(max(0,y.min())),int(min(S-1,y.max()+1))
        d=(x[1]-x[0])*(y[2]-y[0])-(x[2]-x[0])*(y[1]-y[0])
        if abs(d)<1e-6 or x1<x0 or y1<y0: continue
        gx,gy=np.meshgrid(np.arange(x0,x1+1),np.arange(y0,y1+1))
        w1=((gx-x[0])*(y[2]-y[0])-(x[2]-x[0])*(gy-y[0]))/d; w2=((x[1]-x[0])*(gy-y[0])-(gx-x[0])*(y[1]-y[0]))/d; w0=1-w1-w2
        zz=w0*P[i,2]+w1*P[i+1,2]+w2*P[i+2,2]; m=(w0>=-.002)&(w1>=-.002)&(w2>=-.002)&(zz>z[y0:y1+1,x0:x1+1])
        col=np.clip(rgb[k]*(.42+.75*max(0,nn@L))+.85*max(0,nn@H)**26,0,1)
        z[y0:y1+1,x0:x1+1][m]=zz[m]; img[y0:y1+1,x0:x1+1][m]=[*col,1]
    z[:]=-1e9
im=Image.fromarray((img*255).astype('uint8'),'RGBA')
al=im.split()[3]; edge=Image.new('RGBA',im.size,(24,34,80,255)); edge.putalpha(al.filter(ImageFilter.MaxFilter(9)))
edge.alpha_composite(im); edge.resize((128,128),Image.LANCZOS).save(out,optimize=True)
