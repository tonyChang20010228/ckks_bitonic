#!/usr/bin/env python3
"""PLAINTEXT model of the whole pipeline over M clouds (nothing here is encrypted, no CKKS noise).

database split over M clouds -> per cloud: squared distance / 64, slot-packed Bitonic top-16
(exp/sim_topk_filter.py) -> coordinator: merge M*16 candidates, pad, full Bitonic sort as
src/ does -> sum the first k labels -> one-hot ArgMax polynomial (include/sign_stages.h).

Usage: python3 -E -P sim_multicloud.py <optdigits.tra>
Database = UCI optdigits.tra (3823), queries = all 1797 sklearn digits (the UCI test set).
"""
import json
import os
import sys

import numpy as np
from sklearn.datasets import load_digits

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.append(HERE)  # -P drops the script folder
import sim_soft_sort as ss
import sim_topk_filter as tk

C, KOUT, CLOUDS, KS, SEED = 10, 16, (2, 5, 10), (3, 5), 0
RAW = 64 * 256  # normalised distance -> squared distance on the 0..16 pixel values
RESOLUTION = 0.003  # gap of the fine comparator, normalised units


def next_pow2(n):
    return 1 << (n - 1).bit_length()


def pad_and_run(d, y, n, stages, soft):
    pd = np.ones((d.shape[0], n))
    pd[:, :d.shape[1]] = d
    py = np.zeros((d.shape[0], n, C))
    py[:, :d.shape[1]] = y
    return tk.run(pd, py, stages, soft)


def wilson(hits):
    n, p, z = len(hits), hits.mean(), 1.96
    centre = (p + z * z / (2 * n)) / (1 + z * z / n)
    half = z * np.sqrt(p * (1 - p) / n + z * z / (4 * n * n)) / (1 + z * z / n)
    return f"{100 * p:.2f},{100 * (centre - half):.2f},{100 * min(1.0, centre + half):.2f}"


def main():
    train = np.loadtxt(sys.argv[1], delimiter=",", dtype=np.int64)
    assert train.shape == (3823, 65), train.shape
    test = load_digits()
    X, lab = train[:, :64] / 16.0, train[:, 64]
    Q, gt = test.data / 16.0, test.target
    dist = ((Q * Q).sum(1)[:, None] + (X * X).sum(1)[None, :] - 2.0 * Q @ X.T) / 64.0
    assert dist.min() > -1e-12 and dist.max() <= 1.0
    n_q = len(gt)

    order = np.argsort(dist, axis=1, kind="stable")
    ranked = np.take_along_axis(dist, order, axis=1)
    exact_votes = {k: np.stack([(lab[order[:, :k]] == c).sum(1) for c in range(C)], axis=1) for k in KS}
    exact_pred = {k: v.argmax(1) for k, v in exact_votes.items()}  # ties -> lowest class

    with open(os.path.join(HERE, "..", "results", "sign_design.json")) as f:
        designs = json.load(f)
    soft = {name: tk.composite([s["coef"] for s in designs[key]["stages"]])
            for name, key in (("default", "0.01_0.05"), ("fine", "0.003_0.01"))}
    soft["exact"] = tk.exact
    sign_polys = ss.stages("sign_stages.h", "kSignStages")

    print("# PLAINTEXT model, not an encrypted measurement; no CKKS or bootstrapping noise")
    print(f"# database=optdigits.tra n={len(lab)} split at random over M clouds (seed {SEED}), "
          f"queries={n_q} sklearn digits, K_out={KOUT}, distance = squared / 64")
    print("# comparators: exact, default = minimax 0.01_0.05 (include/sign_cmp.h), "
          "fine = minimax 0.003_0.01 (include/sign_cmp_fine.h)")
    for k in KS:
        print(f"# exact k-NN accuracy k={k}: {100 * (exact_pred[k] == gt).mean():.2f}%")
    print("M,records_per_cloud,local_n,local_stages,coord_n,coord_stages,filter,coord,k,"
          "agree_pct,agree_lo95,agree_hi95,acc_pct,acc_lo95,acc_hi95,"
          "topk_dist_err_median,topk_dist_err_p99,topk_dist_err_max,argmax_not_onehot_pct")

    detail = {}  # (M, k) -> disagreeing queries of the fine/fine pipeline
    shuffled = np.random.default_rng(SEED).permutation(len(lab))
    for m_clouds in CLOUDS:
        parts = np.array_split(shuffled, m_clouds)
        local_n = next_pow2(max(len(p) for p in parts))
        local_stages = tk.network(local_n, KOUT)
        coord_n = next_pow2(m_clouds * KOUT)
        coord_stages = tk.network(coord_n, coord_n)  # full Bitonic sort
        for filt in ("exact", "fine"):
            cand_d, cand_y = [], []
            for part in parts:
                d, y = pad_and_run(dist[:, part], np.eye(C)[lab[part]][None].repeat(n_q, 0),
                                   local_n, local_stages, soft[filt])
                if filt == "exact":
                    assert np.allclose(d[:, :KOUT], np.sort(dist[:, part], axis=1)[:, :KOUT])
                cand_d.append(d[:, :KOUT].copy())
                cand_y.append(y[:, :KOUT].copy())
                del d, y
            cand_d, cand_y = np.concatenate(cand_d, 1), np.concatenate(cand_y, 1)
            for coord in ("exact", "default", "fine"):
                d, y = pad_and_run(cand_d, cand_y, coord_n, coord_stages, soft[coord])
                assert np.isfinite(d).all()
                for k in KS:
                    ss.K = k
                    out = ss.onehot_argmax(y[:, :k].sum(1), sign_polys)
                    pred = out.argmax(1)
                    err = np.abs(d[:, :k] - ranked[:, :k]).max(1) * RAW
                    dirty = np.abs(out - np.eye(C)[pred]).max(1) >= 0.1
                    print(f"{m_clouds},{len(parts[0])},{local_n},{len(local_stages)},{coord_n},"
                          f"{len(coord_stages)},{filt},{coord},{k},{wilson(pred == exact_pred[k])},"
                          f"{wilson(pred == gt)},{np.median(err):.1f},{np.percentile(err, 99):.1f},"
                          f"{err.max():.1f},{100 * dirty.mean():.2f}", flush=True)
                    if filt == "fine" and coord == "fine":
                        detail[m_clouds, k] = np.flatnonzero(pred != exact_pred[k]), pred

    print("\n# Why does fine/fine disagree with exact k-NN? gap = distance(rank k+1) - distance(rank k), raw units")
    print(f"# comparator resolution = {RESOLUTION * RAW:.0f} raw units; margin = winner votes - runner-up votes")
    print("M,k,group,queries,median_gap,gap_zero_pct,gap_below_resolution_pct,vote_margin_le1_pct,"
          "pipeline_right_gt_pct,exact_right_gt_pct")
    for (m_clouds, k), (bad, pred) in detail.items():
        gap = np.rint((ranked[:, k] - ranked[:, k - 1]) * RAW)
        top2 = np.sort(exact_votes[k], axis=1)[:, -2:]
        margin = top2[:, 1] - top2[:, 0]
        for group, idx in (("disagree", bad), ("all", np.arange(n_q))):
            if len(idx) == 0:
                print(f"{m_clouds},{k},{group},0")
                continue
            print(f"{m_clouds},{k},{group},{len(idx)},{np.median(gap[idx]):.0f},{100 * (gap[idx] == 0).mean():.1f},"
                  f"{100 * (gap[idx] < RESOLUTION * RAW).mean():.1f},{100 * (margin[idx] <= 1).mean():.1f},"
                  f"{100 * (pred[idx] == gt[idx]).mean():.1f},{100 * (exact_pred[k][idx] == gt[idx]).mean():.1f}")


if __name__ == "__main__":
    main()
