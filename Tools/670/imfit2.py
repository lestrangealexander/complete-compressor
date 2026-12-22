import numpy as np, sys, time
from scipy.optimize import least_squares
import imfit as F
N=int(sys.argv[1])
# free parameterisation: log weights (mA) and log mus per section, s, ex
def unpack(q):
    lw=q[:N]; lmu=q[N:2*N]; ls=q[2*N]; ex=q[2*N+1]
    return lw,lmu,ls,ex
def mkq(q):
    lw,lmu,ls,ex=unpack(q)
    mus=np.exp(lmu); w=np.exp(lw)*1e-3; s=np.exp(ls)
    def ia(vgk,vak):
        tot=0; gm=0; ga=0
        for m,wk in zip(mus,w):
            x=(vgk+vak/m)/s
            sp=s*np.logaddexp(0,x); sig=0.5*(1+np.tanh(0.5*x))
            v=wk*sp**ex; d=wk*ex*sp**(ex-1)*sig
            tot=tot+v; gm=gm+d; ga=ga+d/m
        return tot,gm,ga
    return ia
F.M=2048; F.t=np.arange(F.M)/F.M; F.s60=np.sin(2*np.pi*F.t); F.s7=np.sin(2*np.pi*117*F.t)
def resid(q):
    ia=mkq(q)
    g0=F.smallgain(ia,0.0)
    out=[]
    cache={}
    for o,lst in F.IMT.items():
        for gr,imv in lst:
            if gr not in cache: cache[gr]=F.vc_for(ia,gr,g0)
            vc=cache[gr]; g=F.smallgain(ia,vc)
            im=F.im_at(ia,vc,o,g)
            wgt=1.0 if imv>=0.5 else 0.3
            out.append(wgt*np.log(max(im,1e-4)/imv))
    v,_,_=ia(F.cdata[:,0],F.cdata[:,1])
    cr=np.log(v+1e-9)-np.log(F.cdata[:,2])
    return np.concatenate([np.array(out)*0.7, cr*2.0])
p4=np.load('tube_p4.npy')
lw,lr,lmu0,lmu1,ls,ex=p4
mus0=np.exp(np.linspace(np.log(2.6),lmu1,N)); 
w0=np.interp(np.log(mus0),np.linspace(lmu0,lmu1,4),lw+np.arange(4)*lr)
q0=np.concatenate([w0, np.log(mus0), [ls, ex]])
r0=resid(q0); print('start cost',0.5*np.sum(r0**2),flush=True)
lb=np.concatenate([np.full(N,-15),np.full(N,np.log(1.5)),[np.log(0.3),1.0]])
ub=np.concatenate([np.full(N,5),np.full(N,np.log(120)),[np.log(20),2.5]])
r=least_squares(resid,q0,bounds=(lb,ub),diff_step=1e-3,max_nfev=400,verbose=1)
np.save(f'tube_q{N}.npy',r.x)
lw,lmu,ls,ex=unpack(r.x)
print('w(A)',np.exp(lw)*1e-3); print('mu',np.exp(lmu)); print('s',np.exp(ls),'ex',ex)
ia=mkq(r.x)
v,_,_=ia(F.cdata[:,0],F.cdata[:,1]); print('curve rms',np.sqrt(np.mean((np.log(v)-np.log(F.cdata[:,2]))**2)))
F.mk=lambda p,N: ia
F.evaluate(None,N,verbose=True)
