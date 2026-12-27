import struct,zlib,sys
def rscc(b):
    assert b[:4]==b'RSCC'
    mode,bs,total=struct.unpack_from('<3I',b,4); n=total//bs+1
    sz=struct.unpack_from('<%dI'%n,b,16);o=16+4*n;out=b''
    for i,s in enumerate(sz):
        c=b[o:o+s];o+=s
        if mode==2:
            import zstandard; out+=zstandard.ZstdDecompressor().decompress(c,max_output_size=bs)
        elif mode==1: out+=zlib.decompress(c,-15)
        elif mode==3: out+=zlib.decompress(c,31)
        else: raise SystemExit('mode %d'%mode)
    return out,mode,total
class R:
    def __init__(s,b): s.b=b;s.o=0
    def u(s): v,=struct.unpack_from('<I',s.b,s.o);s.o+=4;return v
    def q(s): v,=struct.unpack_from('<Q',s.b,s.o);s.o+=8;return v
    def f(s,n=1):
        v=struct.unpack_from('<%df'%n,s.b,s.o);s.o+=4*n;return v if n>1 else v[0]
    def st(s):
        n=s.u();v=s.b[s.o:s.o+n];s.o+=n;return v.rstrip(b'\0').decode('utf8','replace')
def load(path):
    b=open(path,'rb').read()
    if b[:4]==b'RSCC': b=rscc(b)[0]
    elif b[:4]==b'RSRC': b=b[4:]
    r=R(b); big=r.u();r64=r.u();maj=r.u();mnr=r.u();fmt=r.u();typ=r.st();r.q()
    for _ in range(14): r.u()
    names=[r.st() for _ in range(r.u())]
    def nm():
        i=r.u()
        if i&0x80000000: n=i&0x7fffffff;v=r.b[r.o:r.o+n];r.o+=n;return v.rstrip(b'\0').decode()
        return names[i]
    ext=[(r.st(),r.st()) for _ in range(r.u())]
    ints=[(r.st(),r.q()) for _ in range(r.u())]
    def pad(n): r.o+=(4-n%4)%4
    def var():
        t=r.u()
        if t==1: return None
        if t==2: return bool(r.u())
        if t==3: return struct.unpack('<i',struct.pack('<I',r.u()))[0]
        if t==4: return r.f()
        if t==5: return r.st()
        if t==10: return r.f(2)
        if t==11: return r.f(4)
        if t==12: return r.f(3)
        if t==13: return r.f(4)
        if t==14: return r.f(4)
        if t==15: return r.f(6)
        if t==16: return r.f(9)
        if t==17: return r.f(12)
        if t==18: return r.f(6)
        if t==20: return r.f(4)
        if t==22:
            n=struct.unpack_from('<H',r.b,r.o)[0];m=struct.unpack_from('<H',r.b,r.o+2)[0];r.o+=4
            p=[nm() for _ in range(n)];q=[nm() for _ in range(m&0x7fff)]
            return '/'.join(p)+(':'+':'.join(q) if q else '')
        if t==24:
            k=r.u()
            if k==0: return None
            if k==1: r.st();return ('ext',r.st())
            if k==2: return ('int',r.u())
            if k==3: return ('extidx',r.u())
            raise Exception('obj %d'%k)
        if t==26: n=r.u()&0x7fffffff;return {str(var()):var() for _ in range(n)}
        if t==30: n=r.u()&0x7fffffff;return [var() for _ in range(n)]
        if t==31: n=r.u();v=r.b[r.o:r.o+n];r.o+=n;pad(n);return v
        if t==32: n=r.u();v=struct.unpack_from('<%di'%n,r.b,r.o);r.o+=4*n;return v
        if t==33: n=r.u();return r.f(n) if n>1 else ((r.f(),) if n else ())
        if t==34: return [r.st() for _ in range(r.u())]
        if t==35: n=r.u();return r.f(3*n) if n else ()
        if t==36: n=r.u();return r.f(4*n) if n else ()
        if t==37: n=r.u();return r.f(2*n) if n else ()
        if t in(40,41): v=r.q();return v
        raise Exception('variant %d at %d'%(t,r.o))
    out=[]
    for p,o in ints:
        r.o=o-(4 if False else 0); 
        for d in (0,-4):
            r.o=o+d
            try:
                ty=r.st()
                if ty.isidentifier(): break
            except Exception: pass
        out.append((p,ty,{nm():var() for _ in range(r.u())}))
    return typ,out
