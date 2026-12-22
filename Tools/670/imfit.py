import numpy as np, sys, time
from scipy.optimize import least_squares
exec(open('tubefit.py').read().split('data=')[0])   # pts (curve data)
cdata=np.array([(vg,va,i*1e-3) for va,l in pts.items() for vg,i in l])
IMT={0:[(0,0.2),(10,0.4),(14,0.5),(16,0.8),(18,1.8),(19,3.0),(20,5)],
     4:[(0,0.2),(8,0.4),(12,0.7),(14,1.1),(16,2.0),(18,4.0),(19.5,8.5)],
     8:[(0,0.2),(8,0.6),(12,1.4),(14,2.2),(16,4.0),(18,8.0)],
     12:[(0,0.25),(6,0.6),(10,1.6),(12,2.5),(14,4.2),(16,7.6)],
     16:[(0,0.5),(4,1.0),(6,1.5),(10,3.0),(12,4.6),(14,8.5)],
     20:[(0,1.5),(2,2.0),(4,2.4),(6,3.0),(8,4.6),(10,7.6)],
     24:[(0,4.0),(2,4.7),(4,5.8),(6,7.5)]}
n=4; Rk=705.0; Vbal=-3.1; B=230.0; Vb=-7.2; outRatio=5.774
RL=1/(1/600+1/1000); Raa=outRatio**2*RL
def mk(p,N):
    lw, lr, lmu0, lmu1, ls, ex = p[:6]
    mus=np.exp(np.linspace(lmu0,lmu1,N)); w=np.exp(lw+np.arange(N)*lr)*1e-3; s=np.exp(ls)
    def ia(vgk,vak):
        tot=0; gm=0; ga=0
        for m,wk in zip(mus,w):
            x=(vgk+vak/m)/s
            sp=s*np.logaddexp(0,x); sig=0.5*(1+np.tanh(0.5*x))
            v=wk*sp**ex; d=wk*ex*sp**(ex-1)*sig
            tot=tot+v; gm=gm+d; ga=ga+d/m
        return tot,gm,ga
    return ia
def solve(ia, vc, vg):
    vg=np.asarray(vg,float); vc=np.broadcast_to(np.asarray(vc,float),vg.shape)
    vkc=np.full(vg.shape,10.0); vd=np.zeros(vg.shape)
    for it in range(40):
        gp=Vb-vc+vg; gn=Vb-vc-vg
        iP,gmP,gaP=ia(gp-vkc,B-0.5*vd-vkc); iN,gmN,gaN=ia(gn-vkc,B+0.5*vd-vkc)
        iP*=n;gmP*=n;gaP*=n;iN*=n;gmN*=n;gaN*=n
        f1=vkc-Vbal-0.5*Rk*(iP+iN); f2=vd-0.5*Raa*(iP-iN)
        j11=1+0.5*Rk*(gmP+gaP+gmN+gaN); j12=0.25*Rk*(gaP-gaN)
        j21=0.5*Raa*((gmP+gaP)-(gmN+gaN)); j22=1+0.25*Raa*(gaP+gaN)
        det=j11*j22-j12*j21
        dk=(f1*j22-f2*j12)/det; dd=(j11*f2-j21*f1)/det
        vkc=np.clip(vkc-dk,Vbal-10,B); vd=np.clip(vd-dd,-2*B,2*B)
        if np.max(np.abs(dd))<1e-7 and np.max(np.abs(dk))<1e-8: break
    return vd/outRatio
def smallgain(ia,vc):
    e=1e-3; return (solve(ia,vc,np.array([e]))[0]-solve(ia,vc,np.array([-e]))[0])/(2*e)
M=4096; t=np.arange(M)/M  # one 60 Hz period
s60=np.sin(2*np.pi*t); s7=np.sin(2*np.pi*117*t)
def im_at(ia,vc,outdbm,g):
    pk=0.7746*np.sqrt(2)*10**(outdbm/20)
    a=pk/g
    for it in range(4):
        y=solve(ia,vc,a*(0.8*s60+0.2*s7))
        Y=np.abs(np.fft.rfft(y))*2/M
        opk=Y[1]+Y[117]
        a*=pk/opk
    y=solve(ia,vc,a*(0.8*s60+0.2*s7)); Y=np.abs(np.fft.rfft(y))*2/M
    sb=sum((Y[117+k]+Y[117-k])**2 for k in range(1,5))
    return 100*np.sqrt(sb)/Y[117]
def vc_for(ia,gr,g0):
    lo,hi=0.0,250.0
    for it in range(40):
        mid=0.5*(lo+hi)
        if 20*np.log10(g0/max(1e-12,abs(smallgain(ia,mid))))<gr: lo=mid
        else: hi=mid
    return 0.5*(lo+hi)
def evaluate(p,N,verbose=False):
    ia=mk(p,N)
    g0=smallgain(ia,0.0)
    res=[]
    cache={}
    for out,lst in IMT.items():
        for gr,imv in lst:
            if gr not in cache: cache[gr]=vc_for(ia,gr,g0)
            vc=cache[gr]
            g=smallgain(ia,vc)
            im=im_at(ia,vc,out,g)
            wgt=1.0 if imv>=0.5 else 0.3
            res.append(wgt*np.log(max(im,1e-4)/imv))
            if verbose: print(f'out {out:3} GR {gr:5.1f} Vc {vc:6.2f}  IM model {im:6.3f}% target {imv}%')
    return np.array(res)
def curve_res(p,N):
    ia=mk(p,N)
    v,_,_=ia(cdata[:,0],cdata[:,1])
    return np.log(v+1e-9)-np.log(cdata[:,2])
if __name__=='__main__':
    N=int(sys.argv[1]) if len(sys.argv)>1 else 4
    p0=np.load('tube_p4.npy') if N==4 else None
    if p0 is None:
        p4=np.load('tube_p4.npy'); p0=p4.copy(); p0[2]=np.log(3.0)
    t0=time.time()
    r=evaluate(p0,N,verbose=True); print('IM rms',np.sqrt(np.mean(r**2)),'curve rms',np.sqrt(np.mean(curve_res(p0,N)**2)),time.time()-t0,'s')
