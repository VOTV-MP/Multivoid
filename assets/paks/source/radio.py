"""The walkie-talkie's own model: geometry in centimetres, front at +X, and its painted textures. radio.py <out dir> draws the pictures."""
import sys,numpy as np
from PIL import Image,ImageDraw
D=6                      # texels to a centimetre, the battery's own
W,H=256,256
rng=np.random.default_rng(7)
HX,HY,TOP=3.3,4.7,17.0   # half depth, half width, height of the body
BAY=(2.75,2.2,14.4)      # half width, bottom and top of the bay's mouth
FLOOR=1.35               # x of the bay's floor
R,L=2.32,10.05           # the game's battery
BZ=3.3                   # z of the battery's foot in the bay
C=dict(body=(74,80,74),dark=(38,40,40),mid=(56,60,57),light=(104,110,100),orange=(206,104,32),metal=(150,150,146),in_=(46,48,46),paper=(176,170,140))
class Tex:
    def __init__(s,w,h,c): s.im=Image.new('RGB',(w,h),c); s.d=ImageDraw.Draw(s.im); s.x=s.y=s.h=0; s.w=w; s.H=h; s.r={}
    def rect(s,name,w,h,c,paint=None,noise=5,edge=True):
        if name in s.r: return s.r[name]
        w,h=max(2,int(round(w))),max(2,int(round(h)))
        if s.x+w>s.w: s.x=0; s.y+=s.h+1; s.h=0
        assert s.y+h<=s.H,('atlas full',name,s.y,h)
        x,y=s.x,s.y; s.x+=w+1; s.h=max(s.h,h); a=np.full((h,w,3),c,'f4')
        g=rng.normal(0,noise,(h,w,1)); b=rng.normal(0,noise,((h+3)//4,(w+3)//4,1)).repeat(4,0).repeat(4,1)[:h,:w]; a+=g*.6+b
        a*=np.linspace(1.08,.86,h)[:,None,None]      # lit from above, dirt below
        if edge and w>5 and h>5: a[0]*=1.3; a[:,0]*=1.12; a[-1]*=.7; a[:,-1]*=.85
        im=Image.fromarray(a.clip(0,255).astype('u1')); 
        if paint: paint(ImageDraw.Draw(im),w,h)
        s.im.paste(im,(x,y)); s.r[name]=(x,y,w,h); return s.r[name]
def px(d,x,y,c): d.point((x,y),fill=c)
FONT={'M':'1000111011101011000110001','V':'1000110001100010101000100','0':'0111010001100011000101110','1':'0010001100001000010001110','6':'0111010000111101000101110','8':'0111010001011101000101110','+':'0000000100011100010000000','-':'0000000000011100000000000','C':'0111110000100001000001111','H':'1000110001111111000110001','T':'1111100100001000010000100','X':'1000101010001000101010001','P':'1111010001111101000010000','R':'1111010001111101001010001','O':'0111010001100011000101110','N':'1000111001101011001110001','%':'1100111010001000101110011','4':'0001000110010101111100010',' ':'0'*25,'E':'1111110000111101000011111','A':'0010001010111111000110001','B':'1111010001111101000111110','S':'0111110000011100000111110','V_':'','D':'1111010001100011000111110'}
def text(d,x,y,s,c):
    for ch in s:
        for k,b in enumerate(FONT[ch]):
            if b=='1': px(d,x+k%5,y+k//5,c)
        x+=6
class Mesh:
    def __init__(s): s.p=[];s.n=[];s.t=[];s.f=[];s.m=[]
    def poly(s,P,uv,slot=0,out=None):
        P=np.array(P,'f8'); n=np.cross(P[1]-P[0],P[2]-P[0]); n/=np.linalg.norm(n)
        if out is not None and n@np.array(out,'f8')<0: n=-n
        b=len(s.p); s.p+=list(P); s.n+=[n]*len(P); s.t+=list(uv)
        for k in range(1,len(P)-1): s.f.append((b,b+k,b+k+1)); s.m.append(slot)
    def arrays(s):
        p,n,t=(np.array(a,'f4') for a in(s.p,s.n,s.t)); i=np.array(s.f,'i4'); m=np.array(s.m)
        c=np.cross(p[i[:,1]]-p[i[:,0]],p[i[:,2]]-p[i[:,0]]); f=(c*n[i[:,0]]).sum(1)>0; i[f]=i[f][:,[0,2,1]]; o=np.argsort(m,kind='stable'); return p,n,t,i[o],m[o]
class Builder:
    def __init__(s): s.T=ATLAS; s.M=Mesh()
    def uv(s,r,q): x,y,w,h=r; return [((x+.02+a*(w-.04))/W,(y+.02+(1-b)*(h-.04))/H) for a,b in q]
    def quad(s,name,P,out,c='body',paint=None,**k):
        """P: bottom left, bottom right, top right, top left, seen from outside."""
        P=np.array(P,'f8'); w=np.linalg.norm(P[1]-P[0])*D; h=np.linalg.norm(P[3]-P[0])*D
        s.M.poly(P,s.uv(s.T.rect(name,w,h,C[c],paint,**k),((0,0),(1,0),(1,1),(0,1))),0,out)
    def patch(s,P,c,out):   # a small plain face, on that colour's shared patch
        P=np.array(P,'f8'); r=s.T.rect('patch_'+c,22,22,C[c],edge=False); o=P[0]; u=P[1]-P[0]; u/=np.linalg.norm(u); n=np.cross(P[1]-P[0],P[2]-P[0]); v=np.cross(n/np.linalg.norm(n),u)
        q=np.array([((a-o)@u,(a-o)@v) for a in P]); q-=q.min(0); q=q*D; m=q.max(); q*=min(1,20/m) if m else 1; s.M.poly(P,[((r[0]+1+a)/W,(r[1]+1+b)/H) for a,b in q],0,out)
    def box(s,lo,hi,c,skip=''):
        lo,hi=np.array(lo,'f8'),np.array(hi,'f8')
        for ax in range(3):
            for k,sg in(('-',-1),('+',1)):
                if 'xyz'[ax]+k in skip: continue
                u,v=(ax+1)%3,(ax+2)%3; q=[]
                for a,b in((0,0),(1,0),(1,1),(0,1)):
                    p=np.zeros(3); p[ax]=(lo,hi)[sg>0][ax]; p[u]=(lo,hi)[a][u]; p[v]=(lo,hi)[b][v]; q.append(p)
                o=np.zeros(3); o[ax]=sg; s.patch(q,c,o)
    def lathe(s,at,rings,k,c,cap=True,axis=2,colours=None):
        """rings: (radius, height) upward from `at` along the axis."""
        a=np.arange(k)*2*np.pi/k+np.pi/k; e=np.eye(3); U,V,A=e[(axis+1)%3],e[(axis+2)%3],e[axis]; at=np.array(at,'f8')
        ring=lambda r,z:[at+A*z+U*r*np.cos(x)+V*r*np.sin(x) for x in a]
        for j,((r0,z0),(r1,z1)) in enumerate(zip(rings,rings[1:])):
            q0,q1=ring(r0,z0),ring(r1,z1); cc=colours[j] if colours else c
            for x in range(k):
                y=(x+1)%k; m=(a[x]+np.pi/k); o=U*np.cos(m)+V*np.sin(m)
                if abs(r0-r1)>1e-6 and abs(z1-z0)<1e-6: o=A if r1<r0 else -A
                s.patch([q0[x],q0[y],q1[y],q1[x]],cc,o)
        if cap: s.patch(ring(*rings[-1]),colours[-1] if colours else c,A)
def front(d,w,h):
    g=(26,28,28)
    for y in range(int(h*.47),int(h*.80),3): d.line((9,y,w-10,y),fill=g); d.line((9,y+1,w-10,y+1),fill=(92,98,90))
    d.rectangle((7,int(h*.47)-3,w-8,int(h*.80)+2),outline=(50,54,50)); text(d,9,h-13,'MV-16',C['paper'])
def side(d,w,h):
    for y in range(h-26,h-6,3): d.line((4,y,w-5,y),fill=(50,54,50))
def label(d,w,h): d.rectangle((0,0,w-1,h-1),fill=C['paper']); text(d,3,3,'+',(60,40,30)); text(d,w-9,3,'-',(60,40,30)); d.line((10,5,w-12,5),fill=(120,60,40))
def lid(d,w,h):
    for y in range(8,24,3): d.line((6,y,w-7,y),fill=(44,48,44)); d.line((6,y+1,w-7,y+1),fill=(98,104,96))
    d.polygon([(w//2-4,30),(w//2+4,30),(w//2,36)],fill=C['paper']); d.rectangle((4,h-26,w-5,h-8),fill=(170,164,136)); text(d,6,h-24,'1XC',(50,50,46)); text(d,6,h-15,'+  -',(130,50,34))
def bayfloor(d,w,h):
    d.rectangle((w//2-3,8,w//2+3,14),fill=(150,60,40)); text(d,w//2-2,9,'+',(230,220,200)); d.rectangle((w//2-3,h-16,w//2+3,h-10),fill=(60,70,110)); text(d,w//2-2,h-15,'-',(230,220,200))
ATLAS=Tex(W,H,C['dark'])   # one for every state of the radio
def build(bay_open=False,battery=False):
    b=Builder(); c=.95; x,y=HX,HY; z=TOP
    prof=[(x,-y+c),(x,y-c),(x-c,y),(-x+c,y),(-x,y-c),(-x,-y+c),(-x+c,-y),(x-c,-y)]
    names=['front','ch1','side+','ch2','back','ch3','side-','ch4']
    for k,nm in enumerate(names):
        (x0,y0),(x1,y1)=prof[k],prof[(k+1)%8]; o=(x0+x1,y0+y1,0)
        if nm=='back': continue
        b.quad('ch' if nm[:2]=='ch' else nm,[(x0,y0,0),(x1,y1,0),(x1,y1,z),(x0,y0,z)],o,'body',{'front':front,'side+':side,'side-':side}.get(nm))
    # the back, a frame round the bay's mouth
    w,z0,z1=BAY; yy=y-c
    b.quad('back_l',[(-x,yy,0),(-x,w,0),(-x,w,z),(-x,yy,z)],(-1,0,0)); b.quad('back_l',[(-x,-w,0),(-x,-yy,0),(-x,-yy,z),(-x,-w,z)],(-1,0,0))
    b.quad('back_b',[(-x,w,0),(-x,-w,0),(-x,-w,z0),(-x,w,z0)],(-1,0,0)); b.quad('back_t',[(-x,w,z1),(-x,-w,z1),(-x,-w,z),(-x,w,z)],(-1,0,0))
    # shoulders and foot
    def ring(k,zz): return [(px_*k[0],py*k[1],zz) for px_,py in prof]
    for zz0,zz1,k0,k1,o in((z,z+.7,(1,1),(.8,.87),1),(0,-.5,(1,1),(.86,.9),-1)):
        a,q=ring(k0,zz0),ring(k1,zz1)
        for k in range(8): j=(k+1)%8; b.patch([a[k],a[j],q[j],q[k]],'body' if o>0 else 'mid',(a[k][0]+a[j][0],a[k][1]+a[j][1],o*3))
        b.patch(q,'mid' if o>0 else 'dark',(0,0,o))
    # the bay
    if bay_open:
        f=FLOOR; b.quad('bay',[(f,w,z0),(f,-w,z0),(f,-w,z1),(f,w,z1)],(-1,0,0),'in_',bayfloor)
        for s in(1,-1): b.quad('bayside',[(f,s*w,z0),(-x,s*w,z0),(-x,s*w,z1),(f,s*w,z1)],(0,-s,0),'in_')
        b.quad('bayend',[(f,w,z0),(f,-w,z0),(-x,-w,z0),(-x,w,z0)],(0,0,1),'in_'); b.quad('bayend',[(f,w,z1),(f,-w,z1),(-x,-w,z1),(-x,w,z1)],(0,0,-1),'in_')
        cx=FLOOR-R-.02
        b.box((cx-1.1,-1.1,z1-.32),(cx+1.1,1.1,z1),'metal','z+')                        # the plus contact
        b.lathe((cx,0,z0),((1.25,0),(1.25,.22),(.95,.22),(.95,.5),(.65,.5),(.65,.8)) if battery else ((1.25,0),(1.25,.3),(.95,.3),(.95,.75),(.65,.75),(.65,1.3)),6,'metal')   # the spring
        # the lid, swung out on its hinge at the +Y edge
        ang=np.radians(62); e=np.array([-np.cos(ang),np.sin(ang),0]); nn=np.array([np.sin(ang),np.cos(ang),0]); h0=np.array([-x-.05,w+.25,0]); lw=2*w; th=.4
        P=lambda a,zz,t: tuple(h0+e*a-nn*t*0+nn*(-t)+np.array([0,0,zz]))
        inner=[P(0,z0,th),P(lw,z0,th),P(lw,z1,th),P(0,z1,th)]; outer=[P(lw,z0,0),P(0,z0,0),P(0,z1,0),P(lw,z1,0)]
        b.quad('lid_in',inner,-nn,'in_'); b.quad('lid',[outer[k] for k in(1,0,3,2)],nn,'body',lid)
        for q,o in(([inner[0],inner[1],outer[0],outer[1]],(0,0,-1)),([inner[3],inner[2],outer[3],outer[2]],(0,0,1)),([inner[1],inner[2],outer[3],outer[0]],e),([inner[0],inner[3],outer[2],outer[1]],-e)): b.patch(q,'mid',o)
        for zz in(z0+1.2,z1-2.2): b.box((-x-.35,w-.05,zz),(-x+.02,w+.5,zz+1.),'dark')
        if battery: cell(b.M,(cx,0,BZ))
    else:
        t=.42; q=[(-x-t,w-.12,z0+.12),(-x-t,-w+.12,z0+.12),(-x-t,-w+.12,z1-.12),(-x-t,w-.12,z1-.12)]; r=[(-x,w,z0),(-x,-w,z0),(-x,-w,z1),(-x,w,z1)]
        b.quad('lid',q,(-1,0,0),'body',lid)
        for k,o in enumerate(((-.2,0,-1),(-.2,-1,0),(-.2,0,1),(-.2,1,0))): j=(k+1)%4; b.patch([r[k],r[j],q[j],q[k]],'mid',o)
    # the front: display in its bezel, two buttons, the grille's own relief is painted
    dz0,dz1,dw=10.6,14.6,3.1; f0,f1=x+.02,x+.55
    o_=[(f1,-dw,dz0),(f1,dw,dz0),(f1,dw,dz1),(f1,-dw,dz1)]; iw=dw-.5; i_=[(f1,-iw,dz0+.5),(f1,iw,dz0+.5),(f1,iw,dz1-.5),(f1,-iw,dz1-.5)]; r=[(x,-dw-.3,dz0-.3),(x,dw+.3,dz0-.3),(x,dw+.3,dz1+.3),(x,-dw-.3,dz1+.3)]; g=[(f1-.3,p[1],p[2]) for p in i_]
    for k,o in enumerate(((1,0,-2),(1,2,0),(1,0,2),(1,-2,0))):
        j=(k+1)%4; b.patch([r[k],r[j],o_[j],o_[k]],'dark',o); b.patch([o_[k],o_[j],i_[j],i_[k]],'dark',(1,0,0)); b.patch([i_[k],i_[j],g[j],g[k]],'dark',(0,-o[1],-o[2]))
    b.M.poly(g,[(u/64,v/64) for u,v in((0,38),(64,38),(64,0),(0,0))],1,(1,0,0))
    for yy_,cc in((-2.1,'light'),(0,'light'),(2.1,'orange')): b.box((x-.05,yy_-.75,9.0),(x+.35,yy_+.75,9.8),cc,'x-')
    # the side: the press-to-talk paddle, ridged; the other side a rubber cap
    b.box((-1.2,-y-.45,8.2),(1.2,-y+.05,13.2),'orange','y+'); 
    for zz in(9.2,10.5,11.8): b.box((-1.0,-y-.62,zz),(1.0,-y-.4,zz+.45),'orange','y+')
    b.box((-.9,y-.05,11.2),(.9,y+.25,13.6),'dark','y-')
    # the top: aerial, two knobs, the lamp
    zt=z+.7
    b.lathe((-.7,2.6,zt),((1.05,0),(1.05,1.0),(.8,1.2),(.72,4.2),(.5,4.4),(.36,11.6),(.5,11.6),(.5,12.6),(.3,12.9)),8,'dark',colours=['mid','mid','dark','dark','dark','mid','mid','mid'])
    b.lathe((-.5,-.35,zt),((.95,0),(.95,.35),(.78,.35),(.74,1.5),(.6,1.65)),8,'dark',colours=['mid','mid','light','light'])
    b.lathe((-.5,-2.6,zt),((.95,0),(.95,.35),(.78,.35),(.74,1.5),(.6,1.65)),8,'dark',colours=['mid','mid','light','light'])
    b.box((-1.05,-.45,zt+1.6),(-.0,-.25,zt+1.7),'orange','z-'); b.box((-1.05,-2.7,zt+1.6),(-.0,-2.5,zt+1.7),'orange','z-')
    q=((1.35,-.5,zt),(2.15,.5,zt+.4)); lo,hi=q
    for ax in range(3):
        for sg in(0,1):
            if ax==2 and not sg: continue
            u,v=(ax+1)%3,(ax+2)%3; P=[]
            for a,bb in((0,0),(1,0),(1,1),(0,1)): p=[0]*3; p[ax]=q[sg][ax]; p[u]=q[a][u]; p[v]=q[bb][v]; P.append(p)
            o=[0]*3; o[ax]=1 if sg else -1; b.M.poly(P,[((56+2*a)/64,(56+2*c_)/64) for a,c_ in((0,0),(1,0),(1,1),(0,1))],1,o)
    return b
def cell(M,at):
    """A battery of our own, an eight-sided can cut to the places of the game's battery texture, so that the game's material fits it (slot 2)."""
    at=np.array(at,'f8'); g=np.arange(9)*np.pi/4; tn=np.radians(135); dr=lambda x:np.array([np.cos(x+tn),np.sin(x+tn),0.])
    P=lambda x,r,z:at+dr(x)*r+np.array([0,0,z]); px_=lambda u,v:(u/64,v/64); rim=.34
    def wall(k,r0,z0,r1,z1,n0,uv):
        b=len(M.p); M.p+=[P(g[k],r0,z0),P(g[k+1],r0,z0),P(g[k+1],r1,z1),P(g[k],r1,z1)]; M.n+=[(lambda v:v/np.linalg.norm(v))(dr(x)+np.array([0,0,n0])) for x in(g[k],g[k+1],g[k+1],g[k])]; M.t+=uv; M.f+=[(b,b+1,b+2),(b,b+2,b+3)]; M.m+=[2,2]
    def disc(r,z,c,q,s_,up):
        M.poly([P(g[k],r,z) for k in range(8)],[px_(c[0]+q*np.cos(g[k]+s_),c[1]+q*np.sin(g[k]+s_)) for k in range(8)],2,(0,0,up))
    for k in range(8):
        u0,u1=58.4-6.95*k,58.4-6.95*(k+1); wall(k,R,rim,R,L-.64,0,[px_(u0,62.2),px_(u1,62.2),px_(u1,26.7),px_(u0,26.7)])
        c0,c1=((22+q*np.cos(g[j]),14.7+q*np.sin(g[j])) for j,q in((k,8.9),(k+1,8.9))); i0,i1=((22+7*np.cos(g[j]),14.7+7*np.sin(g[j])) for j in(k,k+1)); wall(k,1.94,0,R,rim,-1,[px_(*i0),px_(*i1),px_(*c1),px_(*c0)])
        v0,v1=37+3.05*k,37+3.05*(k+1); wall(k,1.02,L-.64,1.02,L,0,[px_(v0,23.6),px_(v1,23.6),px_(v1,21.1),px_(v0,21.1)])
    disc(1.94,0,(22,14.7),7,0,-1); disc(R,L-.64,(50,9.6),9,np.pi/8,1); disc(1.02,L,(6.3,19.9),3.9,np.pi/8,1)
def glow(level,on=True):   # no level: no gauge
    """The display and the lamp, 64 by 64: the display above, the lamp's colour in the corner. level 0..4 bars."""
    bg,fg=((126,168,84),(24,40,22)) if on else ((66,74,58),(56,63,50)); im=Image.new('RGB',(64,64),(0,0,0)); d=ImageDraw.Draw(im); d.rectangle((0,0,63,38),fill=bg)
    if on:
        for y in range(0,38,2): d.line((0,y,63,y),fill=tuple(int(v*.94) for v in bg))
        text(d,4,4,'CH01',fg); 
        for k in range(4): d.rectangle((44+4*k,9-2*k,46+4*k,10),fill=fg)
        if level is None: text(d,16,21,'VOX',fg)
        else:
          d.rectangle((4,16,52,33),outline=fg); d.rectangle((5,17,51,32),outline=fg); d.rectangle((53,21,56,28),fill=fg)
          for k in range(level): d.rectangle((8+11*k,20,16+11*k,29),fill=fg)
          if level==0: d.line((22,31,34,18),fill=fg,width=2)
    d.rectangle((50,50,63,63),fill=(60,255,70) if on and level!=0 else (255,50,30) if on else (58,14,12)); return im
def shot(b,yaw,pitch,g,cellname='tex_battery',sz=560,scale=None):
    import render,gm; p,n,t,i,m=b.arrays() if isinstance(b,Mesh) else b.M.arrays(); im=np.full((sz,sz,3),(70,78,92),'u1'); out=None
    tx=[np.array(b.T.im).astype('f4'),np.array(g).astype('f4'),gm.tex('newbattery/'+cellname).astype('f4')]
    return render3(p,n,t,i,m,tx,yaw,pitch,sz,scale or 19.)
def render3(p,n,t,i,m,tx,yaw,pitch,sz,k,back=(70,78,92)):
    c,s=np.cos(yaw),np.sin(yaw); Q=np.array([[c,s,0],[-s,c,0],[0,0,1]]); c,s=np.cos(pitch),np.sin(pitch); Q=np.array([[c,0,s],[0,1,0],[-s,0,c]])@Q
    q=(p-np.array([0,0,14.8]))@Q.T; nn=n@Q.T; X=sz/2+q[:,1]*k; Y=sz/2-q[:,2]*k; Z=q[:,0]; im=np.full((sz,sz,3),back,'f4'); zb=np.full((sz,sz),-1e9); L=np.array([.7,-.35,.62])
    for a,sl in zip(i,m):
        x,y=X[a],Y[a]; d=(x[1]-x[0])*(y[2]-y[0])-(x[2]-x[0])*(y[1]-y[0])
        if abs(d)<1e-9 or nn[a[0]][0]<=0: continue
        x0,x1,y0,y1=int(max(0,x.min())),int(min(sz-1,x.max()+1)),int(max(0,y.min())),int(min(sz-1,y.max()+1))
        if x0>x1 or y0>y1: continue
        gx,gy=np.meshgrid(np.arange(x0,x1+1)+.5,np.arange(y0,y1+1)+.5); b=((gx-x[0])*(y[2]-y[0])-(x[2]-x[0])*(gy-y[0]))/d; g=((x[1]-x[0])*(gy-y[0])-(gx-x[0])*(y[1]-y[0]))/d; w=np.stack([1-b-g,b,g],-1)
        z=w@Z[a]; ok=(w.min(-1)>=-1e-6)&(z>zb[y0:y1+1,x0:x1+1])
        if not ok.any(): continue
        uv=w@t[a]; v=w@nn[a]; v/=np.linalg.norm(v,axis=-1,keepdims=True)+1e-9; T=tx[sl]; hh,ww=T.shape[:2]; col=T[np.clip((uv[...,1]*hh).astype(int),0,hh-1),np.clip((uv[...,0]*ww).astype(int),0,ww-1)]*((.45+.75*np.clip(v@L,0,1))[...,None] if sl!=1 else 1.15)
        zb[y0:y1+1,x0:x1+1][ok]=z[ok]; im[y0:y1+1,x0:x1+1][ok]=col[ok]
    return Image.fromarray(im.clip(0,255).astype('u1'))
if __name__=='__main__':
    out=sys.argv[1]; closed=build(); empty=build(True); full=build(True,True)
    for nm,b in(('closed',closed),('empty',empty),('full',full)): p,n,t,i,m=b.M.arrays(); print(nm,len(p),'points',len(i),'faces',p.min(0).round(1),p.max(0).round(1))
    full.T.im.resize((1024,1024),0).save(out+'/atlas.png')
    S=520; pi=np.pi; o=Image.new('RGB',(S*3,S*2)); cells=((closed,.45,.25,glow(4)),(closed,pi+.5,.25,glow(4)),(closed,-.5,.3,glow(4,False)),(empty,pi+.35,.25,glow(0,False)),(full,pi+.35,.25,glow(0,False)),(full,pi+.35,.25,glow(0,False),'tex_batterycharge'))
    for k,c in enumerate(cells): o.paste(shot(c[0],c[1],c[2],c[3],*(c[4:] or ('tex_battery',)),sz=S,scale=15.),(S*(k%3),S*(k//3)))
    o.save(out+'/radio.png')
