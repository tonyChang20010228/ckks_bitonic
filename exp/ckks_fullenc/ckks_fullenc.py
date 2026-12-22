"""
Fully encrypted CKKS (OpenFHE) run of the corrected one-round local filter.
Everything between encryption of the inputs and decryption of the final W matrix
is homomorphic (no decrypt/re-encrypt shortcuts):

  0. distances  : d_j = sum_f (X_jf - q_f)^2 from 64 encrypted feature columns
                  and 64 encrypted (replicated) query features; + public tie-break j/(N+1)
  1. pivot      : gather s_a = d[samp_a] (public indices) by masking + rotations,
                  build M[a,b] = s_b - s_a in one 64x64 = 4096-slot ciphertext,
                  sgn (f3^20), rank_a = sum_b 1[s_b < s_a] by in-block rotations,
                  sel_a = 1[rank_a = j-1] (two sgn, f3^16), p = sum_a sel_a s_a,
                  broadcast p to all slots, p' = p + 0.5/(N+1)
  2. filter     : keep = 1[d <= p'] (f3^20), padding masked, prefix sum (11 rotations)
  3. scatter    : for ALL r = 1..K_out and ALL j: sel_rj = 1[|idx_j - r| < 0.5]
                  (two sgn, f3^16, x scaled by 1/2048); 3 copies of idx per ciphertext
                  -> ceil(K_out/3) ciphertexts; W_rj = sel_rj * keep_j
Only W (and diagnostics) are decrypted for evaluation.
Default ring 2^13 NotSet (fast, NOT secure). --secure --logring 17 for 128-bit (depth 34 needs ring 2^17).
"""
import sys, time
import numpy as np
from openfhe import *
import sim_qs as S

import argparse
ap = argparse.ArgumentParser()
ap.add_argument("--q0", type=int, default=0, help="first query index")
ap.add_argument("--queries", type=int, default=1)
ap.add_argument("--kout", type=int, default=128)
ap.add_argument("--secure", action="store_true", help="HEStd_128_classic (needs ring 2^17 at depth 34)")
ap.add_argument("--logring", type=int, default=13)
ap.add_argument("--logslots", type=int, default=12, help="slots used (>= 12)")
ap.add_argument("--maxb", type=int, default=10**9, help="cap scatter batches (debug)")
ap.add_argument("--debug", action="store_true")
args = ap.parse_args()
Q0, Q, K_out, MAXB, DEBUG = args.q0, args.queries, args.kout, args.maxb, args.debug
C_CMP, C_SEL = 28, 16
N, k, s, R = S.N, S.k, S.s, S.R
SLOTS = 1 << args.logslots
LOGS = args.logslots
assert SLOTS >= 4096 and SLOTS <= (1 << (args.logring - 1))
B_SEL = 2048.0

params = CCParamsCKKSRNS()
params.SetSecretKeyDist(SecretKeyDist.UNIFORM_TERNARY)
params.SetSecurityLevel(SecurityLevel.HEStd_128_classic if args.secure else SecurityLevel.HEStd_NotSet)
params.SetRingDim(1 << args.logring)
params.SetScalingModSize(59)
params.SetFirstModSize(60)
params.SetScalingTechnique(ScalingTechnique.FLEXIBLEAUTO)
level_budget = [3, 3]
depth = 16 + 18
params.SetMultiplicativeDepth(depth)
params.SetBatchSize(SLOTS)
cc = GenCryptoContext(params)
for f in (PKESchemeFeature.PKE, PKESchemeFeature.KEYSWITCH, PKESchemeFeature.LEVELEDSHE,
          PKESchemeFeature.ADVANCEDSHE, PKESchemeFeature.FHE):
    cc.Enable(f)
cc.EvalBootstrapSetup(level_budget, [0, 0], SLOTS)
keys = cc.KeyGen()
cc.EvalMultKeyGen(keys.secretKey)
cc.EvalBootstrapKeyGen(keys.secretKey, SLOTS)
cc.EvalRotateKeyGen(keys.secretKey, [(1 << i) for i in range(LOGS)] + [-(1 << i) for i in range(LOGS)])

def pt(v, fill=0.0):
    v = list(v) + [fill] * (SLOTS - len(v)); return cc.MakeCKKSPackedPlaintext(v, 1, 0, None, SLOTS)
def enc(v): return cc.Encrypt(keys.publicKey, pt(v))
def dec(ct, n=SLOTS):
    p = cc.Decrypt(ct, keys.secretKey); p.SetLength(n); return np.array(p.GetRealPackedValue())
def onehot(idxs):
    v = np.zeros(SLOTS); v[list(idxs)] = 1.0; return pt(v)
def rotl(ct, kk):
    """cyclic left rotation by any kk (public), composed from power-of-two keys"""
    kk %= SLOTS
    for i in range(LOGS):
        if kk >> i & 1:
            ct = cc.EvalRotate(ct, 1 << i)
    return ct
def maybe_bs(ct, need, precise=False):
    # single bootstrapping is only ~18-bit precise (abs err ~3e-6 at low levels);
    # distance comparisons need to resolve gaps of ~1e-8, so they use 2-iteration
    # (meta) bootstrapping, abs err ~4e-12
    if depth - ct.GetLevel() > need:
        return ct
    return cc.EvalBootstrap(ct, 2, 20) if precise else cc.EvalBootstrap(ct)
def f3_ct(x):
    x2 = cc.EvalMult(x, x); x4 = cc.EvalMult(x2, x2)
    a = cc.EvalMult(x4, cc.EvalAdd(cc.EvalMult(x2, -5.0), 21.0))
    a = cc.EvalAdd(a, cc.EvalAdd(cc.EvalMult(x2, -35.0), 35.0))
    return cc.EvalMult(cc.EvalMult(x, a), 1.0 / 16)
def sgn_ct(ct, c, extra=0, precise=False):
    # Bootstrap only BEFORE a composition (the following f3's clean up bootstrapping
    # error, which is ~1e-6 when bootstrapping a low-level ciphertext). Before the last
    # composition, make sure 5 + extra levels are left, so no bootstrap is needed after.
    for i in range(c):
        ct = maybe_bs(ct, 8 if i < c - 1 else 5 + extra, precise); ct = f3_ct(ct)
    return ct
def sel_ct(x_ct, B, c, extra=0):
    """1[|x|<0.5] for encrypted x, scaled by 1/B. x slots must never be +-0.5."""
    hi = sgn_ct(cc.EvalMult(cc.EvalAdd(x_ct, 0.5), 1.0 / B), c, extra)
    lo = sgn_ct(cc.EvalMult(cc.EvalSub(x_ct, 0.5), 1.0 / B), c, extra)
    return cc.EvalMult(cc.EvalSub(hi, lo), 0.5)

# ---------- data (same split / tie-break / sampling stream as sim_qs) ----------
rng = np.random.default_rng(0)
from sklearn.datasets import load_digits
X, _ = load_digits(return_X_y=True)
X = X[rng.permutation(len(X))].astype(float)
Xtr, Xte = X[:1297], X[1297:]
rs = np.random.default_rng(1)
samples = [rs.choice(N, s, replace=False) for _ in range(len(Xte))]
jj = max(1, round((k + K_out) / 2 * (s + 1) / (N + 1)))
tie = np.arange(N) / (N + 1)

# encrypted training columns (data owner side), once
ct_cols = [enc(Xtr[:, f]) for f in range(64)]
valid = onehot(range(N))
blk0 = onehot([a * 64 for a in range(s)])
diag = onehot([a * 64 + a for a in range(s)])
_dg = np.isin(np.arange(SLOTS), [a * 64 + a for a in range(s)])
_in = np.arange(SLOTS) < s * s
notdiag = pt((_in & ~_dg).astype(float))
slot0 = onehot([0])
diag_half = pt(0.5 * (_dg | ~_in))                  # diagonal and unused slots -> 0.5 (never 0)

def run_query(q):
    T = {}; t0 = time.time()
    qv = Xte[q]
    # 0. distances
    acc = None
    for f in range(64):
        df = cc.EvalSub(ct_cols[f], enc([qv[f]] * SLOTS))
        sq = cc.EvalMult(df, df)
        acc = sq if acc is None else cc.EvalAdd(acc, sq)
    ct_d = cc.EvalAdd(cc.EvalMult(acc, valid), pt(tie))            # tie-break, padding 0
    T['dist'] = time.time() - t0
    d_true = ((Xtr - qv) ** 2).sum(1) + tie
    # 1. pivot selection
    t1 = time.time()
    samp = samples[q]
    s_ct = None                                                      # s_a at slot a
    for a in range(s):
        m = cc.EvalMult(ct_d, onehot([samp[a]]))
        m = rotl(m, samp[a] - a)
        s_ct = m if s_ct is None else cc.EvalAdd(s_ct, m)
    Rv = s_ct                                                        # Rv[a*64+b] = s_b
    for i in range(6, 12):
        Rv = cc.EvalAdd(Rv, cc.EvalRotate(Rv, -(1 << i)))
    Cv = None                                                        # Cv[a*64+b] = s_a
    for a in range(s):
        m = rotl(cc.EvalMult(s_ct, onehot([a])), -(a * 63))
        Cv = m if Cv is None else cc.EvalAdd(Cv, m)
    for i in range(6):
        Cv = cc.EvalAdd(Cv, cc.EvalRotate(Cv, -(1 << i)))
    M = cc.EvalMult(cc.EvalSub(Rv, Cv), 1.0 / R)
    M = cc.EvalAdd(cc.EvalMult(M, notdiag), diag_half)             # diagonal -> 0.5 (public)
    sg = sgn_ct(M, C_CMP, precise=True)
    c_ab = cc.EvalMult(cc.EvalMult(cc.EvalSub(1.0, sg), 0.5), notdiag)
    rank = c_ab
    for i in range(6):
        rank = cc.EvalAdd(rank, cc.EvalRotate(rank, 1 << i))
    sel = sel_ct(cc.EvalSub(rank, float(jj - 1)), 128.0, C_SEL, extra=6)
    if DEBUG:
        sv = d_true[samp]; o = np.argsort(sv)
        rk = dec(rank)[[a * 64 for a in range(s)]]; sl = dec(sel)[[a * 64 for a in range(s)]]
        print("rank err", np.abs(rk - np.argsort(np.argsort(sv))).max(), "sel off-target", np.abs(np.delete(sl, o[jj-1])).max(),
              "sel target", sl[o[jj-1]], "remaining levels", depth - sel.GetLevel(), flush=True)
    if DEBUG:
        Cd = dec(Cv)[[a * 64 for a in range(s)]]; print("Cv err", np.abs(Cd - sv).max(), "Cv level rem", depth - Cv.GetLevel(), flush=True)
    pp = cc.EvalMult(cc.EvalMult(sel, blk0), Cv)
    for i in range(6, 12):
        pp = cc.EvalAdd(pp, cc.EvalRotate(pp, 1 << i))
    pp = cc.EvalMult(pp, slot0)
    for i in range(LOGS):
        pp = cc.EvalAdd(pp, cc.EvalRotate(pp, -(1 << i)))          # broadcast to all slots
    T['pivot'] = time.time() - t1
    true_p = np.sort(d_true[samp])[jj - 1]
    p_dec = dec(pp, 4)[0]
    # 2. filter + prefix sum
    t2 = time.time()
    z = cc.EvalMult(cc.EvalSub(cc.EvalSub(ct_d, pp), 0.5 / (N + 1)), 1.0 / R)
    if DEBUG:
        zt0 = (d_true - true_p - 0.5 / (N + 1)) / R; jx = int(np.argmin(np.abs(zt0)))
        cz = z; zr0 = zt0.copy()
        for i in range(C_CMP):
            lv = depth - cz.GetLevel()
            cz = maybe_bs(cz, 8, True); bsd = lv <= 8
            cz = f3_ct(cz); zr0 = S.f3(zr0)
            print(i + 1, "bs" if bsd else "  ", f"ckks {dec(cz, N)[jx]:+.6e}  plain {zr0[jx]:+.6e}", flush=True)
    zs = sgn_ct(z, C_CMP, extra=5, precise=True)
    if DEBUG:
        zt = (d_true - true_p - 0.5 / (N + 1)) / R
        zd = dec(z, N); print("z err", np.abs(zd - zt).max(), "z level rem", depth - z.GetLevel(), flush=True)
        zr = zt.copy()
        for _ in range(C_CMP): zr = S.f3(zr)
        zsd = dec(zs, N); e = np.abs(zsd - zr); print("zs err", e.max(), "at |z|", np.abs(zt[np.argmax(e)]), "zs rem", depth - zs.GetLevel(), flush=True)
    keep = cc.EvalMult(cc.EvalMult(cc.EvalSub(1.0, zs), 0.5), valid)
    idx = keep
    for i in range(11):
        idx = cc.EvalAdd(idx, cc.EvalRotate(idx, -(1 << i)))
    idx = cc.EvalMult(idx, valid)                                   # drop spill-over beyond N
    T['filter'] = time.time() - t2
    # 3. full scatter: 3 copies of idx / keep per ciphertext
    t3 = time.time()
    CP = SLOTS // N                                                  # copies of idx per ciphertext
    idx3, keep3 = idx, keep
    for m in range(1, CP):
        idx3 = cc.EvalAdd(idx3, rotl(idx, -m * N)); keep3 = cc.EvalAdd(keep3, rotl(keep, -m * N))
    W = np.zeros((K_out, N))
    nb = min((K_out + CP - 1) // CP, MAXB)
    for b in range(nb):
        rvec = np.full(SLOTS, -1000.0)                               # padding: far from 0
        for m in range(CP):
            r = CP * b + m + 1
            if r <= K_out:
                rvec[m * N:(m + 1) * N] = r
        x = cc.EvalSub(idx3, pt(rvec))
        w = dec(cc.EvalMult(sel_ct(x, B_SEL, C_SEL), keep3), CP * N)
        for m in range(CP):
            r = CP * b + m + 1
            if r <= K_out:
                W[r - 1] = w[m * N:(m + 1) * N]
    T['scatter'] = time.time() - t3
    # evaluation
    top = np.argsort(d_true)[:k]
    hit = 0
    for j in top:
        r_ = np.argmax(W[:, j])
        hit += W[r_, j] > 0.99 and W[r_].sum() - W[r_, j] < 0.01
    ke = (d_true <= true_p).astype(float)
    exact_ok = bool(np.all(np.isin(top, np.where((np.cumsum(ke) <= K_out) & (ke > 0))[0])))
    d_dec = dec(ct_d, N)
    keep_dec = dec(keep, N)
    diag_ = dict(dist_err=float(np.abs(d_dec - d_true).max()), piv_err=abs(p_dec - true_p),
                 keep_err=float(np.abs(keep_dec - ke).max()),
                 keep_frac=float(np.abs(keep_dec - np.round(keep_dec)).max()),
                 idx_frac=float(np.abs(dec(idx, N) - np.round(dec(idx, N))).max()),
                 keep_flips=int((np.round(keep_dec) != ke).sum()),
                 top_kept=bool(np.all(np.round(keep_dec[np.argsort(d_true)[:k]]) == 1)),
                 n_kept=int(np.round(keep_dec).sum()),
                 W_offmax=float(np.abs(W - (W > 0.5)).max()) if nb * CP >= K_out else None)
    return hit, exact_ok, diag_, T

print(f"ring 2^{args.logring} slots {SLOTS} secure={args.secure} | K_out={K_out}, j={jj}, queries {Q0}..{Q0+Q-1}, scatter batches {min((K_out + SLOTS//N - 1)//(SLOTS//N), MAXB)}", flush=True)
res = []
for q in range(Q0, Q0 + Q):
    hit, ex, dg, T = run_query(q)
    res.append((hit == k, ex))
    print(f"query {q}: CKKS hit {hit}/{k} (exact ok {ex}) | dist err {dg['dist_err']:.1e} "
          f"pivot err {dg['piv_err']:.1e} keep err {dg['keep_err']:.1e} W max dev {dg['W_offmax']} | "
          f"keep frac {dg['keep_frac']:.1e} idx frac {dg['idx_frac']:.1e} flips {dg['keep_flips']} "
          f"kept {dg['n_kept']} top{k} kept {dg['top_kept']} | "
          + " ".join(f"{a} {b:.0f}s" for a, b in T.items()), flush=True)
print(f"\nSUMMARY K_out={K_out}: full-encrypted success {sum(r[0] for r in res)}/{len(res)}, "
      f"exact reference {sum(r[1] for r in res)}/{len(res)}")
