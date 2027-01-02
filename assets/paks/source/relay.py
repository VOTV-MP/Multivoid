"""The signal module of a coordinate tower: wall at y=0, the front at +Y, centimetres. relay.py <picture.png> draws it."""
import sys,numpy as np
from PIL import Image,ImageDraw
import radio
radio.D=4; radio.W=radio.H=512; radio.ATLAS=radio.Tex(512,512,radio.C['dark'])
C=radio.C; C.update(body=(150,152,140),light=(172,174,160),mid=(118,120,110),dark=(44,46,46),metal=(158,160,158),warn=(206,170,40))
text=radio.text; Y=np.array([0,1.,0])
def door(d,w,h):
    d.rectangle((3,3,w-4,h-4),outline=(96,98,88)); d.rectangle((4,4,w-5,h-5),outline=(176,178,166))
    for y in range(h-34,h-12,4): d.line((12,y,w-13,y),fill=(70,72,66)); d.line((12,y+1,w-13,y+1),fill=(190,192,180))
    d.rectangle((12,30,w-13,52),fill=C['paper']); text(d,16,33,'MV-88',(50,50,46)); text(d,16,43,'XTR',(130,50,34))
    d.polygon([(w-26,60),(w-14,60),(w-20,70)],fill=(200,166,40)); d.line((w-20,63,w-20,67),fill=(40,38,30))
    for x,y in((6,6),(w-7,6),(6,h-7),(w-7,h-7)): d.rectangle((x-1,y-1,x+1,y+1),fill=(90,92,84)); d.point((x,y),fill=(210,212,200))
def plate(d,w,h):
    for x,y in((4,4),(w-5,4),(4,h-5),(w-5,h-5)): d.rectangle((x-2,y-2,x+2,y+2),fill=(92,94,88)); d.point((x,y),fill=(216,216,206))
    for k in range(9): x=int(rng.integers(3,w-3)); y=int(rng.integers(3,h-14)); d.line((x,y,x,y+int(rng.integers(3,12))),fill=(126,98,70))
rng=np.random.default_rng(3)
def build():
    b=radio.Builder(); q=lambda n,x0,x1,z0,z1,y,c='body',p=None: b.quad(n,[(x1,y,z0),(x0,y,z0),(x0,y,z1),(x1,y,z1)],(0,1,0),c,p)
    q('plate',-14,14,-20,20,1.2,'mid',plate)                                   # the back plate, its rim and its back
    for P,o in((((14,0,-20),(14,1.2,-20),(14,1.2,20),(14,0,20)),(1,0,0)),(((-14,0,-20),(-14,1.2,-20),(-14,1.2,20),(-14,0,20)),(-1,0,0)),(((-14,0,20),(14,0,20),(14,1.2,20),(-14,1.2,20)),(0,0,1)),(((-14,0,-20),(14,0,-20),(14,1.2,-20),(-14,1.2,-20)),(0,0,-1)),(((-14,0,-20),(14,0,-20),(14,0,20),(-14,0,20)),(0,-1,0))): b.patch(P,'mid',o)
    x,z0,z1,y0,y1=11,-15,15,1.2,10.2; q('door',-x,x,z0,z1,y1,'body',door)      # the housing, a rain hood over it
    b.quad('side',[(x,y0,z0),(x,y1,z0),(x,y1,z1),(x,y0,z1)],(1,0,0)); b.quad('side',[(-x,y0,z0),(-x,y1,z0),(-x,y1,z1),(-x,y0,z1)],(-1,0,0))
    b.patch([(-x,y0,z0),(x,y0,z0),(x,y1,z0),(-x,y1,z0)],'dark',(0,0,-1))
    h=[(-x-1,y0,z1+2),(x+1,y0,z1+2),(x+1,y1+2,z1+.2),(-x-1,y1+2,z1+.2)]; b.patch(h,'light',(0,.4,1)); g=[(p[0],p[1],p[2]-.7) for p in h]; b.patch(g,'dark',(0,-.4,-1)); b.patch([g[3],g[2],h[2],h[3]],'mid',(0,1,0))
    for k,(i,j) in enumerate(((0,3),(1,2))): b.patch([g[i],g[j],h[j],h[i]],'mid',(-1 if k==0 else 1,0,0))
    b.box((x-.05,3.6,-3),(x+.7,7.6,4),'dark','x-')                              # the latch
    for zz in(-9,8): b.box((-x-.6,y1-1.6,zz),(-x+.05,y1+.3,zz+3.),'dark','x+')  # the hinges
    b.lathe((-5,5.6,z0),((1.5,-2.2),(1.5,0)),8,'dark',cap=False); b.box((-5.8,4.8,-27),(-4.2,6.4,-17.2),'dark','z+'); b.box((-5.8,0,-27.6),(-4.2,6.4,-26.),'dark','y-')  # gland and cable
    m=(5,5.6); b.lathe((*m,z1+1.2),((1.9,0),(1.9,2),(1.25,2.4),(1.25,34),(.9,34.4)),8,'metal',colours=['dark','dark','metal','metal','metal'])   # the mast
    zb=z1+27; b.box((m[0]-1.9,m[1]-1.9,zb-1.8),(m[0]+1.9,m[1]+1.9,zb+1.8),'dark'); b.box((m[0]-.7,m[1]-7,zb-.7),(m[0]+.7,m[1]+36,zb+.7),'metal')                         # the boom
    for k,(yy,l) in enumerate(((-6,17),(2.6,15.5),(12,14),(20,13),(28,12),(35,11))): b.box((m[0]-l,m[1]+yy-.4,zb+.5),(m[0]+l,m[1]+yy+.4,zb+1.3),'metal')
    b.box((m[0]-2.2,m[1]+1.2,zb-1.5),(m[0]+2.2,m[1]+4,zb+1.6),'dark')            # the feed, its lead down the mast
    b.box((m[0]-.35,m[1]+1.2,z1+2),(m[0]+.35,m[1]+1.9,zb-1.4),'dark','z-')
    lo,hi=(5.6,y1-.05,9),(8.8,y1+1.5,12.2)                                       # the lamp, a texture of its own
    b.box((4.9,y1-.02,8.3),(9.5,y1+.4,12.9),'dark','y-')
    for ax,sg in((0,0),(0,1),(2,0),(2,1),(1,1)):
        u,v=(ax+1)%3,(ax+2)%3; e=(lo,hi); P=[]
        for a,c in((0,0),(1,0),(1,1),(0,1)): p=[0]*3; p[ax]=e[sg][ax]; p[u]=e[a][u]; p[v]=e[c][v]; P.append(p)
        o=[0]*3; o[ax]=1 if sg else -1; b.M.poly(P,[(.1+.8*a,.1+.8*c) for a,c in((0,0),(1,0),(1,1),(0,1))],1,o)
    return b
def lamp(on):
    im=Image.new('RGB',(16,16),(70,255,90) if on else (255,54,34)); d=ImageDraw.Draw(im); d.rectangle((0,0,15,15),outline=(30,150,44) if on else (150,24,16)); d.rectangle((4,4,7,6),fill=(200,255,206) if on else (255,190,176)); return im
BOXES=[((-14,0,-20),(14,10.2,17)),((3.1,3.7,17),(6.9,7.5,51)),((-9,-1,41),(19,42,44))]
def pic(b,on,yaw,pitch,sz=620,k=7.):
    import render; p,n,t,i,m=b.M.arrays(); p=p.copy(); p[:,2]+=3
    return radio.render3(p,n,t,i,m,[np.array(b.T.im).astype('f4'),np.array(lamp(on)).astype('f4')],yaw,pitch,sz,k)
if __name__=='__main__':
    b=build(); p,n,t,i,m=b.M.arrays(); print(len(p),'points',len(i),'faces',p.min(0),p.max(0)); o=Image.new('RGB',(1860,620))
    for k,(on,y,pt) in enumerate(((True,np.pi/2-.5,.22),(False,np.pi/2+.7,.25),(True,np.pi/2,.02))): o.paste(pic(b,on,-y if False else y,pt),(620*k,0))
    o.save(sys.argv[1])
