import numpy as np, subprocess, sys, json
from scipy.optimize import least_squares
PROBE='./m670_probe'
base=json.load(open('tube_best.json'))   # tube + circuit overrides
C3=[(0,0.0,0.3),(5,3.6,1),(10,4.6,1),(15,5.3,1),(20,5.9,1),(25,6.0,1)]
C2=[(0,0.0,0.3),(5,3.2,1),(10,5.8,1),(15,7.8,1),(20,9.8,1),(25,11.1,1)]
C5=[(0,0.0,0.3),(5,5.0,0.5),(10,9.4,1),(15,9.8,0.7),(20,10.0,0.7),(25,10.1,1)]
C4=[(-5,-8.4,1),(0,-5.2,1),(5,-3.0,1),(10,-1.6,1),(15,-0.5,1),(20,-0.1,1),(25,0.0,1)]
DC5,DC4=1.0,9.0
def run(args, pts):
    inp='\n'.join(f'{a} {d} {i}' for a,d,i in pts)
    r=subprocess.run([PROBE,'pts']+[f'{k}={v}' for k,v in args.items()],input=inp,capture_output=True,text=True)
    return np.array([[float(x) for x in l.split()] for l in r.stdout.strip().split('\n')])
def unpack(q):
    scK,scW,pccw,pcw,ac2=q
    a=dict(base); a.update(scK=scK,scW=scW,phiCcw=pccw,phiCw=pcw); return a,ac2,5.0
def resid(q, verbose=False):
    a,ac2,dcf=unpack(q)
    pts=[];tg=[];w=[];lab=[]
    for (curve,ac,dc,name) in ((C3,10,dcf,'3'),(C2,ac2,10,'2'),(C5,10,DC5,'5'),(C4,10,DC4,'4')):
        for i,o,wt in curve: pts.append((ac,dc,i)); tg.append(o); w.append(wt); lab.append(name)
    out=run(a,pts)
    r=(out[:,0]-np.array(tg))*np.array(w)
    if verbose:
        for p,t,o,l in zip(pts,tg,out,lab): print(f'curve {l} in {p[2]:5.1f}: out {o[0]:6.2f} (target {t:5.1f}) GR {o[1]:5.2f}')
    return r
if __name__=='__main__':
    q0=np.array([6.5,1.0,20.0,1.2,4.0])
    if len(sys.argv)>1 and sys.argv[1]=='eval':
        q=np.array([float(x) for x in sys.argv[2:]]) if len(sys.argv)>2 else q0
        r=resid(q,True); print('rms',np.sqrt(np.mean(r**2))); sys.exit()
    r=least_squares(resid,q0,bounds=([1,0.2,5,0.3,0.5],[40,5,60,8,10]),diff_step=1e-2,max_nfev=60,verbose=1)
    print('q',list(r.x)); resid(r.x,True)
    json.dump(list(r.x),open('sc_best.json','w'))
