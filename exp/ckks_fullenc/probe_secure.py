"""
Probe: can this machine hold 128-bit-secure CKKS params for the full-encryption run?
ring 2^17, scale 59, first mod 60, depth 34, bootstrapping level budget [3,3].
Reports key-gen time, peak memory, single/iterative bootstrap time and precision.
Usage: python3 probe_secure.py [--logslots 15]
"""
import argparse, resource, time
import numpy as np
from openfhe import *
ap = argparse.ArgumentParser(); ap.add_argument("--logring", type=int, default=17)
ap.add_argument("--logslots", type=int, default=15); a = ap.parse_args()
SL = 1 << a.logslots
def mem(): return resource.getrusage(resource.RUSAGE_SELF).ru_maxrss / 1024 / 1024
p = CCParamsCKKSRNS(); p.SetSecretKeyDist(SecretKeyDist.UNIFORM_TERNARY)
p.SetSecurityLevel(SecurityLevel.HEStd_128_classic); p.SetRingDim(1 << a.logring)
p.SetScalingModSize(59); p.SetFirstModSize(60); p.SetScalingTechnique(ScalingTechnique.FLEXIBLEAUTO)
depth = 34; p.SetMultiplicativeDepth(depth); p.SetBatchSize(SL)
t = time.time(); cc = GenCryptoContext(p)
for f in (PKESchemeFeature.PKE, PKESchemeFeature.KEYSWITCH, PKESchemeFeature.LEVELEDSHE,
          PKESchemeFeature.ADVANCEDSHE, PKESchemeFeature.FHE): cc.Enable(f)
cc.EvalBootstrapSetup([3, 3], [0, 0], SL)
k = cc.KeyGen(); cc.EvalMultKeyGen(k.secretKey); cc.EvalBootstrapKeyGen(k.secretKey, SL)
cc.EvalRotateKeyGen(k.secretKey, [(1 << i) for i in range(a.logslots)] + [-(1 << i) for i in range(a.logslots)])
print(f"128-bit context OK: ring 2^{a.logring}, slots {SL}; keygen {time.time()-t:.0f}s, peak RSS {mem():.1f} GB", flush=True)
v = np.random.default_rng(0).uniform(-0.5, 0.5, SL); v[:10] = 1e-8 * np.arange(1, 11)
ct = cc.Encrypt(k.publicKey, cc.MakeCKKSPackedPlaintext(list(v), 1, 0, None, SL))
one = cc.Encrypt(k.publicKey, cc.MakeCKKSPackedPlaintext([1.0] * SL, 1, 0, None, SL))
for _ in range(depth - 5): ct = cc.EvalMult(ct, one)
def err(c):
    d = cc.Decrypt(c, k.secretKey); d.SetLength(SL); return np.abs(np.array(d.GetRealPackedValue()) - v).max()
t = time.time(); b1 = cc.EvalBootstrap(ct); t1 = time.time() - t
t = time.time(); b2 = cc.EvalBootstrap(ct, 2, 20); t2 = time.time() - t
print(f"single bootstrap {t1:.1f}s err {err(b1):.1e} | 2-iteration bootstrap {t2:.1f}s err {err(b2):.1e} (need << 1.2e-8)")
print(f"peak RSS {mem():.1f} GB")
