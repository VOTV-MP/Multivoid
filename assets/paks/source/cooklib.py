"""Cooked UE4.27 packages of our own (static mesh, texture, material instance), written into the package shells of the game's TV remote and radio."""
import struct,sys,numpy as np
from PIL import Image
import ua,smesh,pakx
from pkg import Pkg
p_=struct.pack; T='VotV/Content/meshes/'; GP='/Game/Mods/VOTVCoop/'
def load(n): return Pkg(pakx.get(T+n+'.uasset'),pakx.get(T+n+'.uexp'))
class W:
    def __init__(s,k): s.k=k
    def tag(s,name,typ,size,extra=b'',ix=0): return s.k.fn(name)+s.k.fn(typ)+p_('<ii',size,ix)+extra+b'\0'
    def f(s,n,v,ix=0): return s.tag(n,'FloatProperty',4,ix=ix)+p_('<f',v)
    def i(s,n,v): return s.tag(n,'IntProperty',4)+p_('<i',v)
    def o(s,n,v): return s.tag(n,'ObjectProperty',4)+p_('<i',v)
    def name(s,n,v): return s.tag(n,'NameProperty',8)+s.k.fn(v)
    def st(s,n,t,b): return s.tag(n,'StructProperty',len(b),s.k.fn(t)+b'\0'*16)+b
    def byte(s,n,e,v): return s.tag(n,'ByteProperty',8,s.k.fn(e))+s.k.fn(v)
    def boolean(s,n,v): return s.tag(n,'BoolProperty',0,p_('<B',v))
    def structs(s,n,t,el):
        b=b''.join(el); inner=s.k.fn(n)+s.k.fn('StructProperty')+p_('<ii',len(b),0)+s.k.fn(t)+b'\0'*17
        d=p_('<i',len(el))+inner+b; return s.tag(n,'ArrayProperty',len(d),s.k.fn('StructProperty'))+d
    def end(s): return s.k.fn('None')
def imp(k,ex,cls,path,pkg='/Script/Engine'):
    """The import of an object, added with its package when the shell has none; the index a property stores."""
    leaf=path.rsplit('/',1)[1]; f=lambda n:struct.unpack('<ii',k.fn(n))
    for j,e in enumerate(k.imports):
        o=e[4]
        if (e[5],e[6])==f(leaf) and o<0 and tuple(k.imports[-o-1][5:7])==f(path): k.depend(ex,1,-j-1); return -j-1
    k.imports.append([*f('/Script/CoreUObject'),*f('Package'),0,*f(path)]); o=-len(k.imports); k.imports.append([*f(pkg),*f(cls),o,*f(leaf)]); k.depend(ex,1,-len(k.imports)); return -len(k.imports)
def body_setup(k,boxes):
    w=W(k); el=[]
    for lo,hi in boxes:
        c=[float(a+b)/2 for a,b in zip(lo,hi)]; e=[float(b-a) for a,b in zip(lo,hi)]
        el.append(w.st('Center','Vector',p_('<fff',*c))+w.f('X',e[0])+w.f('Y',e[1])+w.f('Z',e[2])+w.end())
    b=w.st('AggGeom','KAggregateGeom',w.structs('BoxElems','KBoxElem',el)+w.end())+w.byte('CollisionTraceFlag','ECollisionTraceFlag','CTF_UseSimpleAsComplex')
    b+=w.st('DefaultInstance','BodyInstance',w.byte('ObjectType','ECollisionChannel','ECC_WorldStatic')+w.name('CollisionProfileName','BlockAll')+w.end())+w.end()
    a=ua.A(T+'tvremote/tvremote'); old=k.data[0]; q=ua.R(a.b,a.exp[0]['off']); a.props(q); tail=old[q.o-a.exp[0]['off']:]
    assert tail[20:28]==p_('<ii',1,1); return b+tail[:20]+p_('<iii',1,0,0)   # cooked, no cooked shapes, and the count the engine reads whatever the flag says
def to_engine(ax,p,n,i,m,boxes,keep=()):
    """The models are drawn right-handed and the engine is left-handed: mirrored along `ax`, normals, winding and boxes too, so that what is written on them reads.
    keep: slots already in the engine's hand, which must stand symmetric about the mirror (the battery, cut from the game's own mesh)."""
    p,n,i=p.copy(),n.copy(),i.copy(); f=~np.isin(m,keep); v=np.unique(i[f]); assert not np.isin(i[~f],v).any()
    p[v,ax]*=-1; n[v,ax]*=-1; i[f]=i[f][:,[0,2,1]]; g=np.ones(3); g[ax]=-1
    return p,n,i,[(np.minimum(np.array(a)*g,np.array(b)*g),np.maximum(np.array(a)*g,np.array(b)*g)) for a,b in boxes]
def snorm(v): return np.clip(np.round(v*127),-127,127).astype('i1')
def tangents(p,n,t,i):
    tg=np.zeros_like(p,dtype='f8'); bt=np.zeros_like(tg)
    for f in i:
        d1,d2=p[f[1]]-p[f[0]],p[f[2]]-p[f[0]]; u1,u2=t[f[1]]-t[f[0]],t[f[2]]-t[f[0]]; r=u1[0]*u2[1]-u2[0]*u1[1]
        if abs(r)<1e-12: continue
        for x in f: tg[x]+=(d1*u2[1]-d2*u1[1])/r; bt[x]+=(d2*u1[0]-d1*u2[0])/r
    tg-=n*(tg*n).sum(1,keepdims=True); bad=np.linalg.norm(tg,axis=1)<1e-9; alt=np.cross(n,[0.,0.,1.]); alt[np.linalg.norm(alt,axis=1)<1e-3]=(1,0,0); tg[bad]=alt[bad]; tg/=np.linalg.norm(tg,axis=1,keepdims=True)
    return tg,np.where((np.cross(n,tg)*bt).sum(1)<0,-1,1)
def mesh(name,mats,p,n,t,i,m,boxes):
    """mats: slot -> import path of a material instance; m: each face's slot, sorted."""
    k=load('tvremote/tvremote'); k.rename({'/Game/meshes/tvremote/tvremote':GP+name,'tvremote':name})
    a=ua.A(T+'tvremote/tvremote'); e=a.exp[2]; q=ua.R(a.b,e['off']); a.props(q); S=smesh.parse(a.b,q.o,e['off']+e['size']); l=S['lods'][0]
    tg,sg=tangents(p,n,t,i); N=len(p); tan=np.zeros((N,2,4),'i1'); tan[:,0,:3]=snorm(tg); tan[:,0,3]=127; tan[:,1,:3]=snorm(n); tan[:,1,3]=127*sg
    uv=np.repeat(t[:,None,:],2,1).astype('<f2'); fl=i.astype('<u2').reshape(-1); assert N<65536; ib=lambda x:dict(w=0,d=(1,x.tobytes()),x=0); sec=[]
    for sl in range(len(mats)):
        w=np.where(m==sl)[0]; assert len(w) and (np.diff(w)==1).all(); v=i[w]; sec.append([sl,int(w[0])*3,len(w),int(v.min()),int(v.max()),1,1,0,1])
    l['strip']=b'\x01\x09'; l['bstrip']=b'\x01\x09'; l['aib']=None; l['sec']=sec; l['samp']=[l['samp'][0]]*len(sec); l['pn']=l['vn']=N
    l['pos']=(12,p.astype('<f4').tobytes()); l['tan']=(8,tan.tobytes()); l['uv']=(4,uv.tobytes()); l['ib']=ib(fl); l['rib']=ib(fl.reshape(-1,3)[:,::-1].reshape(-1)); l['dib']=ib(fl); l['rdib']=ib(fl.reshape(-1,3)[:,::-1].reshape(-1))
    s=len(fl)*2; l['sizes']=(N*(12+8+8)+4*s,s,2*s); lo,hi=p.min(0),p.max(0); c=(lo+hi)/2; x=(hi-lo)/2; r=float(np.linalg.norm(p-c,axis=1).max()); S['bounds']=(*map(float,c),*map(float,x),r)
    w=W(k); el=[]
    for j,path in enumerate(mats):
        ch=w.boolean('bInitialized',1)+w.boolean('bOverrideDensities',0)+b''.join(w.f('LocalUVDensities',v,z) for z,v in enumerate((40.,40.,0.,0.)))+w.end()
        el.append(w.o('MaterialInterface',imp(k,2,'MaterialInstanceConstant',path))+w.name('MaterialSlotName',f'slot{j}')+w.name('ImportedMaterialSlotName',f'slot{j}')+w.st('UVChannelData','MeshUVChannelInfo',ch)+w.end())
    v=lambda a_:p_('<fff',*map(float,a_)); pr=w.structs('StaticMaterials','StaticMaterial',el)+w.f('LightmapUVDensity',40.)+w.i('LightMapResolution',64)+w.i('LightMapCoordinateIndex',1)
    pr+=w.st('ExtendedBounds','BoxSphereBounds',w.st('Origin','Vector',v(c))+w.st('BoxExtent','Vector',v(x))+w.f('SphereRadius',r)+w.end())+w.end()
    # The slots stand a second time behind the mesh, and those are the ones the game keeps: count, then import, slot name, two flags, four densities each
    assert S['rest'][:12]==p_('<iii',0,0,1) and len(S['rest'])==48
    S['rest']=p_('<iii',0,0,len(mats))+b''.join(p_('<i',imp(k,2,'MaterialInstanceConstant',path))+k.fn(f'slot{j}')+p_('<iiffff',1,0,40.,40.,0.,0.) for j,path in enumerate(mats))
    k.data[2]=pr+smesh.write(S); k.data[0]=body_setup(k,boxes); return k
def dxt1(im):
    h,w,_=im.shape; out=bytearray(); bw,bh=max(1,(w+3)//4),max(1,(h+3)//4); im=np.pad(im,((0,bh*4-h),(0,bw*4-w),(0,0)),'edge').astype('f4')
    q=lambda c:(int(round(c[0]/255*31))<<11)|(int(round(c[1]/255*63))<<5)|int(round(c[2]/255*31)); ex=lambda v:np.array([(v>>11)*255/31,((v>>5)&63)*255/63,(v&31)*255/31])
    for y in range(bh):
        for x in range(bw):
            b=im[y*4:y*4+4,x*4:x*4+4].reshape(16,3); m=b.mean(0); d=b-m; ax=np.linalg.svd(d,full_matrices=False)[2][0] if np.abs(d).max()>0 else np.array([1,1,1])/3**.5
            s=d@ax; a,z=q((m+ax*s.max()).clip(0,255)),q((m+ax*s.min()).clip(0,255))
            if a<z: a,z=z,a
            if a==z: out+=p_('<HHI',a,z,0); continue
            c0,c1=ex(a),ex(z); pal=np.stack([c0,c1,(2*c0+c1)/3,(c0+2*c1)/3]); k=((b[:,None]-pal)**2).sum(-1).argmin(1); out+=p_('<HHI',a,z,sum(int(v)<<(2*n) for n,v in enumerate(k)))
    return bytes(out)
def texture(name,img):
    """A square DXT1 with every mip inline."""
    img=np.array(img); n=img.shape[0]; assert img.shape[1]==n and n&(n-1)==0; k=load('newradio/tex_radio'); k.rename({'/Game/meshes/newradio/tex_radio':GP+name,'tex_radio':name})
    a=ua.A(T+'newradio/tex_radio'); e=a.exp[0]; q=ua.R(a.b,e['off']); a.props(q); po=q.o-e['off']; d=k.data[0]; c=smesh.C(d,po); pre=c.raw(12); fmt=c.raw(8); so=c.o; skip=c.u('q'); sx,sy,pk=c.u('iii'); fs=c.raw(12); first,nm=c.u('ii'); assert (sx,sy,first,nm)==(256,256,0,9)
    for z in range(nm):
        ck,fl,ct,dk,of=c.u('IIiiq')
        if fl&0x40:
            if z==2: delta=of-(e['off']+c.o)
            c.raw(ct)
        c.u('iii')
    tail=d[c.o:]; endskip=skip-(e['off']+c.o); w=W(k); pr=w.st('ImportedSize','IntPoint',p_('<ii',n,n))+w.tag('LODGroup','ByteProperty',8,k.fn('TextureGroup'))+k.fn('TEXTUREGROUP_Pixels2D')
    guid=a.props(ua.R(a.b,e['off']))['LightingGuid']; pr+=w.st('LightingGuid','Guid',bytes.fromhex(guid))+w.end(); base=k.header_len(); so=len(pr)+20; levels=n.bit_length()
    b=pr+pre+fmt+b'\0'*8+p_('<iii',n,n,pk)+fs+p_('<ii',0,levels); im=img
    for z in range(levels):
        s=max(1,n>>z)
        if z: im=np.array(Image.fromarray(im).resize((s,s),Image.BOX))
        x=dxt1(im); b+=p_('<IIii',1,0x48,len(x),len(x)); b+=p_('<q',base+len(b)+8+delta)+x+p_('<iii',max(4,s),max(4,s),1)
    k.data[0]=b[:so]+p_('<q',base+len(b)+endskip)+b[so+8:]+tail; return k
G=dict(tex='3b419d7d1ad8c3448ad1cb9ed9d4e372',ag='69abafbd26faaa47855c4d4bef63e5e0',emisive_strength='de7a27b0e7623945af5383739f9dfed4',emissionColor='468e7b32c91b7445a3485c080c353caa')
def material(name,tex,glow=None):
    """An instance of the game's object material; `glow` = (strength, colour) lights it by its own texture, as the battery charger's lamps are lit."""
    k=load('tvremote/inst_tvremote'); k.rename({'/Game/meshes/tvremote/inst_tvremote':GP+name,'inst_tvremote':name,'/Game/meshes/tvremote/tex_tvremote':GP+tex,'tex_tvremote':tex}); w=W(k)
    if glow is None: return k
    info=lambda n:w.st('ParameterInfo','MaterialParameterInfo',w.name('Name',n)+w.byte('Association','EMaterialParameterAssociation','GlobalParameter')+w.i('Index',-1)+w.end()); g=lambda n:w.st('ExpressionGUID','Guid',bytes.fromhex(G[n]))+w.end()
    t=imp(k,0,'Texture2D',GP+tex); parent=imp(k,0,'MaterialInstanceConstant','/Game/meshes/batteries/inst_batteryChargerGlow1'); phys=imp(k,0,'PhysicalMaterial','/Game/materials/phys/device','/Script/PhysicsCore')
    b=w.o('PhysMaterial',phys)+w.o('Parent',parent)+w.structs('ScalarParameterValues','ScalarParameterValue',[info('emisive_strength')+w.f('ParameterValue',glow[0])+g('emisive_strength')])
    b+=w.structs('VectorParameterValues','VectorParameterValue',[info('emissionColor')+w.st('ParameterValue','LinearColor',p_('<ffff',*glow[1],1.))+g('emissionColor')])
    b+=w.structs('TextureParameterValues','TextureParameterValue',[info(n)+w.o('ParameterValue',t)+g(n) for n in('ag','tex')])+w.end()
    k.data[0]=b+p_('<i',0); return k
def save(out,files):
    import os; os.makedirs(out,exist_ok=True)
    for v,k in files.items():
        h,x=k.write(); assert Pkg(h,x).write()==(h,x); open(f'{out}/{v}.uasset','wb').write(h); open(f'{out}/{v}.uexp','wb').write(x); print(v,len(h),len(x))
