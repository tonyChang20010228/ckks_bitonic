import sys,time,math,resource,numpy as np
from openfhe import *
from sklearn.datasets import load_digits
"""Literal run of Non-Interactive CKKS Bitonic Partitioning (Alg. 1-5), one ciphertext per element.
usage: teacher.py test | run N Kout   -- each slot carries one independent query (same circuit)"""
MODE=sys.argv[1];IT=20;DEPTH=90;SL=8;M=64*256.0+1
LCAS=3*IT+3                                  # sign(60) + 1/M scaling, product, 1/2 
p=CCParamsCKKSRNS();p.SetMultiplicativeDepth(DEPTH);p.SetScalingModSize(59);p.SetFirstModSize(60)
p.SetRingDim(1<<13);p.SetBatchSize(SL);p.SetSecurityLevel(SecurityLevel.HEStd_NotSet)
p.SetScalingTechnique(ScalingTechnique.FLEXIBLEAUTO);p.SetSecretKeyDist(SecretKeyDist.UNIFORM_TERNARY)
cc=GenCryptoContext(p)
for f in (PKESchemeFeature.PKE,PKESchemeFeature.KEYSWITCH,PKESchemeFeature.LEVELEDSHE,PKESchemeFeature.ADVANCEDSHE,PKESchemeFeature.FHE):cc.Enable(f)
t=time.time();cc.EvalBootstrapSetup([1,1],[0,0],SL);kp=cc.KeyGen();cc.EvalMultKeyGen(kp.secretKey);cc.EvalBootstrapKeyGen(kp.secretKey,SL)
print(f"keygen {time.time()-t:.1f}s  L_cas={LCAS} depth={DEPTH}",flush=True)
enc=lambda v:cc.Encrypt(kp.publicKey,cc.MakeCKKSPackedPlaintext([float(x) for x in v]))
def dec(c):
    r=cc.Decrypt(c,kp.secretKey);r.SetLength(SL);return np.array(r.GetRealPackedValue())
Level=lambda c:DEPTH-c.GetLevel()-(c.GetNoiseScaleDeg()-1)
S={'cas':0,'boot':0,'tb':0.}
def Bootstrap(c):
    t=time.time();r=cc.EvalBootstrap(c,2,18);S['boot']+=1;S['tb']+=time.time()-t
    assert Level(r)>=LCAS,Level(r);return r
def EvalSignPoly(x):
    m=cc.EvalMult
    for _ in range(IT):
        x2=m(x,x);x4=m(x2,x2)
        a=cc.EvalAdd(m(x,35/16),m(m(x,-35/16),x2));b=cc.EvalAdd(m(x,21/16),m(m(x,-5/16),x2))
        x=cc.EvalAdd(a,m(b,x4))
    return x
# Values are stored as distance/M, so the 1/M factor of Alg.5 line 5 is already applied.
def CAS(a,b,up):                              # Algorithm 5
    S['cas']+=1
    if Level(a)<LCAS: a=Bootstrap(a);b=Bootstrap(b)
    assert Level(b)>=LCAS
    df=cc.EvalSub(a,b);sm=cc.EvalAdd(a,b)
    s=EvalSignPoly(df)
    dl=cc.EvalMult(cc.EvalMult(df,s),0.5);hs=cc.EvalMult(sm,0.5)
    lo=cc.EvalSub(hs,dl);hi=cc.EvalAdd(hs,dl)
    if S['cas']%10==0:print(' cas',S['cas'],f"{time.time()-T0:.0f}s boots {S['boot']}",flush=True)
    return (lo,hi) if up else (hi,lo)
def PCAS(a,b,up):
    lo,hi=np.minimum(a,b),np.maximum(a,b);return (lo,hi) if up else (hi,lo)
def BitonicMerge(A,up,cas):                   # Algorithm 3
    A=A[:];L=len(A);h=L//2
    while h>=1:
        for s in range(0,L,2*h):
            for i in range(h):A[s+i],A[s+i+h]=cas(A[s+i],A[s+i+h],up)
        h//=2
    return A
def BitonicSort(A,up,cas):                    # Algorithm 2
    A=A[:];K=len(A);s=2
    while s<=K:
        for b in range(K//s):A[b*s:b*s+s]=BitonicMerge(A[b*s:b*s+s],up if b%2==0 else not up,cas)
        s*=2
    return A
def PrunedBitonicSplit(W,t,cas):              # Algorithm 4
    W=W[:];l,r=0,len(W)-1
    while l<r:
        h=(r-l+1)//2
        for i in range(l,l+h):W[i],W[i+h]=cas(W[i],W[i+h],True)
        if t<l+h:r=l+h-1
        else:l+=h
    return W
def Partition(C,Ko,cas):                      # Algorithm 1
    N=len(C)
    if N==1:return C
    small=Ko<=N//2;ke=Ko if small else N-Ko+1
    K=1<<math.ceil(math.log2(ke));q=N//K
    B=[BitonicSort(C[j*K:j*K+K],j%2==0,cas) for j in range(q)]
    Y=[None]*N;pL,pR=0,N
    while q>1:
        q2=q//2;Ws=[]
        for p_ in range(q2):
            W,F=[],[]
            for i in range(K):
                mn,mx=cas(B[2*p_][i],B[2*p_+1][i],True)
                W.append(mn if small else mx);F.append(mx if small else mn)
            if small:Y[pR-(p_+1)*K:pR-p_*K]=F
            else:Y[pL+p_*K:pL+(p_+1)*K]=F
            if q2>1:W=BitonicMerge(W,p_%2==0,cas)
            Ws.append(W)
        if small:pR-=q2*K
        else:pL+=q2*K
        B=Ws;q=q2
    if small:Y[:K]=PrunedBitonicSplit(B[0],Ko-1,cas)
    else:Y[N-K:]=PrunedBitonicSplit(B[0],Ko-1-N+K,cas)
    return Y
T0=time.time()
if MODE=='test':
    a=np.array([100,5000,0,16000,300,301,7,900])/M;b=np.array([101,4999,16000,0,300,301,7,900])/M
    for tag,x,y in(("no ties",np.r_[a[:4],a[:4]],np.r_[b[:4],b[:4]]),("4 slots tied",a,b)):
        ca,cb=enc(x),enc(y)
        for rd in range(3):                   # chained so bootstrapping is exercised
            t=time.time();ca,cb=CAS(ca,cb,rd%2==0);dt=time.time()-t
            e=PCAS(x,y,rd%2==0)
            print(tag,rd,f"{dt:.1f}s lvl {Level(ca)} err {max(abs(dec(ca)-e[0]).max(),abs(dec(cb)-e[1]).max())*M:.1e} (distance units)",flush=True)
    print(S)
else:
    N,Ko=int(sys.argv[2]),int(sys.argv[3])
    X,y=load_digits(return_X_y=True);X=X[np.random.RandomState(0).permutation(len(X))].astype(int)
    rg=np.random.RandomState(1);D=[]
    TB=len(sys.argv)>4 and sys.argv[4]=='tiebreak'
    for q in range(SL):                       # default: resample until no ties; tiebreak: force a tie, then add i/N
        while True:
            v=((X[rg.choice(1297,N,False)]-X[1297+q])**2).sum(1)
            if TB or len(set(v))==N:break
        if TB:v[rg.permutation(N)[:3]]=v[0];v=v*N+np.arange(N)
        D.append(v)
    if TB:M=M*N
    D=np.array(D).T                           # N x queries, integers
    print("queries with ties:",sum(len(set(D[:,q]))<N for q in range(SL)),"min nonzero gap:",min(np.diff(np.unique(D[:,q])).min() for q in range(SL)))
    T0=time.time();Y=Partition([enc(r/M) for r in D],Ko,CAS);el=time.time()-T0
    G=np.array([dec(c) for c in Y])*M;P=np.array(Partition([r for r in D.astype(float)],Ko,PCAS))
    R=np.round(G).astype(int);ok=[]
    for q in range(SL):
        c=R[:,q];ok.append(sorted(c)==sorted(D[:,q]) and all(c[:Ko-1]<=c[Ko-1]) and all(c[Ko:]>=c[Ko-1]) and sorted(c[:Ko])==sorted(D[:,q])[:Ko])
    print(f"N={N} Kout={Ko} spec holds per query:",ok,f"max err vs exact (integer spacing 1) {abs(G-P).max():.1e} (distance units)")
    print(f"{el:.0f}s",S,"RSS GB",round(resource.getrusage(resource.RUSAGE_SELF).ru_maxrss/1e6,2))
    print("query0 in ",D[:,0].tolist());print("query0 out",R[:,0].tolist())
