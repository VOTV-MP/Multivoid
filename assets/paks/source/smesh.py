"""Cooked UE4.27 StaticMesh payload: parse to a dict, write back."""
import struct,sys,os
sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
class C:  # cursor reading
    def __init__(s,b,o=0): s.b=b;s.o=o
    def u(s,f):
        v=struct.unpack_from('<'+f,s.b,s.o); s.o+=struct.calcsize('<'+f); return v[0] if len(v)==1 else v
    def raw(s,n): v=s.b[s.o:s.o+n]; assert len(v)==n,(n,len(v)); s.o+=n; return v
    def bulk(s): e,c=s.u('ii'); return (e,s.raw(e*c))
def wbulk(x): e,d=x; return struct.pack('<ii',e,len(d)//e if e else 0)+d
def rib(c): w=c.u('i'); d=c.bulk(); x=c.u('i'); return dict(w=w,d=d,x=x)
def wib(i): return struct.pack('<i',i['w'])+wbulk(i['d'])+struct.pack('<i',i['x'])
def rsamp(c):
    n=c.u('i'); p=c.raw(4*n); m=c.u('i'); a=c.raw(4*m); return (p,a,c.raw(4))
def wsamp(s): return struct.pack('<i',len(s[0])//4)+s[0]+struct.pack('<i',len(s[1])//4)+s[1]+s[2]
def parse(b,o,end):
    c=C(b,o); m={}
    m['guidflag']=c.u('i'); m['strip']=c.raw(2); m['cooked']=c.u('i'); m['body'],m['nav']=c.u('ii'); m['light']=c.raw(16)
    n=c.u('i'); m['sockets']=[c.u('i') for _ in range(n)]
    nl=c.u('i'); m['lods']=[]
    for _ in range(nl):
        l={'strip':c.raw(2)}; ns=c.u('i'); l['sec']=[list(c.u('iiiiiiiii')) for _ in range(ns)]
        l['dev'],l['cookedout'],l['inl']=c.u('fii')
        assert l['inl'] and not l['cookedout'],l
        l['bstrip']=c.raw(2); l['pstride'],l['pn']=c.u('ii'); l['pos']=c.bulk()
        l['vstrip']=c.raw(2); l['ntc'],l['vn'],l['fulluv'],l['hitan']=c.u('iiii'); l['tan']=c.bulk(); l['uv']=c.bulk()
        l['cstrip']=c.raw(2); l['cstride'],l['cn']=c.u('ii'); l['col']=c.bulk() if l['cn'] else None
        cls=l['bstrip'][1]; l['ib']=rib(c)
        l['rib']=rib(c) if not cls&4 else None
        l['dib']=rib(c)
        l['rdib']=rib(c) if not cls&4 else None
        l['wib']=rib(c) if not l['bstrip'][0]&1 else None
        l['aib']=rib(c) if not cls&1 else None
        l['rt']=c.bulk() if not cls&8 else None
        l['samp']=[rsamp(c) for _ in range(ns)]; l['asamp']=rsamp(c); l['sizes']=c.u('iii'); m['lods'].append(l)
    m['ninl']=c.u('B'); m['dfstrip']=c.raw(2); m['df']=[]
    if not m['dfstrip'][0]&2:
        for _ in range(nl):
            v=c.u('i'); assert v==0,'distance field present'; m['df'].append(v)
    m['bounds']=c.u('fffffff'); m['share']=c.u('i'); m['ss']=[c.u('if') for _ in range(8)]
    m['rest']=c.raw(end-c.o); return m
def write(m):
    p=struct.pack; r=p('<i',m['guidflag'])+m['strip']+p('<iii',m['cooked'],m['body'],m['nav'])+m['light']+p('<i',len(m['sockets']))+b''.join(p('<i',x) for x in m['sockets'])+p('<i',len(m['lods']))
    for l in m['lods']:
        r+=l['strip']+p('<i',len(l['sec']))+b''.join(p('<iiiiiiiii',*s) for s in l['sec'])+p('<fii',l['dev'],l['cookedout'],l['inl'])
        r+=l['bstrip']+p('<ii',l['pstride'],l['pn'])+wbulk(l['pos'])+l['vstrip']+p('<iiii',l['ntc'],l['vn'],l['fulluv'],l['hitan'])+wbulk(l['tan'])+wbulk(l['uv'])
        r+=l['cstrip']+p('<ii',l['cstride'],l['cn'])+(wbulk(l['col']) if l['cn'] else b'')
        for k in('ib','rib','dib','rdib','wib','aib'):
            if l[k] is not None: r+=wib(l[k])
        if l['rt'] is not None: r+=wbulk(l['rt'])
        r+=b''.join(map(wsamp,l['samp']))+wsamp(l['asamp'])+p('<iii',*l['sizes'])
    r+=p('<B',m['ninl'])+m['dfstrip']+b''.join(p('<i',x) for x in m['df'])+p('<fffffff',*m['bounds'])+p('<i',m['share'])+b''.join(p('<if',*x) for x in m['ss'])+m['rest']
    return r
