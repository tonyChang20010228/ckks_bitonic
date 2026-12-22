"""
Plaintext simulation: corrected one-round Quick-Select local filter with
prefix-sum compaction, exact vs CKKS-style approximate comparator.

Corrected logic (assumption):
  - pivot p = j-th smallest of s publicly sampled records (order stat of sample)
  - keep_j = 1[d_j <= p]   (pivot slot set to 1 directly, index is public)
  - idx = prefix_sum(keep); slot r collects records with idx == r (r = 1..K_out)
  Success: every true top-k record sits alone (weight > 0.99, contamination < 0.01)
  in some output slot.
Ties: d' = d + j/(N+1) (public offset), so all distances distinct.
Comparator: sgn(z) ~ f3 composed c times (Cheon et al. 2020), z = (d' - p)/R.
Selectors for "idx == r":
  ideal: 1[|idx - r| < 0.5]  (optimistic, perfect rounding)
  soft : max(0, 1 - |idx - r|) (smooth, approximate equality)
"""
import sys
import numpy as np
from math import comb
from sklearn.datasets import load_digits

rng = np.random.default_rng(0)
X, y = load_digits(return_X_y=True)
perm = rng.permutation(len(X))
X = X[perm].astype(np.int64)
Xtr, Xte = X[:1297], X[1297:]
N = len(Xtr)
k = 5
s = 64            # public sample size for pivot
R = 2.0 * 16 * 16 * 64   # public bound so z in [-1, 1]
NOISE = 0.0  # set from argv in __main__

def f3(x):
    x2 = x * x
    return x * (35 + x2 * (-35 + x2 * (21 - 5 * x2))) / 16

D = ((Xte[:, None, :] - Xtr[None, :, :]) ** 2).sum(-1).astype(np.float64)
D = D + np.arange(N)[None, :] / (N + 1)   # tie-break

def run(K_out, comps, selector, noise=0.0, seed=1):
    r = np.random.default_rng(seed)
    rn = np.random.default_rng(seed + 999)
    t = (k + K_out) / 2
    jj = max(1, round(t * (s + 1) / (N + 1)))
    ok = 0
    recall = 0.0
    for q in range(len(D)):
        d = D[q]
        samp = r.choice(N, s, replace=False)
        piv_idx = samp[np.argsort(d[samp])[jj - 1]]
        p = d[piv_idx]
        if comps is None:
            keep = (d <= p).astype(float)
        else:
            z = (d - p) / R
            for _ in range(comps):
                z = f3(z)
                if noise:
                    z = z + rn.normal(0, noise, N)
            keep = (1 - z) / 2
            keep[piv_idx] = 1.0
        idx = np.cumsum(keep)
        slots = np.arange(1, K_out + 1)[:, None]
        diff = np.abs(idx[None, :] - slots)
        sel = (diff < 0.5).astype(float) if selector == "ideal" else np.clip(1 - diff, 0, None)
        W = sel * keep[None, :]          # K_out x N weights
        top = np.argsort(d)[:k]
        hit = 0
        for j in top:
            rr = np.argmax(W[:, j])
            if W[rr, j] > 0.99 and W[rr].sum() - W[rr, j] < 0.01:
                hit += 1
        recall += hit / k
        ok += hit == k
    return ok / len(D), recall / len(D)

def analytic_fail(K_out):
    t = (k + K_out) / 2
    jj = max(1, round(t * (s + 1) / (N + 1)))
    # rank of pivot = jj-th order stat of s-sample w/o replacement from N
    tot = comb(N, s)
    p_ok = sum(comb(rk - 1, jj - 1) * comb(N - rk, s - jj) for rk in range(k, K_out + 1)) / tot
    return 1 - p_ok, jj

if __name__ == "__main__":
    NOISE = float(sys.argv[1]) if len(sys.argv) > 1 else 0.0
    print(f"N={N}, queries={len(D)}, k={k}, s={s}, noise={NOISE}")
    for K_out in (64, 128, 256):
        fail, jj = analytic_fail(K_out)
        print(f"\n=== K_out={K_out} (pivot = {jj}-th of sample) analytic fail = {fail:.4f}")
        sr, rc = run(K_out, None, "ideal")
        print(f"exact comparator          : success {sr:.3f}  recall {rc:.3f}")
        for c in (4, 8, 12, 16, 20, 24, 28):
            a = run(K_out, c, "ideal", NOISE)
            b = run(K_out, c, "soft", NOISE)
            print(f"approx f3^{c:<2d} (depth {3*c:>2d}) ideal sel: {a[0]:.3f}/{a[1]:.3f}   soft sel: {b[0]:.3f}/{b[1]:.3f}")
