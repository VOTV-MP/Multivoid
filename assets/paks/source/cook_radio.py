"""assets/paks/walkie.pak: every state of the walkie-talkie. cook_radio.py <out dir> <pak>"""
import sys,numpy as np,radio,cooklib as c,pak
FRONT=np.array([1.,1,1]); BACK=np.array([-1.,-1,1]); UP=np.array([0,0,.5])   # the hand shows the side at +X: the display, or the open bay
CHARGE=['walkie_lcd','walkie_lcd0','walkie_lcd1','walkie_lcd2','walkie_lcd3','walkie_lcd4']
def main(out,pk):
    GP=c.GP; NB='/Game/meshes/newbattery/'; states=dict(walkie=(radio.build(),FRONT,['walkie_lcd']),walkie_off=(radio.build(),FRONT,['walkie_lcd_off']),walkie_empty=(radio.build(True),BACK,['walkie_lcd_off']),
        walkie_open=(radio.build(True,True),BACK,['walkie_lcd_off',NB+'inst_newbattery']),walkie_open_acc=(radio.build(True,True),BACK,['walkie_lcd_off',NB+'inst_newbatteryC']))
    f={'tex_walkie':c.texture('tex_walkie',radio.ATLAS.im),'inst_walkie':c.material('inst_walkie','tex_walkie')}
    for k,n in enumerate(CHARGE+['walkie_lcd_off']):
        on=n!='walkie_lcd_off'; f['tex_'+n]=c.texture('tex_'+n,radio.glow(k-1 if k else None,on)); f['inst_'+n]=c.material('inst_'+n,'tex_'+n,(1.6,(1.,1.,1.)) if on else None)
    for n,(b,turn,m) in states.items():
        p,nn,t,i,s=b.M.arrays(); body=[(-3.4,-4.75,-.5),(3.4,4.75,17.7)]; ant=[(-1.4,1.8,17.7),(0,3.4,30.6)]; bx=[body,ant]+([[(-6.2,2.6,2.2),(-3.2,7.8,14.4)]] if turn is BACK else [])
        p,nn,i,bx=c.to_engine(1,p,nn,i,s,bx,keep=(2,)); p=(p*turn+UP).astype('f4'); nn=(nn*turn).astype('f4')
        q=[(np.minimum(*(np.array(x)*turn+UP for x in z)),np.maximum(*(np.array(x)*turn+UP for x in z))) for z in bx]
        f[n]=c.mesh(n,[x if x[0]=='/' else GP+'inst_'+x for x in ['walkie']+m],p,nn,t,i,s,q)
    c.save(out+'/VotV/Content/Mods/VOTVCoop',f); print(pak.write(out,pk),'files',pk)
if __name__=='__main__': main(*sys.argv[1:])
