"""Adds the transformation clip (last clip) to flight.rrflight from MysticOtaku's "Super Sonic Colors: Ultimate" (Godot files):
   python add_change.py <characters/player_Sonic folder> <flight.rrflight>   (numpy, zstandard)"""
import struct,sys
import numpy as np
from godot import load
from convert import turn as Q, quat
def skel(path):
    b=load(path)[1][-1][2]['_bundled'];names,var,n=b['names'],b['variants'],b['nodes'];o=0;res=[]
    for _ in range(b['node_count']):
        o+=5;pc=n[o];o+=1;pr={}
        for _ in range(pc): pr[names[n[o]]]=var[n[o+1]];o+=2
        o+=1+n[o]
        if 'bones/0/name' in pr: res.append(pr)
    p=max(res,key=len);out=[];i=0
    while f'bones/{i}/name' in p:
        t=np.array(p[f'bones/{i}/rest']);out.append((p[f'bones/{i}/name'],p[f'bones/{i}/parent'],t[:9].reshape(3,3),t[9:]));i+=1
    return out
class Anim:
    def __init__(s,path,sk):
        d=load(path)[1][-1][2];s.length=d.get('length',1);s.loop=d.get('loop',False);s.sk=sk;s.tr={}
        i=0
        while f'tracks/{i}/type' in d:
            if d[f'tracks/{i}/type']=='transform': s.tr[str(d[f'tracks/{i}/path']).split(':')[-1]]=np.array(d[f'tracks/{i}/keys']).reshape(-1,12)
            i+=1
    def world(s,t):
        W=[]
        for nm,pa,B,o in s.sk:
            M=np.eye(4);M[:3,:3]=B;M[:3,3]=o
            k=s.tr.get(nm)
            if k is not None and len(k):
                j=np.searchsorted(k[:,0],t);a=k[max(j-1,0)];b=k[min(j,len(k)-1)];u=0 if b[0]==a[0] else np.clip((t-a[0])/(b[0]-a[0]),0,1)
                qa,qb=a[5:9],b[5:9]*(1 if a[5:9]@b[5:9]>=0 else -1);P=np.eye(4);P[:3,:3]=Q(qa+(qb-qa)*u)@np.diag(a[9:]+(b[9:]-a[9:])*u);P[:3,3]=a[2:5]+(b[2:5]-a[2:5])*u;M=M@P
            W.append(W[pa]@M if pa>=0 else M)
        return {s.sk[i][0]:W[i] for i in range(len(W))}
def main(folder,path):
    sk=skel(folder+'/chr_Sonic_SD.tscn.converted.res');I=Anim(folder+'/animations/sn_idle_loop.anim',sk).world(0);a=Anim(folder+'/animations/sn_change_ssn_s.anim',sk)
    turnof=lambda W,b:W[b][:3,:3]/np.linalg.norm(W[b][:3,:3],axis=0)
    rows=[];n=int(round(a.length*60))+1;unit=lambda v:v/np.linalg.norm(v)
    for f in range(n):
        W=a.world(min(f/60,a.length));d=lambda b:list(quat(turnof(W,b)@turnof(I,b).T));at=lambda b:W[b][:3,3];r=[0,0,0]
        for b in('Hips','Spine','Spine1','Head'): r+=d(b)
        for s in 'LR': r+=d('Shoulder_'+s)+[0,0,0,1]
        for s in 'LR': r+=[*unit(at('ForeArm_'+s)-at('UpperArm_'+s)),*unit(at('Hand_'+s)-at('ForeArm_'+s))]
        for s in 'LR': r+=[*unit(at('Calf_'+s)-at('Thigh_'+s)),*unit(at('Foot_'+s)-at('Calf_'+s)),*unit(at('Toe_'+s)-at('Foot_'+s))]
        rows.append(r)
    b=open(path,'rb').read();clips,per=struct.unpack_from('<2I',b,4);pos=12
    for _ in range(min(clips,8)): pos+=8+struct.unpack_from('<I',b,pos)[0]*per*4
    open(path,'wb').write(b[:4]+struct.pack('<2I',9,per)+b[12:pos]+struct.pack('<If',n,60.0)+np.array(rows,'<f4').tobytes());print(n,'frames')
if __name__=='__main__': main(*sys.argv[1:])
