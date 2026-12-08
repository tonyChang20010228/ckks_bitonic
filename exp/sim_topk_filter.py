#!/usr/bin/env python3
"""PLAINTEXT reference of a slot-packed Bitonic top-K_out local filter (nothing here is encrypted).

Network: pad N records to a power of two, sort blocks of K_out (alternating directions), then repeatedly
merge two sorted blocks keeping the K_out smallest, until one block is left. Every stage is one batch of
independent compare-exchanges, i.e. one slot-wise comparator call on a packed ciphertext.
A soft comparator m = 0.5 - 0.5 P(a - b) blends distances and one-hot labels exactly as the circuit does.

Usage: python3 sim_topk_filter.py [--public-bound] [K_out ...]      (default 16 32)
  default: score range taken from the data (as exp/boot_coord.cpp does, which is optimistic)
  --public-bound: squared distance divided by 64, the data-independent maximum for features in [0,1]
"""
import json
import os
import sys

import numpy as np
from sklearn.datasets import load_digits

HERE = os.path.dirname(os.path.abspath(__file__))
N_DB, N_Q, K, C, SEED = 1297, 500, 5, 10, 0


def network(n, kout):
    """List of stages; each stage is (idx_min, idx_max). Output: positions 0..kout-1, ascending."""
    stages = []
    block = 2
    while block <= kout:                      # bitonic sort of every kout-block, odd blocks descending
        j = block // 2
        while j >= 1:
            i = np.arange(n)
            lo = i[(i & j) == 0]
            asc = (lo & block) == 0
            if block == kout:
                asc = (lo & kout) == 0
            stages.append((np.where(asc, lo, lo + j), np.where(asc, lo + j, lo)))
            j //= 2
        block *= 2
    step = kout                               # tree of merges: blocks at 0 (asc) and `step` (desc)
    while step < n:
        starts = np.arange(0, n, 2 * step)
        a = (starts[:, None] + np.arange(kout)).ravel()
        stages.append((a, a + step))          # the K smallest of both blocks end up in the left block
        # the left block is now bitonic: merge it, ascending if it is the left child at the next level
        asc = ((starts // (2 * step)) % 2) == 0
        j = kout // 2
        while j >= 1:
            off = np.arange(kout)
            off = off[(off & j) == 0]
            lo = (starts[:, None] + off).ravel()
            up = np.repeat(asc, len(off))
            stages.append((np.where(up, lo, lo + j), np.where(up, lo + j, lo)))
            j //= 2
        step *= 2
    return stages


def run(d, y, stages, soft):
    """d: (queries, n), y: (queries, n, C). soft(z) -> value near 1 when z < 0."""
    for a, b in stages:
        da, db = d[:, a], d[:, b]            # a receives the min, b the max
        m = soft(da - db)                    # ~1 iff da < db
        delta = (db - da) * (1.0 - m)
        d[:, a], d[:, b] = da + delta, db - delta
        dy = (y[:, b, :] - y[:, a, :]) * (1.0 - m)[:, :, None]
        y[:, a, :] += dy
        y[:, b, :] -= dy
    return d, y


def exact(z):
    return np.where(z < 0, 1.0, np.where(z > 0, 0.0, 0.5))


def composite(polys):
    def soft(z):
        for coef in polys:
            z2 = z * z
            p = np.zeros_like(z)
            for c in coef[::-1]:
                p = p * z2 + c
            z = p * z
        return 0.5 - 0.5 * z
    return soft


def comparators():
    yield "exact", 0, exact
    with open(os.path.join(HERE, "..", "results", "sign_design.json")) as f:
        for name, d in json.load(f).items():
            yield "minimax_" + name, d["levels"], composite([s["coef"] for s in d["stages"]])
    for n in (6, 10, 18):                     # f(x) = 1.5x - 0.5x^3 applied n times, 2 levels each
        yield f"cubic_f^{n}", 2 * n, composite([[1.5, -0.5]] * n)


def main(kouts, public_bound=False):
    data = load_digits()
    X, labels = data.data / 16.0, data.target
    perm = np.random.default_rng(SEED).permutation(len(labels))
    db, q = perm[N_Q:N_Q + N_DB], perm[:N_Q]
    score = (X[db] ** 2).sum(1)[None, :] - 2.0 * X[q] @ X[db].T        # |x|^2 - 2<x,q>, as in src/
    lo, hi = score.min(), score.max()
    lo, hi = lo - 0.01 * (hi - lo), hi + 0.01 * (hi - lo)               # public range, as in boot_coord
    dn = (score - lo) / (hi - lo)
    quantum = (1 / 256.0) / (hi - lo)                                   # one raw squared-distance unit
    if public_bound:                                                    # full squared distance in [0, 64]
        dn = (score + (X[q] ** 2).sum(1)[:, None]) / 64.0
        lo, hi, quantum = 0.0, 64.0, (1 / 256.0) / 64.0

    order = np.argsort(dn, axis=1, kind="stable")[:, :K]
    true_d = np.take_along_axis(dn, order, axis=1)
    true_votes = np.stack([(labels[db][order] == c).sum(1) for c in range(C)], axis=1)
    true_pred = true_votes.argmax(1)
    gt = labels[q]
    n = 1
    while n < N_DB:
        n *= 2

    print("# PLAINTEXT model, not an encrypted measurement")
    print(f"# sklearn digits, database={N_DB}, queries={N_Q}, k={K}, padded n={n}, score range={hi - lo:.3f}, "
          f"one raw distance unit={quantum:.2e}")
    print(f"# plaintext exact k-NN accuracy: {100 * (true_pred == gt).mean():.1f}%")
    print("kout,comparator,levels_per_cmp,stages,label_agree,gt_acc,topk_dist_exact,topk_dist_within_0.01,"
          "max_dist_err,topk_labels_pure")
    for kout in kouts:
        stages = network(n, kout)
        for name, levels, soft in comparators():
            d = np.ones((N_Q, n))
            d[:, :N_DB] = dn
            y = np.zeros((N_Q, n, C))
            y[:, :N_DB] = np.eye(C)[labels[db]]
            with np.errstate(over="ignore", invalid="ignore"):
                d, y = run(d, y, stages, soft)
            out_d, out_y = d[:, :K], y[:, :K]
            if not np.isfinite(out_d).all():
                print(f"{kout},{name},{levels},{len(stages)},DIVERGED")
                continue
            if name == "exact":               # the network itself must return the true K_out smallest
                want = np.sort(dn, axis=1)[:, :kout]
                assert np.allclose(d[:, :kout], want), "top-K network is wrong"
            pred = out_y.sum(1).argmax(1)
            err = np.abs(out_d - true_d).max(1)
            pure = (out_y.max(2) >= 0.95).all(1)
            print(f"{kout},{name},{levels},{len(stages)},{100 * (pred == true_pred).mean():.1f},"
                  f"{100 * (pred == gt).mean():.1f},{100 * (err < 0.5 * quantum).mean():.1f},"
                  f"{100 * (err <= 0.01).mean():.1f},{err.max():.4f},{100 * pure.mean():.1f}", flush=True)


if __name__ == "__main__":
    args = [a for a in sys.argv[1:] if a != "--public-bound"]
    main([int(a) for a in args] or [16, 32], "--public-bound" in sys.argv[1:])
