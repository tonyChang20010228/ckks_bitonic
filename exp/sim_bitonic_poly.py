"""Plaintext model of encrypted Bitonic Top-k (plan B) with designed composite sign polys.
Same circuit as exp/bitonic_B.cpp: mask m = 0.5 - 0.5*P(a-b), write back min and max,
sentinel padding. Metrics per instance (n random distances in [0,0.95], 10 random classes):
  set_ok   strict: decoded ids of returned top-k == true top-k ids
  dist_ok  returned top-k distances within eps=0.02 of the true top-k distances
  vote_ok  vote over the (soft) one-hot labels of the returned top-k picks a class that
           has the maximal true count among the true top-k
Usage: python3 sim_bitonic_poly.py sign_design.json [trials]
"""
import json
import sys
import numpy as np


def compose(stages, z):
    for st in stages:
        c = st["coef"]
        z = sum(ci * z ** (2 * i + 1) for i, ci in enumerate(c))
    return z


def bitonic(d, lab, stages):
    """d: (n,), lab: (n,L) payload columns blended exactly like the distance."""
    n = len(d)
    d = d.copy(); lab = lab.copy()
    k = 2
    while k <= n:
        j = k // 2
        while j >= 1:
            i = np.arange(n); p = i ^ j
            lo = i[p > i]; hi = p[lo]
            asc = (lo & k) == 0
            a, b = d[lo], d[hi]
            m = np.clip(0.5 - 0.5 * compose(stages, a - b), -0.5, 1.5)  # guard overflow only
            mn = b - m * (b - a); mx = a + b - mn
            la, lb = lab[lo], lab[hi]
            lmn = lb - m[:, None] * (lb - la); lmx = la + lb - lmn
            d[lo] = np.where(asc, mn, mx); d[hi] = np.where(asc, mx, mn)
            lab[lo] = np.where(asc[:, None], lmn, lmx)
            lab[hi] = np.where(asc[:, None], lmx, lmn)
            j //= 2
        k *= 2
    return d, lab


def main(path, trials, K=3, C=10):
    sd = json.load(open(path))
    rng = np.random.default_rng(1)
    print("n,k,design,levels_per_cswap,set_ok_pct,dist_ok_pct,vote_ok_pct,max_dist_err")
    for n in (8, 16, 32):
        for name, info in sd.items():
            s_ok = d_ok = v_ok = 0
            err = 0.0
            for _ in range(trials):
                v = rng.uniform(0, 0.95, n)
                cls = rng.integers(0, C, n)
                lab = np.concatenate([np.eye(C)[cls], (np.arange(1, n + 1) / n)[:, None]], axis=1)
                ds, ls = bitonic(v, lab, info["stages"])
                order = np.argsort(v)[:K]
                got_ids = set(np.rint(ls[:K, C] * n).astype(int))
                s_ok += got_ids == set(order + 1)
                e = np.abs(np.sort(ds[:K]) - np.sort(v)[:K]).max()
                d_ok += e <= 0.02
                err = max(err, e)
                true_cnt = np.bincount(cls[order], minlength=C)
                pick = int(np.argmax(ls[:K, :C].sum(0)))
                v_ok += true_cnt[pick] == true_cnt.max()
            print(f"{n},{K},{name},{info['levels'] + 1},{100 * s_ok / trials:.1f},"
                  f"{100 * d_ok / trials:.1f},{100 * v_ok / trials:.1f},{err:.4f}")


if __name__ == "__main__":
    main(sys.argv[1], int(sys.argv[2]) if len(sys.argv) > 2 else 1000)
