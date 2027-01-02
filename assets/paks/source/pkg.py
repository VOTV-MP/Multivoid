"""A cooked UE4.27 package (unversioned summary) as parts that can be edited and written back."""
import struct
from smesh import C
FOOT=bytes.fromhex('c1832a9e')
def rstr(c):
    l=c.u('i')
    if l>=0: return c.raw(l)[:-1].decode('latin1') if l else ''
    return c.raw(-2*l)[:-2].decode('utf-16le')
def wstr(s): b=s.encode('latin1')+b'\0'; return struct.pack('<i',len(b))+b
class Pkg:
    def __init__(s,h,x):
        c=C(h); s.head=c.raw(20); assert c.u('i')==0; s.total=c.u('i'); s.folder=rstr(c); s.flags=c.u('I')
        nn,s.no=c.u('ii'); s.gt=c.u('ii'); ne,s.eo,ni,s.io,s.dep=c.u('iiiii'); s.soft=c.u('ii'); s.search,s.thumb=c.u('ii'); s.guid=c.raw(16)
        g=c.u('i'); s.gen=[c.u('ii') for _ in range(g)]; a=c.o
        for _ in range(2): c.raw(10); rstr(c)
        s.eng=h[a:c.o]; s.cf,s.cc,s.src,s.addl=c.u('IIIi'); assert s.cc==0 and s.addl==0
        s.areg=c.u('i'); s.bulk=c.u('q'); s.world=c.u('i'); s.chunk=c.u('i'); assert s.chunk==0; s.pdc,s.pdo=c.u('ii'); assert c.o==s.no,(c.o,s.no)
        s.names=[]
        for _ in range(nn): n=rstr(c); s.names.append((n,c.raw(4)))
        s.ne=c.o; assert s.ne==s.io,(s.ne,s.io)
        s.imports=[list(c.u('iiiiiii')) for _ in range(ni)]; assert c.o==s.eo
        s.exports=[]
        for _ in range(ne): s.exports.append(list(c.u('iiiiiiIqq'))+[c.raw(60-0+0)])
        s.mid=h[c.o:]; assert len(h)==s.total
        s.data=[x[e[8]-s.total:e[8]-s.total+e[7]] for e in s.exports]; e=s.exports
        assert b''.join(s.data)==x[:-4] and x[-4:]==FOOT,'export data is not contiguous'
        s.after=c.o; s.ni0=len(s.imports); a=s.pdo-s.after; s.pre,s.post=s.mid[:a],s.mid[a+4*s.pdc:]; pd=struct.unpack(f'<{s.pdc}i',s.mid[a:a+4*s.pdc]); s.deps=[]
        for e in s.exports:
            f=struct.unpack('<5i',e[9][-20:]); o=f[0]; l=[]
            for n in f[1:]: n=max(n,0); l.append(list(pd[o:o+n]) if f[0]>=0 else []); o+=n
            s.deps.append((f,l))   # serialized before it is, created before it is serialized, serialized before it is created, created before it is
    def fn(s,name,num=0):
        for i,(n,_) in enumerate(s.names):
            if n==name: return struct.pack('<ii',i,num)
        s.names.append((name,b'\0\0\0\0')); return struct.pack('<ii',len(s.names)-1,num)
    def rename(s,m):
        s.names=[(m.get(n,n),h) for n,h in s.names]
    def depend(s,ex,kind,index):
        if index not in s.deps[ex][1][kind]: s.deps[ex][1][kind].append(index)
    def table(s):
        out=[]; k=0; ar=b''
        for f,l in s.deps: out.append(struct.pack('<5i',k if f[0]>=0 or any(l) else f[0],*map(len,l))); k+=sum(map(len,l)); ar+=b''.join(struct.pack(f'<{len(x)}i',*x) for x in l)
        return out,k,s.pre+ar+s.post
    def header_len(s):
        s.pd,s.pdc,s.mid=s.table()
        return s.no+sum(len(wstr(n))+4 for n,_ in s.names)+28*len(s.imports)+104*len(s.exports)+len(s.mid)
    def write(s):
        nt=b''.join(wstr(n)+h for n,h in s.names); d=len(nt)-(s.ne-s.no); g=28*(len(s.imports)-s.ni0); sh=lambda o:o+d+(g if o>s.io else 0) if o>s.no else o
        total=s.header_len(); p=struct.pack; x=b''; ex=b''
        for e,dat,r in zip(s.exports,s.data,s.pd): ex+=p('<iiiiiiIqq',*e[:7],len(dat),total+len(x))+e[9][:-20]+r; x+=dat
        gen=[(a,len(s.names)) for a,_ in s.gen]
        h=s.head+p('<ii',0,total)+wstr(s.folder)+p('<I',s.flags)+p('<ii',len(s.names),s.no)+p('<ii',*s.gt)+p('<iiiii',len(s.exports),sh(s.eo),len(s.imports),sh(s.io),sh(s.dep))
        h+=p('<iiii',s.soft[0],sh(s.soft[1]),sh(s.search),sh(s.thumb))+s.guid+p('<i',len(gen))+b''.join(p('<ii',*g) for g in gen)+s.eng+p('<IIIi',s.cf,s.cc,s.src,s.addl)
        h+=p('<iqii',sh(s.areg),total+len(x),sh(s.world),s.chunk)+p('<ii',s.pdc,sh(s.pdo)); assert len(h)==s.no,(len(h),s.no)
        h+=nt+b''.join(p('<iiiiiii',*i) for i in s.imports)+ex+s.mid; assert len(h)==total
        return h,x+FOOT
