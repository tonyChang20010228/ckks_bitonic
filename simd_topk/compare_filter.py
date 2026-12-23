"""Plaintext comparison of local filters for CP-kNN with EXACT comparators, so only the algorithms differ.
Same data split, same 500 queries, same tie-break (dist*N + index) for every method. k = 5.
  paper     ObliviousFilter exactly as in ch.5 (PRF pivot, dir = 1[cnt >= K_out], PartitionByMask, TakeFirstK + dummies)
  interval  corrected, T independent public pivots (docs/meeting_1210/oblivious_filter.tex), prune target K = k
  sampled   corrected, one round, pivot = j-th smallest of 64 public samples (exp/ckks_fullenc, the CKKS-tested one)
  rounds    corrected, fixed-round quick-select with rank tracking (oblivious_quickselect.py, pivot rule "first")
  simd      SIMD bitonic top-K_out (simd_topk.py)
Success = all true top-5 are in the K_out output slots.  Output: out/compare_filter.csv
  python3 compare_filter.py [--queries 500] [--seeds 5]      seeds: independent pivot draws per query (random methods)"""
import argparse,csv,os,sys
from math import comb
import numpy as np
import simd_topk as S
sys.path.insert(0,"..")
from oblivious_quickselect import oblivious_qs_filter

K5=5
def paper(d,K,T,rng):
    """d: distinct keys. returns kept keys. dummies = inf. Lines follow Alg. ObliviousFilter / PartitionByMask"""
    C=d.astype(float)
    for _ in range(T):
        p=C[rng.integers(len(C))]
        m=C<p; direction=m.sum()>=K
        ms=m if direction else ~m                 # m_s = dir*m + (1-dir)*(1-m)
        kept=C[ms][:K]                            # PrefixSum + Scatter to r = 1..K_out, by position
        C=np.concatenate([kept,np.full(K-len(kept),np.inf)])
    return C
def interval(d,rank,K,T,rng):
    B=rank[rng.integers(len(d),size=T)]           # B(v) = number of keys below v
    ok=B[B>=K5]; h=ok.min() if len(ok) else len(d)
    return d[rank<h][:K]
def sampled(d,K,rng,s=64):
    N=len(d);j=max(1,round((K5+K)/2*(s+1)/(N+1)))
    p=np.sort(d[rng.choice(N,s,replace=False)])[j-1]
    return d[d<=p][:K]
def sampled_fail(N,K,s=64):
    j=max(1,round((K5+K)/2*(s+1)/(N+1)))
    return 1-sum(comb(r-1,j-1)*comb(N-r,s-j) for r in range(K5,K+1))/comb(N,s)

if __name__=="__main__":
    a=argparse.ArgumentParser(description=__doc__,formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("--queries",type=int,default=500);a.add_argument("--seeds",type=int,default=5)
    a.add_argument("--kout",type=int,nargs="+",default=[8,16,32,64,128,256]);a=a.parse_args()
    X,y,Q,_=S.load();Q=Q[:a.queries];n=len(X);NP=2048;bound=64*256
    dist=((Q[:,None,:]-X[None])**2).sum(2)
    full=np.array([S.make_key(r,NP,bound)[0] for r in dist]);Sc=S.make_key(dist[0],NP,bound)[1]
    key=full[:,:n];top=np.sort(key,1)[:,:K5];rank=np.argsort(np.argsort(key,1),1)
    lab=np.zeros((n,1));rows=[]
    def report(method,T,K,ok,runs,note=""):
        r=dict(method=method,T=T,K_out=K,success=int(ok),runs=runs,rate=round(100*ok/runs,2),note=note);rows.append(r)
        print(f"K_out={K:3d} {method:9s} T={T!s:>3s}  {ok}/{runs} = {r['rate']:6.2f}%  {note}",flush=True)
    has=lambda out,i:np.isin(top[i],out).all()
    for K in a.kout:
        D,Y=full/Sc,np.zeros((len(Q),NP))
        for l in S.schedule(NP,K):D,Y=S.plain_layer(D,Y,l)
        got=np.round(D[:,:K]*Sc).astype(np.int64)
        report("simd","-",K,sum(has(got[i],i) for i in range(len(Q))),len(Q))
        R=len(Q)*a.seeds
        gens=lambda:((i,np.random.default_rng([sd,i])) for sd in range(a.seeds) for i in range(len(Q)))
        for T in(1,10,32):report("paper",T,K,sum(has(paper(key[i],K,T,g),i) for i,g in gens()),R)
        for T in(10,32):report("interval",T,K,sum(has(interval(key[i],rank[i],K,T,g),i) for i,g in gens()),R,
                               f"theory {100*(1-(1-(K-K5+1)/n)**T):.2f}%")
        report("sampled",1,K,sum(has(sampled(key[i],K,g),i) for i,g in gens()),R,f"theory {100*(1-sampled_fail(n,K)):.2f}%")
        for T in(5,10,15):                        # deterministic given the slot order: one run per query
            ok=0
            for i in range(len(Q)):
                od,_,_=oblivious_qs_filter(key[i].astype(float),lab,K,T,None,1e12,gap=1.0);ok+=has(od,i)
            report("rounds",T,K,ok,len(Q))
    os.makedirs("out",exist_ok=True)
    with open("out/compare_filter.csv","w",newline="") as fh:
        w=csv.DictWriter(fh,list(rows[0]));w.writeheader();w.writerows(rows)
