"""Plaintext noise simulation of the encrypted comparator (no OpenFHE).
Question: can Gaussian bootstrapping noise of the measured size make sign(f3^28) pick the wrong direction
at the minimum key gap (1/S = 2.68e-8)?

Noise model (assumption, not measured distribution):
  * every bootstrap adds independent N(0, sigma) to each slot;
  * inside sign: the input is bootstrapped once every BOOT_EVERY f3 steps (3 levels per f3, ~15 levels after
    bootstrap, boot when < 4 left -> every 4 f3), with a random start offset per comparison ("real"),
    or before EVERY f3 step ("worst");
  * the input diff also carries the accumulated D error: N(0, sigma_in).
sigma from boot_prec.py at ring 2^17, prec 17: max |err| 1.4e-9 over 2x2048 slots -> sigma ~ 1.4e-9/3.5 = 4e-10.

  python3 sim_noise.py single           failure rate of one comparison at key gap 1/2/4, sigma grid
  python3 sim_noise.py replay           replay queries 0-4 through the 35-layer network with the noisy comparator
"""
import argparse,numpy as np
import simd_topk as T

BOOT_EVERY=4

def noisy_sign(x,sigma,mode,rng,sigma_in=0.0):
    x=x+rng.normal(0,sigma_in,x.shape) if sigma_in else x.copy()
    off=rng.integers(0,BOOT_EVERY,x.shape)
    for k in range(T.IT):
        if mode in("real","worst"):
            hit=np.ones(x.shape,bool) if mode=="worst" else ((k+off)%BOOT_EVERY==0)
            x=np.where(hit,x+rng.normal(0,sigma,x.shape),x)
        x2=x*x;x=x*(35-35*x2+21*x2*x2-5*x2*x2*x2)/16
    return x

def cmd_single(a):
    rng=np.random.default_rng(a.seed);S=(64*256+1)*2048/0.9;n=a.samples
    print(f"min gap 1/S = {1/S:.3e}, samples {n} per cell, IT={T.IT}, boot every {BOOT_EVERY} f3 (real) / every f3 (worst)")
    for mode in ["real","worst"]:
        for sigma in a.sigmas:
            out=[]
            for g in [1,2,4]:
                s=noisy_sign(np.full(n,g/S),sigma,mode,rng,sigma_in=sigma*a.in_mult)
                out.append(f"gap{g}: wrong {np.sum(s<0)} partial(|s|<0.9) {np.sum(np.abs(s)<0.9)}")
            print(f"{mode:5s} sigma {sigma:.1e} (sigma/gap {sigma*S:.3f})  "+"  ".join(out),flush=True)

def cmd_replay(a):
    class A:n=2048;onehot=True
    sch=T.schedule(2048,8);tot_wrong=np.zeros(len(sch),int);bad=0;runs=0
    for qi in a.queries:
        key,S,Y0=T.instance(A,qi);truth=set(np.sort(key)[:8])
        for seed in range(a.seeds):
            rng=np.random.default_rng(1000*qi+seed);D,Ys=key/S,np.array(Y0);De,Ye=D.copy(),Ys.copy()
            for n,l in enumerate(sch):
                if n+1 in (10,19,28):De=De+rng.normal(0,a.sigma,De.shape);Ye=Ye+rng.normal(0,a.sigma,Ye.shape)
                h,lo,dr,_=l;i=np.where(lo>0)[0]
                we=(1+dr[i]*noisy_sign(De[i]-De[i+h],a.sigma,a.noise,rng))/2
                wt=(1+dr[i]*np.sign(De[i]-De[i+h]))/2                     # exact comparator on the SAME (noisy) state
                tot_wrong[n]+=int(np.sum(np.abs(we-wt)>0.5))
                De,Ye=_apply(De,Ye,i,h,we)
            got=set(np.rint(De[:8]*S).astype(np.int64));runs+=1;bad+=got!=truth
    print(f"noise {a.noise} sigma {a.sigma:.1e}: {runs} runs (queries {a.queries} x {a.seeds} seeds), wrong final top-8 set {bad}")
    print("wrong swaps per layer:",{n+1:int(c) for n,c in enumerate(tot_wrong) if c})
    print("total wrong swaps",int(tot_wrong.sum()),"of",runs*sum(int((l[1]>0).sum()) for l in sch),"comparisons")

def _apply(D,Y,i,h,w):
    D=D.copy();Y=Y.copy();df=D[i]-D[i+h];dy=Y[:,i]-Y[:,i+h]
    D[i]-=w*df;D[i+h]+=w*df;Y[:,i]-=w*dy;Y[:,i+h]+=w*dy;return D,Y

if __name__=="__main__":
    p=argparse.ArgumentParser();p.add_argument("mode",choices=["single","replay"])
    p.add_argument("--samples",type=int,default=1_000_000);p.add_argument("--seed",type=int,default=0)
    p.add_argument("--sigmas",type=float,nargs="+",default=[4e-10,1.4e-9,3e-9,6e-9,1e-8,2e-8])
    p.add_argument("--in-mult",type=float,default=1.0,help="sigma of input error = in_mult*sigma")
    p.add_argument("--sigma",type=float,default=4e-10);p.add_argument("--noise",default="real",choices=["real","worst"])
    p.add_argument("--queries",type=int,nargs="+",default=[0,1,2,3,4]);p.add_argument("--seeds",type=int,default=20)
    a=p.parse_args()
    if a.mode=="single":cmd_single(a)
    else:cmd_replay(a)
