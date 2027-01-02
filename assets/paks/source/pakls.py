import struct,sys
def idx(p):
    f=open(p,'rb'); f.seek(0,2); n=f.tell()
    for sz in (221,222,189,61+160):
        f.seek(n-sz); b=f.read(sz)
        g=b.find(struct.pack('<I',0x5A6F12E1))
        if g>=0: break
    magic,ver,off,size=struct.unpack_from('<IIQQ',b,g); enc=b[g-1]
    f.seek(off); d=f.read(size); return f,ver,enc,d,b[g+24+20:]
def s(d,o):
    l,=struct.unpack_from('<i',d,o); o+=4
    if l<0: return d[o:o-2*l-2].decode('utf-16le'),o-2*l
    return d[o:o+l-1].decode('latin1'),o+l
def files(p):
    f,ver,enc,d,comp=idx(p); mount,o=s(d,0); num,=struct.unpack_from('<I',d,o); o+=4
    if ver<10: return ver,enc,mount,num,None,None,None,None
    o+=8; h,=struct.unpack_from('<I',d,o); o+=4
    if h: o+=8+8+20
    h,=struct.unpack_from('<I',d,o); o+=4; out={}
    fo,fs=struct.unpack_from('<QQ',d,o); o+=36
    es,=struct.unpack_from('<I',d,o); o+=4; ent=d[o:o+es]
    f.seek(fo); x=f.read(fs); q=0; nd,=struct.unpack_from('<I',x,q); q+=4
    for _ in range(nd):
        dn,q=s(x,q); nf,=struct.unpack_from('<I',x,q); q+=4
        for _ in range(nf):
            fn,q=s(x,q); eo,=struct.unpack_from('<i',x,q); q+=4; out[dn+fn]=eo
    return ver,enc,mount,num,out,ent,f,comp
if __name__=='__main__':
    v=files(sys.argv[1]); print(v[0],v[1],v[2],v[3],v[7].replace(b'\0',b' ')[:80] if v[7] else '')
    if v[4]: open(sys.argv[2],'w').write('\n'.join(sorted(v[4])))
