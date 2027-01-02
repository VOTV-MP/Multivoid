"""Write a UE4 pak, V11, one Zlib block list per file, mount ../../../ (the shape repak gives scientists.pak)."""
import hashlib,os,struct,sys,zlib
p=struct.pack
def fs(s): b=s.encode()+b'\0'; return p('<i',len(b))+b
def fnv(path,seed):
    h=(0xcbf29ce484222325+seed)&(2**64-1)
    for c in path.lower().encode('utf-16le'): h=((h^c)*0x100000001b3)&(2**64-1)
    return h
def write(root,out,bs=65536):
    names=sorted(os.path.relpath(os.path.join(d,f),root) for d,_,fl in os.walk(root) for f in fl); body=b''; ents=[]; enc=b''
    for n in names:
        raw=open(os.path.join(root,n),'rb').read(); off=len(body); bl=[zlib.compress(raw[i:i+bs],9) for i in range(0,len(raw),bs)]; comp=b''.join(bl); hd=53+4+16*len(bl); pos=hd; tab=b''
        for b in bl: tab+=p('<QQ',pos,pos+len(b)); pos+=len(b)
        blk=bs if len(bl)>1 else len(raw)
        rec=p('<QQQI',0,len(comp),len(raw),1)+hashlib.sha1(comp).digest()+p('<I',len(bl))+tab+p('<BI',0,blk); assert len(rec)==hd
        body+=rec+comp; ents.append((n,len(enc)))
        fl=(1<<31)|(1<<30)|(1<<29)|(1<<23)|(len(bl)<<6); q=blk>>11
        fl|=q if (q<<11)==blk and q<0x3f else 0x3f; e=p('<I',fl)+(p('<I',blk) if fl&0x3f==0x3f else b'')+p('<III',off,len(raw),len(comp))
        if len(bl)>1: e+=b''.join(p('<I',len(b)) for b in bl)
        enc+=e
    seed=zlib.crc32(b'../../../')&0xffffffff
    ph=p('<I',len(ents))+b''.join(p('<Qi',fnv(n,seed),o) for n,o in ents)+p('<I',0)
    dirs={'/':[]}
    for n,o in ents:
        d,f=n.rsplit('/',1); q=''
        for part in d.split('/'): q+=part+'/'; dirs.setdefault(q,[])
        dirs[d+'/'].append((f,o))
    fd=p('<I',len(dirs))+b''.join(fs(d)+p('<I',len(v))+b''.join(fs(f)+p('<i',o) for f,o in v) for d,v in sorted(dirs.items()))
    io=len(body); sha=lambda b:hashlib.sha1(b).digest()
    def prim(a,b): return fs('../../../')+p('<IQ',len(ents),seed)+p('<IQQ',1,a,len(ph))+sha(ph)+p('<IQQ',1,b,len(fd))+sha(fd)+p('<I',len(enc))+enc+p('<I',0)
    n=len(prim(0,0)); ix=prim(io+n,io+n+len(ph))
    foot=b'\0'*16+b'\0'+p('<IIQQ',0x5A6F12E1,11,io,len(ix))+sha(ix)+b'Zlib'.ljust(32,b'\0')+b'\0'*128
    open(out,'wb').write(body+ix+ph+fd+foot); return len(ents)
if __name__=='__main__': print(write(sys.argv[1],sys.argv[2]),os.path.getsize(sys.argv[2]))
