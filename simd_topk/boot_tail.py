"""Measure the TAIL of the CKKS bootstrapping error (rare large per-slot errors), same parameters as simd_topk.py.
Why: 128-bit one-hot query 2 had one wrong-direction compare at layer 14, but sim_noise.py shows Gaussian noise of
the size boot_prec.py measured (max 1.4e-9 over 2x2048 slots) never flips a compare; a flip needs ~6e-9.
  python3 boot_tail.py --logring 13 --reps 5                       quick check (non-secure)
  python3 boot_tail.py --secure --prec 17 --reps 200               ring chosen by OpenFHE (expected 2^17)
Input = the real sign input of query 2, layer 14 (diff on lo slots, 0.5 elsewhere), encrypted fresh each rep at
level depth-2 (same as boot_prec.py), then EvalBootstrap(ct, 2, prec). Decryption is only used to measure error.
Per-slot |error| of every rep is saved to out/boot_tail_<ring>_p<prec>.npy (float32, reps x N)."""
import argparse,os,time
import numpy as np
import simd_topk as T

THR=[3e-9,6e-9,1e-8,1.34e-8]          # 6e-9 = sigma where sim_noise.py starts to flip; 1.34e-8 = half the min gap

def sign_input(a,qi=2,layer=14):
    key,S,Ys=T.instance(a,qi);D=key/S;sch=T.schedule(a.n,8)
    for l in sch[:layer-1]:D,Ys=T.check(D,Ys,l)
    h,lo,_,_=sch[layer-1];x=(D-np.roll(D,-h))*lo+0.5*(1-lo);return x,1/S

def main():
    p=argparse.ArgumentParser(description=__doc__,formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--n",type=int,default=2048);p.add_argument("--logring",type=int,default=13)
    p.add_argument("--secure",action="store_true");p.add_argument("--depth",type=int,default=36)
    p.add_argument("--scale",type=int,default=59);p.add_argument("--budget",type=int,nargs=2,default=[3,3])
    p.add_argument("--prec",type=int,default=17);p.add_argument("--reps",type=int,default=200)
    a=p.parse_args();a.onehot=True;a.kout=[8]
    x,gap=sign_input(a);he=T.HE(a,{1});cc=he.cc
    small=np.abs(x)<1e-6
    print(f"min gap {gap:.3e}; input: {small.sum()} slots with |x|<1e-6, range [{x.min():.3f},{x.max():.3f}]",flush=True)
    os.makedirs("out",exist_ok=True);f=f"out/boot_tail_{he.ring}_p{a.prec}.npy";E=[];t0=time.time()
    for r in range(a.reps):
        c=cc.Encrypt(he.kp.publicKey,cc.MakeCKKSPackedPlaintext([float(v) for v in x],1,a.depth-2))
        b=cc.EvalBootstrap(c,2,a.prec)
        try:e=np.abs(he.dec(b)-x)
        except RuntimeError:print(f"rep {r}: decryption failed",flush=True);continue
        E.append(e.astype(np.float32));A=np.array(E);np.save(f,A)
        print(f"rep {r+1}/{a.reps} max {e.max():.2e} (all {A.max():.2e})  "+" ".join(f">{t:.3g}:{int((A>t).sum())}" for t in THR)
              +f"  {time.time()-t0:.0f}s RSS {T.rss():.2f} GB",flush=True)
    A=np.array(E).ravel();s=A.std()
    print(f"SUMMARY ring {he.ring} prec {a.prec}: {len(A)} slot-samples, mean {A.mean():.2e}, std {s:.2e}, "
          f"p99.9 {np.quantile(A,0.999):.2e}, p99.99 {np.quantile(A,0.9999):.2e}, max {A.max():.2e} ({A.max()/gap:.3f} gap); "
          +" ".join(f">{t:.3g}:{int((A>t).sum())}" for t in THR),flush=True)
    sm=np.array(E)[:,small].ravel()
    if len(sm):print(f"SUMMARY small-input slots (|x|<1e-6): {len(sm)} samples, max {sm.max():.2e}",flush=True)

if __name__=="__main__":main()
