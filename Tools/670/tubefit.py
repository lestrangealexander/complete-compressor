import numpy as np
from scipy.optimize import least_squares
# JJ 6386 transfer curves read off the datasheet: (Vg, Va, Ia mA)
pts = {
 300: [(-2,50),(-5,35.2),(-10,23.9),(-15,16.3),(-20,12.1),(-25,8.9),(-30,6.6),(-35,4.9),(-40,3.5),(-45,2.4),(-50,1.65)],
 250: [(0,42.3),(-2,35.4),(-5,25.4),(-10,15.2),(-15,10.5),(-20,7.75),(-25,5.4),(-30,3.3),(-35,2.0),(-40,1.3),(-45,0.75),(-50,0.32)],
 200: [(0,32.3),(-2,25.4),(-5,15.0),(-10,8.1),(-15,5.9),(-20,4.5),(-25,3.0),(-30,1.85),(-35,0.7),(-40,0.27)],
 150: [(0,22.7),(-2,15.8),(-5,9.2),(-10,4.8),(-15,2.65),(-20,1.5),(-25,0.53)],
 100: [(0,12.6),(-2,6.5),(-5,3.7),(-10,1.5),(-15,0.64),(-20,0.2)],
}
data=np.array([(vg,va,i) for va,l in pts.items() for vg,i in l])
N=8
def model(p, vg, va):
    lw, lr, lmu0, lmu1, ls, ex = p
    mus=np.exp(np.linspace(lmu0,lmu1,N)); w=np.exp(lw+np.arange(N)*lr)
    s=np.exp(ls)
    tot=0
    for m,wj in zip(mus,w):
        x=vg+va/m
        sp=s*np.logaddexp(0,x/s)
        tot=tot+wj*sp**ex
    return tot
def res(p):
    m=model(p,data[:,0],data[:,1])
    return np.log(m+1e-6)-np.log(data[:,2])
best=None
for lmu0 in (np.log(2),np.log(3),np.log(4)):
  for lmu1 in (np.log(20),np.log(30),np.log(40)):
    p0=[np.log(0.05),-0.3,lmu0,lmu1,np.log(1.0),1.5]
    r=least_squares(res,p0,bounds=([-20,-3,np.log(0.5),np.log(5),np.log(0.05),1.0],[5,3,np.log(10),np.log(100),np.log(10),2.0]))
    if best is None or r.cost<best.cost: best=r
p=best.x
print('params',p, 'rms log err', np.sqrt(np.mean(best.fun**2)))
for va in pts:
    print(va, ' '.join(f'{vg}:{i}/{model(p,vg,va):.2f}' for vg,i in pts[va]))
def small(vg,va):
    i=model(p,vg,va); gm=(model(p,vg+1e-3,va)-model(p,vg-1e-3,va))/2e-3; ga=(model(p,vg,va+1e-3)-model(p,vg,va-1e-3))/2e-3
    return i,gm,1/ga,gm/ga
for vg,va in [(-1.92,100),(-2,150),(-10,230),(-20,230),(-30,230),(-40,230),(-60,230)]:
    i,gm,rp,mu=small(vg,va); print(f'Vg {vg} Va {va}: Ia {i:.2f} mA gm {gm:.3f} mA/V rp {rp:.1f}k mu {mu:.1f}  gm/Ia {gm/i:.3f}')
np.save('tube_p.npy',p)
