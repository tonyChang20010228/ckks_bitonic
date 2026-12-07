"""Plaintext simulation of the *encrypted* Bitonic Top-Kout (plan B).

Models exactly what the ciphertext circuit computes: soft compare-swap with a
composite sign polynomial f(z) = 1.5 z - 0.5 z^3 applied `iters` times, written
back to BOTH positions (min and max), padding with sentinel records.

Reports, per (N, Kout, iters): whether the true top-k distances survive, and
the CKKS levels the network would need (levels_per_cmp = 2*iters + 3 + 1 swap).
Usage: python3 sim_bitonic_soft.py digits.txt
"""
import sys
import numpy as np


def sign_iter(z, iters):
    for _ in range(iters):
        z = 1.5 * z - 0.5 * z ** 3
    return z


def soft_cswap(a, b, la, lb, R, iters):
    """Return (min, max) with labels, mask = 1[a<b] from sign polynomial."""
    m = 0.5 - 0.5 * sign_iter((a - b) / R, iters)
    mn = b - m * (b - a)          # a<b -> a
    mx = a + b - mn
    lmn = lb - m[:, None] * (lb - la)
    lmx = la + lb - lmn
    return mn, mx, lmn, lmx


def bitonic_sort(d, lab, R, iters):
    n = len(d)
    d = d.copy(); lab = lab.copy()
    stages = 0
    k = 2
    while k <= n:
        j = k // 2
        while j >= 1:
            i = np.arange(n); p = i ^ j
            lo = i[p > i]; hi = p[lo]
            asc = (lo & k) == 0
            mn, mx, lmn, lmx = soft_cswap(d[lo], d[hi], lab[lo], lab[hi], R, iters)
            d[lo] = np.where(asc, mn, mx); d[hi] = np.where(asc, mx, mn)
            lab[lo] = np.where(asc[:, None], lmn, lmx)
            lab[hi] = np.where(asc[:, None], lmx, lmn)
            stages += 1
            j //= 2
        k *= 2
    return d, lab, stages


def pad(d, lab, sentinel):
    n = 1 << int(np.ceil(np.log2(len(d))))
    dd = np.full(n, sentinel); ll = np.zeros((n, lab.shape[1]))
    dd[:len(d)] = d; ll[:len(d)] = lab
    return dd, ll


def main(path):
    rows = open(path).read().splitlines()[1:]
    X = np.array([list(map(float, r.split()[1:])) for r in rows])
    y = np.array([int(r.split()[0]) for r in rows])
    C, k, M, nq = 10, 5, 2, 40
    rng = np.random.default_rng(1)
    onehot = np.eye(C)[y]
    parts = np.array_split(rng.permutation(len(X)), M)
    print("N_total,M,Kout,iters,stages_local,stages_global,levels_est,topk_dist_match_pct,label_agree_pct")
    for Kout in (16, 32):
        for iters in (2, 3, 4, 6):
            hit, agree = [], []
            for qi in rng.choice(len(X), nq, replace=False):
                q = X[qi]
                score = (X ** 2).sum(1) - 2 * X @ q
                R = 2.2 * (score.max() - score.min())
                sent = score.max() + R / 2.2
                order = np.argsort(score, kind="stable")
                tl = np.bincount(y[order[:k]], minlength=C).argmax()
                cd, cl = [], []
                for P in parts:
                    dd, ll = pad(score[P], onehot[P], sent)
                    ds, ls, st_l = bitonic_sort(dd, ll, R, iters)
                    cd.append(ds[:Kout]); cl.append(ls[:Kout])
                dd, ll = pad(np.concatenate(cd), np.concatenate(cl), sent)
                ds, ls, st_g = bitonic_sort(dd, ll, R, iters)
                hit.append(np.allclose(np.sort(ds[:k]), np.sort(score)[:k], atol=0.05 * R / 2.2))
                agree.append(ls[:k].sum(0).argmax() == tl)
            lv = (st_l + st_g) * (2 * iters + 4)
            print(f"{len(X)},{M},{Kout},{iters},{st_l},{st_g},{lv},{100*np.mean(hit):.1f},{100*np.mean(agree):.1f}")


if __name__ == "__main__":
    main(sys.argv[1])
