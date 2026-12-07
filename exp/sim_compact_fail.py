#!/usr/bin/env python3
"""Plaintext model of qs::Mask + qs::Compact with the SAME composite polynomials (no CKKS noise).

1) validates the model against a `qs_filter --debug 1` log (same data, pivots, normalisation)
2) estimates how often compaction loses a true top-k record over random databases / queries / pivots

usage: sim_compact_fail.py <digits.csv> <exp dir> <debug log> [trials]
"""
import re
import sys

import numpy as np

data_path, exp_dir, log_path = sys.argv[1:4]
trials = int(sys.argv[4]) if len(sys.argv) > 4 else 2000


def load_stages(header, name):
    txt = open(f"{exp_dir}/{header}").read()
    body = txt[txt.index(name):]
    body = body[:body.index("};")]
    return [[float(v) for v in s.split(",")] for s in re.findall(r"\{([^{}]+)\},", body)]


SD = load_stages("sign_cmp.h", "kCmpStages")
SC = load_stages("sign_stages.h", "kSignStages")
SE = load_stages("sign_eq.h", "kEqStages")


def sign(z, stages):
    for c in stages:
        z2 = z * z
        acc = np.zeros_like(z)
        for ck in reversed(c):
            acc = acc * z2 + ck
        z = acc * z
    return z


def mask(dn, piv, Kt, sharpen):
    N = len(dn)
    m = np.ones(N)
    for p in piv:
        b = 0.5 - 0.5 * sign(dn - dn[p], SD)
        b[p] = 0.0
        c = 0.5 + 0.5 * sign(np.float64((b.sum() - (Kt - 0.5)) / N), SC)
        m *= c * b + (1 - c)
    for _ in range(sharpen):
        m = m * m * (3 - 2 * m)
    return m


def compact(m, dn, Kcap, esq=2):
    N = len(m)
    idx = np.cumsum(m)
    r = np.arange(1, Kcap + 1)
    e = (1 - sign((idx[None, :] - r[:, None]) / N, SE) ** 2) ** (2 ** esq)
    em = e * m[None, :]
    f = em.sum(axis=1)
    return em @ dn - f + 1, f


raw = np.loadtxt(data_path, delimiter=",")
lab, X = raw[:, 0].astype(int), raw[:, 1:]


def score(db, q):
    return (X[db] ** 2).sum(axis=1) - 2 * X[db] @ X[q]


# ---- 1) validation against the encrypted run (n=32, query index 1, normalisation over 2 queries) ----
log_m, piv = [], []
for line in open(log_path):
    p = line.strip().split(",")
    if p[:2] == ["dbg", "j"]:
        log_m.append(float(p[4]))
    elif p[:2] == ["dbg", "c"]:
        piv.append(int(p[4]))
log_m = np.array(log_m)
N = len(log_m)
s_all = np.concatenate([score(np.arange(N), N + qi) for qi in range(2)])
lo, rng_s = s_all.min(), 1.02 * (s_all.max() - s_all.min())
dn = (score(np.arange(N), N + 1) - lo) / rng_s
m = mask(dn, piv, 8, 6)
print(f"validation: max |m_model - m_encrypted| = {np.abs(m - log_m).max():.3e}  (record 17: "
      f"model {m[17]:.6f} encrypted {log_m[17]:.6f})")


# ---- 2) failure rate ----
def run(N, T, Kt, Kcap, k, sharpen, trials, seed=7):
    g = np.random.default_rng(seed)
    exact_miss = enc_miss = stuck = 0
    for _ in range(trials):
        pick = g.choice(len(X), N + 1, replace=False)
        s = score(pick[:N], pick[N])
        dn = (s - s.min()) / (1.02 * (s.max() - s.min()))
        piv = g.integers(0, N, T)
        top = np.argsort(dn, kind="stable")[:k]
        # exact comparisons, same pivots, position truncation at Kcap
        hi = min([dn[p] for p in piv if (dn < dn[p]).sum() >= Kt], default=np.inf)
        kept = np.flatnonzero(dn < hi)[:Kcap]
        exact_miss += not set(top) <= set(kept)
        # polynomial comparators + prefix-sum compaction
        m = mask(dn, piv, Kt, sharpen)
        D, f = compact(m, dn, Kcap)
        enc_miss += not all(((np.abs(D - dn[j]) <= 0.02) & (f > 0.5)).any() for j in top)
        stuck += np.abs(m - np.round(m)).sum() > 0.02
    return 100 * exact_miss / trials, 100 * enc_miss / trials, 100 * stuck / trials


print("n,T,Kt,kcap,k,sharpen,trials,miss_exact_pct,miss_poly_compact_pct,idx_not_integer_pct")
for N, T, Kt, Kcap, k in [(16, 8, 4, 8, 3), (32, 8, 8, 16, 5), (64, 16, 16, 32, 5)]:
    for sharpen in [6, 10, 14]:
        a, b, c = run(N, T, Kt, Kcap, k, sharpen, trials)
        print(f"{N},{T},{Kt},{Kcap},{k},{sharpen},{trials},{a:.1f},{b:.1f},{c:.1f}", flush=True)
