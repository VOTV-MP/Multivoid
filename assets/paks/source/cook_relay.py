"""assets/paks/signal_module.pak: the signal module and its lamp. cook_relay.py <out dir> <pak>"""
import sys,numpy as np,relay,radio,cooklib as c,pak
def main(out,pk):
    b=relay.build(); p,n,t,i,m=b.M.arrays(); N='signalmodule'; p,n,i,bx=c.to_engine(0,p,n,i,m,relay.BOXES)
    f={'tex_'+N:c.texture('tex_'+N,radio.ATLAS.im),'inst_'+N:c.material('inst_'+N,'tex_'+N)}
    for k,on in(('lampon',True),('lampoff',False)): v=f'{N}_{k}'; f['tex_'+v]=c.texture('tex_'+v,relay.lamp(on)); f['inst_'+v]=c.material('inst_'+v,'tex_'+v,(4.,(1.,1.,1.)))
    f[N]=c.mesh(N,[c.GP+'inst_'+N,c.GP+'inst_'+N+'_lampoff'],p,n,t,i,m,bx)
    c.save(out+'/VotV/Content/Mods/VOTVCoop',f); print(pak.write(out,pk),'files',pk)
if __name__=='__main__': main(*sys.argv[1:])
