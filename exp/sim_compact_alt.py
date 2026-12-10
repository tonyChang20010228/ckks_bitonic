#!/usr/bin/env python3
"""Plaintext model: other ways to compact the survivors of the pivot filter (no CKKS noise).

Same mask, polynomials, data, seed and success criterion as sim_compact_fail.py, so the
"current" column reproduces results/sim_compact_fail.txt.

  current     prefix-sum compaction as in qs_filter.h, sharpen 6, Kcap outputs
  current_2k  the same with 2*Kcap outputs (same output size as two_way)
  two_way     prefix-sum compaction from the front AND from the back, Kcap outputs each
  sort_mask   no prefix sum: bitonic sort of d + (1 - mask), first Kcap outputs
  no_pivot    bitonic sort of d alone (the pivot mask is not used at all), first Kcap outputs
  *_fine      mask and sort use the finer comparator of the packed filter (0.003_0.01, 12 levels)
              instead of the pivot filter's 0.01_0.05, 10 levels
  no_pivot_exact  exact comparisons, a check of the sorting network (must be 0)

A trial fails if any true top-k record is not among the outputs (distance within 0.02,
and for prefix-sum outputs a filled slot).

usage: sim_compact_alt.py <digits.csv> <exp dir> [trials]
"""
import re
import sys

import numpy as np

data_path, exp_dir = sys.argv[1:3]
trials = int(sys.argv[3]) if len(sys.argv) > 3 else 2000


def load_stages(header, name):
    txt = open(f"{exp_dir}/{header}").read()
    body = txt[txt.index(name):]
    body = body[:body.index("};")]
    return [[float(v) for v in s.split(",")] for s in re.findall(r"\{([^{}]+)\},", body)]


SD = load_stages("sign_cmp.h", "kCmpStages")
SC = load_stages("sign_stages.h", "kSignStages")
SE = load_stages("sign_eq.h", "kEqStages")
SF = load_stages("../include/sign_cmp_fine.h", "kCmpFineStages")  # what the packed filter uses


def sign(z, stages):
    for c in stages:
        z2 = z * z
        acc = np.zeros_like(z)
        for ck in reversed(c):
            acc = acc * z2 + ck
        z = acc * z
    return z


def mask(dn, piv, Kt, sharpen, cmp=SD):
    N = len(dn)
    m = np.ones(N)
    for p in piv:
        b = 0.5 - 0.5 * sign(dn - dn[p], cmp)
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


def bitonic_sort(x, cmp):
    """Ascending bitonic sort with a soft comparator; x in [0,1], length a power of two.
    cmp=None means exact comparisons (check that the network itself is correct)."""
    x = x.copy()
    n = len(x)
    i = np.arange(n)
    k = 2
    while k <= n:
        j = k // 2
        while j >= 1:
            lo = i[(i & j) == 0]
            hi = lo | j
            up = (lo & k) == 0
            a, b = x[lo], x[hi]
            g = 0.5 - 0.5 * (np.sign(a - b) if cmp is None else sign(a - b, cmp))  # ~1 iff a < b
            small = b - g * (b - a)
            large = a + g * (b - a)
            x[lo] = np.where(up, small, large)
            x[hi] = np.where(up, large, small)
            j //= 2
        k *= 2
    return x


def found(top, dn, D, f):
    return all(((np.abs(D - dn[j]) <= 0.02) & (f > 0.5)).any() for j in top)


raw = np.loadtxt(data_path, delimiter=",")
lab, X = raw[:, 0].astype(int), raw[:, 1:]


def score(db, q):
    return (X[db] ** 2).sum(axis=1) - 2 * X[db] @ X[q]


NAMES = ["current", "current_2k", "two_way", "current_fine", "two_way_fine",
         "sort_mask", "sort_mask_fine", "no_pivot", "no_pivot_fine", "no_pivot_exact"]


def run(N, T, Kt, Kcap, k, trials, seed=7):
    g = np.random.default_rng(seed)
    miss = dict.fromkeys(NAMES, 0)
    for _ in range(trials):
        pick = g.choice(len(X), N + 1, replace=False)
        s = score(pick[:N], pick[N])
        dn = (s - s.min()) / (1.02 * (s.max() - s.min()))
        piv = g.integers(0, N, T)
        top = np.argsort(dn, kind="stable")[:k]
        m = mask(dn, piv, Kt, 6)

        D, f = compact(m, dn, Kcap)
        miss["current"] += not found(top, dn, D, f)
        D2, f2 = compact(m, dn, 2 * Kcap)
        miss["current_2k"] += not found(top, dn, D2, f2)
        Db, fb = compact(m[::-1], dn[::-1], Kcap)
        miss["two_way"] += not found(top, dn, np.concatenate([D, Db]), np.concatenate([f, fb]))

        mf = mask(dn, piv, Kt, 6, SF)
        D, f = compact(mf, dn, Kcap)
        miss["current_fine"] += not found(top, dn, D, f)
        Db, fb = compact(mf[::-1], dn[::-1], Kcap)
        miss["two_way_fine"] += not found(top, dn, np.concatenate([D, Db]), np.concatenate([f, fb]))

        filled = np.ones(Kcap)
        for name, msk, cmp in [("sort_mask", m, SD), ("sort_mask_fine", mf, SF)]:
            Ds = 2 * bitonic_sort((dn + (1 - msk)) / 2, cmp)[:Kcap]  # key in [0,2), halved into [0,1)
            miss[name] += not found(top, dn, Ds, filled)
        for name, cmp in [("no_pivot", SD), ("no_pivot_fine", SF), ("no_pivot_exact", None)]:
            miss[name] += not found(top, dn, bitonic_sort(dn, cmp)[:Kcap], filled)
    return {n: 100 * miss[n] / trials for n in NAMES}


print("n,T,Kt,kcap,k,trials," + ",".join(f"miss_pct_{n}" for n in NAMES))
for N, T, Kt, Kcap, k in [(16, 8, 4, 8, 3), (32, 8, 8, 16, 5), (64, 16, 16, 32, 5), (128, 16, 16, 32, 5)]:
    r = run(N, T, Kt, Kcap, k, trials)
    print(f"{N},{T},{Kt},{Kcap},{k},{trials}," + ",".join(f"{r[n]:.1f}" for n in NAMES), flush=True)
