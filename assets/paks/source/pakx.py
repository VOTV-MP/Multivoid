import struct,sys,os,zlib
sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
import pakls
P=os.environ['VOTV_PAK']  # the game's VotV-WindowsNoEditor.pak, read as the format template
_c={}
def get(name,p=P):
    if p not in _c: _c[p]=pakls.files(p)
    v,enc,m,n,out,ent,f,comp=_c[p]
    o=out[name]; b,=struct.unpack_from('<I',ent,o); o+=4
    cm=(b>>23)&0x3f; nb=(b>>6)&0xffff; bs=b&0x3f
    if bs==0x3f: bs,=struct.unpack_from('<I',ent,o); o+=4
    else: bs<<=11
    def rd(bit):
        nonlocal o
        if b&(1<<bit): r,=struct.unpack_from('<I',ent,o); o+=4
        else: r,=struct.unpack_from('<Q',ent,o); o+=8
        return r
    off=rd(31); us=rd(30); s=rd(29) if cm else us
    if not cm: f.seek(off+53); return f.read(us)
    # block list in the record header
    f.seek(off+48); k,=struct.unpack('<I',f.read(4)); bl=[struct.unpack('<QQ',f.read(16)) for _ in range(k)]
    r=b''
    for a,z in bl: f.seek(off+a); r+=zlib.decompress(f.read(z-a))
    return r
if __name__=='__main__':
    d=sys.argv[1]; p=P; a=sys.argv[2:]
    if a[0]=='-p': p=a[1]; a=a[2:]
    pakls_files=pakls.files(p)[4]
    for n in a:
        for x in [q for q in pakls_files if q.rsplit('.',1)[0].lower().endswith(n.lower())]:
            t=os.path.join(d,x); os.makedirs(os.path.dirname(t),exist_ok=True); open(t,'wb').write(get(x,p)); print(x,os.path.getsize(t))
