"""
Bootstrapping precision by input magnitude (same CKKS settings as ckks_fullenc.py).
The comparator only fails if the error on SMALL inputs is comparable to them, so
report the error per magnitude instead of one global maximum.
Usage: python3 probe_precision.py --logring 13 --logslots 12 [--secure] [--prec 9,20]
"""
import argparse, resource, time
import numpy as np
from openfhe import *

ap = argparse.ArgumentParser()
ap.add_argument("--logring", type=int, default=13)
ap.add_argument("--logslots", type=int, default=12)
ap.add_argument("--secure", action="store_true")
ap.add_argument("--prec", default="", help="2-iteration precision args; default: measured single precision and 20")
a = ap.parse_args()
SL = 1 << a.logslots
DEPTH = 34

p = CCParamsCKKSRNS(); p.SetSecretKeyDist(SecretKeyDist.UNIFORM_TERNARY)
p.SetSecurityLevel(SecurityLevel.HEStd_128_classic if a.secure else SecurityLevel.HEStd_NotSet)
p.SetRingDim(1 << a.logring)
p.SetScalingModSize(59); p.SetFirstModSize(60); p.SetScalingTechnique(ScalingTechnique.FLEXIBLEAUTO)
p.SetMultiplicativeDepth(DEPTH); p.SetBatchSize(SL)
cc = GenCryptoContext(p)
for f in (PKESchemeFeature.PKE, PKESchemeFeature.KEYSWITCH, PKESchemeFeature.LEVELEDSHE,
          PKESchemeFeature.ADVANCEDSHE, PKESchemeFeature.FHE):
    cc.Enable(f)
cc.EvalBootstrapSetup([3, 3], [0, 0], SL)
t = time.time()
k = cc.KeyGen(); cc.EvalMultKeyGen(k.secretKey); cc.EvalBootstrapKeyGen(k.secretKey, SL)
rss = lambda: resource.getrusage(resource.RUSAGE_SELF).ru_maxrss / 1024 / 1024
print(f"ring 2^{a.logring} slots 2^{a.logslots} secure={a.secure}: keygen {time.time()-t:.0f}s, RSS {rss():.1f} GB", flush=True)

rng = np.random.default_rng(0)
v = rng.uniform(-0.5, 0.5, SL)
mags = [1e-8, 1e-6, 1e-4]
groups = {}
for i, m in enumerate(mags):                      # 64 slots of +-m for each small magnitude
    ix = slice(64 * i, 64 * (i + 1)); v[ix] = m * rng.choice([-1.0, 1.0], 64); groups[f"|v|={m:.0e}"] = ix
groups["|v|<=0.5"] = slice(64 * len(mags), SL)

pt = lambda x: cc.MakeCKKSPackedPlaintext(list(x), 1, 0, None, SL)
ct = cc.Encrypt(k.publicKey, pt(v))
one = cc.Encrypt(k.publicKey, pt([1.0] * SL))
for _ in range(DEPTH - 5):
    ct = cc.EvalMult(ct, one)

def errs(c):
    d = cc.Decrypt(c, k.secretKey); d.SetLength(SL)
    return np.abs(np.array(d.GetRealPackedValue()) - v)

def report(name, e, secs):
    print(f"{name:<22} {secs:6.0f}s | " +
          " | ".join(f"{g}: max {e[ix].max():.1e} med {np.median(e[ix]):.1e}" for g, ix in groups.items()), flush=True)

report("before bootstrap", errs(ct), 0)
t = time.time(); b = cc.EvalBootstrap(ct); e1 = errs(b)
report("single", e1, time.time() - t)
bits = int(-np.log2(np.percentile(e1, 99.9)))
precs = [int(x) for x in a.prec.split(",")] if a.prec else sorted({max(1, bits - 1), 20})
for pr in precs:
    t = time.time(); b = cc.EvalBootstrap(ct, 2, pr)
    report(f"2-iteration prec={pr}", errs(b), time.time() - t)
print(f"peak RSS {rss():.1f} GB (single precision {bits} bits)", flush=True)
