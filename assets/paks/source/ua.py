import struct,sys,os
sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
import pakx,pakls
class R:
    def __init__(s,b,o=0): s.b=b;s.o=o
    def u(s,f):
        v=struct.unpack_from('<'+f,s.b,s.o); s.o+=struct.calcsize('<'+f); return v[0] if len(v)==1 else v
    def i(s): return s.u('i')
    def st(s):
        l=s.i()
        if l==0: return ''
        if l<0: v=s.b[s.o:s.o-2*l-2].decode('utf-16le','replace'); s.o-=2*l; return v
        v=s.b[s.o:s.o+l-1].decode('latin1'); s.o+=l; return v
class A:
    def __init__(s,name,p=pakx.P):
        fs=pakls.files(p)[4]; m=[q for q in fs if q.lower().endswith(name.lower()+'.uasset')]
        assert m,name
        s.path=m[0]; h=pakx.get(m[0],p); x=pakx.get(m[0][:-6]+'uexp',p); s.hs=len(h); s.b=h+x; s.h=h; s.x=x
        r=R(s.b); tag,leg,ue3,ver,lic=r.u('IiiII'); n=r.i(); r.o+=20*n; s.total=r.i(); s.folder=r.st(); s.flags=r.u('I')
        nc,no=r.u('ii'); gt=r.u('ii'); ec,eo,ic,io,dep=r.u('iiiii'); s.meta=(nc,no,ec,eo,ic,io,dep)
        q=R(s.b,no); s.n=[]
        for _ in range(nc): s.n.append(q.st()); q.o+=4
        q=R(s.b,io); s.imp=[]
        for _ in range(ic):
            cp=s.fn(q);cl=s.fn(q);ou=q.i();on=s.fn(q); s.imp.append((cp,cl,ou,on))
        q=R(s.b,eo); s.exp=[]
        for _ in range(ec):
            cl,su,te,ou=q.u('iiii'); on=s.fn(q); fl=q.u('I'); sz,of=q.u('qq'); q.o+=12+16+4+4+4+20
            s.exp.append(dict(cls=cl,sup=su,outer=ou,name=on,size=sz,off=of,tmpl=te))
    def fn(s,q):
        a,b=q.u('iI'); return s.n[a]+(f'_{b-1}' if b else '') if 0<=a<len(s.n) else f'<bad{a}>'
    def ref(s,i):
        if i==0: return 'None'
        if i<0:
            return s.imp[-i-1][3]
        return s.exp[i-1]['name']
    def full(s,i):
        if i==0: return ''
        if i<0: e=s.imp[-i-1]; o=s.full(e[2]); return (o+'.' if o else '')+e[3]
        e=s.exp[i-1]; o=s.full(e['outer']); return (o+'.' if o else '')+e['name']
    # tagged properties
    def props(s,q):
        out={}
        while True:
            k=s.fn(q)
            if k=='None': return out
            t=s.fn(q); sz,ix=q.u('ii'); extra=None
            if t=='StructProperty': extra=s.fn(q); q.o+=16
            elif t=='BoolProperty': extra=q.u('B')
            elif t in('ByteProperty','EnumProperty'): extra=s.fn(q)
            elif t in('ArrayProperty','SetProperty'): extra=s.fn(q)
            elif t=='MapProperty': extra=(s.fn(q),s.fn(q))
            if q.u('B'): q.o+=16
            e=q.o+sz
            try: v=s.val(q,t,extra,sz)
            except Exception as ex: v=f'<{t} {ex}>'
            q.o=e; out[k if ix==0 else f'{k}[{ix}]']=v
    def val(s,q,t,x,sz):
        if t=='BoolProperty': return bool(x)
        if t=='IntProperty': return q.i()
        if t=='FloatProperty': return round(q.u('f'),5)
        if t=='NameProperty': return s.fn(q)
        if t=='StrProperty': return q.st()
        if t in('ObjectProperty','ClassProperty','InterfaceProperty'): return '&'+s.full(q.i())
        if t in('SoftObjectProperty','SoftClassProperty'): return '~'+s.fn(q)+':'+q.st()
        if t=='ByteProperty': return s.fn(q) if sz==8 else q.u('B')
        if t=='EnumProperty': return s.fn(q)
        if t=='TextProperty':
            q.u('I'); h=q.u('b')
            if h==-1: return q.st() if q.i() else ''
            if h==0: ns=q.st();k=q.st();return q.st()
            if h==11: return s.fn(q)+'/'+q.st()
            return f'<text{h}>'
        if t=='StructProperty':
            if x in('Vector','Rotator'): return tuple(round(a,3) for a in q.u('fff'))
            if x=='Vector2D': return q.u('ff')
            if x=='LinearColor': return tuple(round(a,3) for a in q.u('ffff'))
            if x=='Color': return q.u('BBBB')
            if x=='Quat': return q.u('ffff')
            if x=='Guid': return q.b[q.o:q.o+16].hex()
            if x=='IntPoint': return q.u('ii')
            if x in ('SoftObjectPath','SoftClassPath'): return '~'+s.fn(q)+':'+q.st()
            return s.props(q)
        if t in('ArrayProperty','SetProperty'):
            if t[0]=='S': q.i()
            n=q.i()
            if x=='StructProperty': s.fn(q);s.fn(q);q.u('ii');sn=s.fn(q);q.o+=16;q.u('B');return [s.val(q,'StructProperty',sn,0) for _ in range(n)]
            if x=='BoolProperty': return [bool(q.u('B')) for _ in range(n)]
            if x=='ByteProperty': return [q.u('B') for _ in range(n)] if sz==n+4 else [s.fn(q) for _ in range(n)]
            return [s.val(q,x,None,8 if x=='EnumProperty' else 4) for _ in range(n)]
        if t=='MapProperty':
            q.i(); n=q.i(); return [(s.val(q,x[0],'?',8),s.val(q,x[1],'?',8)) for _ in range(n)]
        return f'<{t}:{sz}>'
    def table(s):
        e=s.exp[-1] if len(s.exp)>1 and 0 else s.exp[0]; q=R(s.b,e['off']); s.props(q); q.i(); n=q.i(); d={}
        for _ in range(n): k=s.fn(q); d[k]=s.props(q)
        return d
CALL={}
def dis(a,fnidx):
    e=a.exp[fnidx]; q=R(a.b,e['off']); a.props(q); q.i(); # super handled below
    return q
class K:
    """Kismet expressions to text"""
    def __init__(s,a,q,end): s.a=a;s.q=q;s.start=q.o;s.end=end;s.mem=0
    def ob(s): s.mem+=8; return s.a.ref(s.q.i())
    def nm(s): s.mem+=12; return s.a.fn(s.q)
    def pp(s):
        n=s.q.i(); p=[s.a.fn(s.q) for _ in range(n)]; s.q.i(); s.mem+=8; return '.'.join(p)
    def b(s,f,m=None): s.mem+=struct.calcsize('<'+f); return s.q.u(f)
    def args(s):
        r=[]
        while True:
            x=s.ex()
            if x is None: return ', '.join(r)
            r.append(x)
    def ex(s):
        q=s.q; t=q.u('B'); s.mem+=1
        if t in(0,1,2,0x48,0x6c): return s.pp()
        if t==4: return 'return '+s.ex()
        if t==6: return f'goto {s.b("I")}'
        if t==7: o=s.b('I'); return f'if !({s.ex()}) goto {o}'
        if t==9: l=s.b('H'); return f'assert {s.ex()}' if s.b('B')+1 else ''
        if t==0xb: return 'nop'
        if t in(0xf,): p=s.pp(); d=s.ex(); return f'{d} = {s.ex()}'
        if t in(0x12,0x1a): 
            o=s.ex(); sk=s.b('I'); p=s.pp(); return f'{o}.{s.ex()}'
        if t==0x19: o=s.ex(); sk=s.b('I'); p=s.pp(); return f'{o}->{s.ex()}'
        if t in(0x13,): c=s.ob(); return f'metacast<{c}>({s.ex()})'
        if t in(0x14,0x5f,0x60,0x43,0x44): d=s.ex(); return f'{d} = {s.ex()}'
        if t==0x15: return 'endparmval'
        if t==0x16: return None
        if t==0x17: return 'self'
        if t==0x18: o=s.b('I'); return f'skip({s.ex()})'
        if t in(0x1b,0x45): n=s.nm(); return f'{n}({s.args()})'
        if t in(0x1c,0x46,0x68): n=s.ob(); return f'{n}({s.args()})'
        if t==0x63: s.ob(); return f'broadcast({s.args()})'
        if t in(0x1d,): return str(s.b('i'))
        if t==0x1e: return f"{s.b('f'):g}"
        if t==0x1f:
            o=q.o
            while q.b[q.o]: q.o+=1
            v=q.b[o:q.o].decode('latin1'); q.o+=1; s.mem+=len(v)+1; return repr(v)
        if t==0x34:
            o=q.o
            while q.b[q.o:q.o+2]!=b'\0\0': q.o+=2
            v=q.b[o:q.o].decode('utf-16le'); q.o+=2; s.mem+=2*len(v)+2; return repr(v)
        if t==0x20: return '&'+s.ob()
        if t==0x21: return "'"+s.nm()+"'"
        if t in(0x22,): return 'rot'+str(tuple(round(x,3) for x in s.b('fff')))
        if t==0x23: return 'vec'+str(tuple(round(x,3) for x in s.b('fff')))
        if t==0x24: return str(s.b('B'))
        if t==0x25: return '0'
        if t==0x26: return '1'
        if t==0x27: return 'true'
        if t==0x28: return 'false'
        if t==0x29:
            h=s.b('B'); 
            if h==0: return 'text()'
            if h in(1,): x=s.ex();s.ex();s.ex();return f'text({x})'
            if h==2 or h==3: return f'text({s.ex()})'
            if h==4: s.ob(); x=s.ex(); return f'textST({x},{s.ex()})'
        if t==0x2a: return 'null'
        if t==0x2b: return 'xf'+str(s.b('ffffffffff'))
        if t==0x2c: return str(s.b('B'))
        if t==0x2d: return 'nullI'
        if t==0x2e: c=s.ob(); return f'cast<{c}>({s.ex()})'
        if t==0x2f:
            st=s.ob(); s.b('i'); r=[]
            while True:
                x=s.ex()
                if x=='<ends>': return f'{st}{{{", ".join(r)}}}'
                r.append(x)
        if t==0x30: return '<ends>'
        if t==0x31:
            d=s.ex(); r=[]
            while True:
                x=s.ex()
                if x=='<enda>': return f'{d} = [{", ".join(r)}]'
                r.append(x)
        if t==0x32: return '<enda>'
        if t==0x33: return s.pp()
        if t==0x35: return str(s.b('q'))
        if t==0x36: return str(s.b('Q'))
        if t==0x38: k=s.b('B'); return s.ex() if k in(0x47,0x49) else f'prim{k:x}({s.ex()})'
        if t in(0x39,0x3b): d=s.ex(); s.b('i'); r=[]; 
        if t==0x39 or t==0x3b:
            while True:
                x=s.ex()
                if x in('<endset>','<endmap>'): return f'{d} = {{{", ".join(r)}}}'
                r.append(x)
        if t==0x3a: return '<endset>'
        if t==0x3c: return '<endmap>'
        if t in(0x3d,0x3f):
            s.pp(); 
            if t==0x3f: s.pp()
            s.b('i'); r=[]
            while True:
                x=s.ex()
                if x in('<endsc>','<endmc>'): return '{'+', '.join(r)+'}'
                r.append(x)
        if t==0x3e: return '<endsc>'
        if t==0x40: return '<endmc>'
        if t==0x65:
            s.pp(); s.b('i'); r=[]
            while True:
                x=s.ex()
                if x=='<endac>': return '['+', '.join(r)+']'
                r.append(x)
        if t==0x66: return '<endac>'
        if t==0x4a or t==0x5a: return '//'
        if t==0x4b: return 'deleg:'+s.nm()
        if t==0x4c: return f'push {s.b("I")}'
        if t==0x4e: return f'goto *{s.ex()}'
        if t==0x4d: return 'pop'
        if t==0x4f: return f'popif !({s.ex()})'
        if t==0x50: return 'BREAKPOINT'
        if t==0x51: return s.ex()
        if t in(0x52,0x54,0x55): c=s.ob(); return f'cast<{c}>({s.ex()})'
        if t==0x53: return '<EOS>'
        if t==0x5b: return f'sleep {s.b("i")}'
        if t==0x5c: d=s.ex(); return f'{d} += {s.ex()}'
        if t==0x5d: return f'clear {s.ex()}'
        if t==0x5e: s.b('I'); return s.ex()
        if t==0x61: n=s.nm(); d=s.ex(); return f'bind {d} := {s.ex()}.{n}'
        if t==0x62: d=s.ex(); return f'{d} -= {s.ex()}'
        if t==0x64: p=s.pp(); return f'{p} =P {s.ex()}'
        if t==0x42: p=s.pp(); return f'{s.ex()}.{p}'
        if t==0x67: return '~'+s.ex()
        if t==0x69:
            n,e=s.b('HI'); i=s.ex(); r=[]
            for _ in range(n): c=s.ex(); s.b('I'); r.append(f'{c}: {s.ex()}')
            return f'switch({i}){{{"; ".join(r)}; default {s.ex()}}}'
        if t==0x6a: return 'instr' if s.b('B')!=5 else 'instr '+s.nm()
        if t==0x6b: x=s.ex(); return f'{x}[{s.ex()}]'
        raise Exception(f'token {t:x} at {q.o}')
def fprop(a,q):
    t=a.fn(q); n=a.fn(q); q.u('I'); dim,es=q.u('ii'); fl=q.u('Q'); q.u('H'); a.fn(q); q.u('B'); x=''
    if t=='BoolProperty': q.o+=6
    elif t in('ObjectProperty','WeakObjectProperty','SoftObjectProperty','InterfaceProperty','LazyObjectProperty'): x=a.ref(q.i())
    elif t in('ClassProperty','SoftClassProperty'): q.i(); x=a.ref(q.i())
    elif t=='StructProperty': x=a.ref(q.i())
    elif t=='ByteProperty': x=a.ref(q.i())
    elif t=='EnumProperty': x=a.ref(q.i()); fprop(a,q)
    elif t in('ArrayProperty','SetProperty'): x=fprop(a,q)
    elif t=='MapProperty': x=(fprop(a,q),fprop(a,q))
    elif t in('DelegateProperty','MulticastInlineDelegateProperty','MulticastSparseDelegateProperty','MulticastDelegateProperty'): q.i()
    return (n,t,x,fl)
def func(a,i):
    e=a.exp[i]; q=R(a.b,e['off']); a.props(q); 
    if q.u('i'): q.o+=0   # object guid flag
    sup=q.i(); n=q.i(); q.o+=4*n; np=q.i(); ps=[fprop(a,q) for _ in range(np)]
    ms,ss=q.u('ii'); k=K(a,q,q.o+ss); out=[]
    while q.o<k.end:
        m=k.mem
        try: x=k.ex()
        except Exception as ex: out.append(f'{m:5d}: !! {ex}'); break
        out.append(f'{m:5d}: {x}')
    par=[p for p in ps if p[3]&0x80]
    loc=[p for p in ps if not p[3]&0x80]
    return par,loc,out
def struct_fields(a,i=0):
    e=a.exp[i]; q=R(a.b,e['off']); a.props(q); q.i(); q.i(); n=q.i(); q.o+=4*n; np=q.i(); return [fprop(a,q)[:3] for _ in range(np)]
if __name__=='__main__':
    a=A(sys.argv[1]); c=sys.argv[2]
    if c=='ls':
        for i,e in enumerate(a.exp): print(i,a.ref(e['cls']),a.full(i+1),e['size'])
    elif c=='imp':
        for i,x in enumerate(a.imp): print(-i-1,x[1],a.full(-i-1))
    elif c=='fn':
        for w in sys.argv[3:]:
            for i,e in enumerate(a.exp):
                if a.ref(e['cls'])=='Function' and (e['name'].lower()==w.lower() or w=='*'):
                    p,l,o=func(a,i); print(f"\n== {e['name']}({', '.join(x[1][:-8]+(':'+str(x[2]) if x[2] else '')+' '+x[0]+('&' if x[3]&0x100 else '') for x in p)})"); print('\n'.join(o))
    elif c=='cdo':
        for i,e in enumerate(a.exp):
            if e['name'].startswith('Default__') or len(sys.argv)>3 and sys.argv[3] in e['name']: print(e['name'],a.props(R(a.b,e['off'])))
    elif c=='struct': print(*struct_fields(a),sep='\n')
    elif c=='row':
        t=a.table(); print(len(t))
        for w in sys.argv[3:]:
            for k,v in t.items():
                if w.lower()==k.lower(): print(k,v)
    elif c=='rows': print(*a.table(),sep='\n')
