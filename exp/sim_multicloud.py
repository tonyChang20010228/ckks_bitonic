#!/usr/bin/env python3
"""PLAINTEXT model of the whole pipeline over M clouds (nothing here is encrypted, no CKKS noise).

database split over M clouds -> per cloud: squared distance / public bound, slot-packed Bitonic
top-16 (exp/sim_topk_filter.py) -> coordinator: merge M*16 candidates, pad, full Bitonic sort as
src/ does -> sum the first k labels -> one-hot ArgMax polynomial (include/sign_stages.h).

Usage (Linux, uses fork):
  python3 -E -P sim_multicloud.py <optdigits.tra>          UCI split, M = 2, 5, 10
  python3 -E -P sim_multicloud.py stress <optdigits.tra>   class-skewed clouds, per-cloud distance offsets
  python3 -E -P sim_multicloud.py mnist <data_dir>         60000 records, M = 10, two distance bounds
  python3 -E -P sim_multicloud.py covtype <data_dir>       81920 SAMPLED Covertype records, M = 10
UCI split: database = optdigits.tra (3823), queries = all 1797 sklearn digits (the UCI test set).
"""
import json
import multiprocessing
import os
import sys

import numpy as np
from sklearn.datasets import fetch_covtype, fetch_openml, load_digits

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.append(HERE)  # -P drops the script folder
import sim_soft_sort as ss
import sim_topk_filter as tk

C, KOUT, CLOUDS, KS, SEED = 10, 16, (2, 5, 10), (3, 5), 0
RAW = 64 * 256  # digits: normalised distance -> squared distance on the 0..16 pixel values
RESOLUTION = 0.003  # gap of the fine comparator, normalised units
WORKERS, CHUNK = 8, 100

with open(os.path.join(HERE, "..", "results", "sign_design.json")) as _f:
    _designs = json.load(_f)
SOFT = {name: tk.composite([s["coef"] for s in _designs[key]["stages"]])
        for name, key in (("default", "0.01_0.05"), ("fine", "0.003_0.01"))}
SOFT["exact"] = tk.exact
SIGN = ss.stages("sign_stages.h", "kSignStages")
_G = {}  # inputs of the forked filter workers


def next_pow2(n):
    return 1 << (n - 1).bit_length()


def pad_and_run(d, y, n, stages, soft):
    pd = np.ones((d.shape[0], n))
    pd[:, :d.shape[1]] = d
    py = np.zeros((d.shape[0], n, C))
    py[:, :d.shape[1]] = y
    return tk.run(pd, py, stages, soft)


def _filter_chunk(job):
    part, rows = job
    d = _G["dist"][rows][:, part]
    y = np.broadcast_to(np.eye(C)[_G["lab"][part]], (len(d), len(part), C))
    d, y = pad_and_run(d, y, _G["n"], _G["stages"], SOFT[_G["filt"]])
    return d[:, :KOUT].copy(), y[:, :KOUT].copy()


def local_filter(dist, lab, parts, filt):
    """Top-KOUT of every cloud: list of (queries, KOUT) distances and list of (queries, KOUT, C) labels."""
    n = next_pow2(max(len(p) for p in parts))
    _G.update(dist=dist, lab=lab, n=n, stages=tk.network(n, KOUT), filt=filt)
    jobs = [(part, slice(s, s + CHUNK)) for part in parts for s in range(0, len(dist), CHUNK)]
    with multiprocessing.get_context("fork").Pool(WORKERS) as pool:
        out = pool.map(_filter_chunk, jobs, chunksize=1)
    per = len(jobs) // len(parts)
    cand_d = [np.concatenate([o[0] for o in out[i * per:(i + 1) * per]]) for i in range(len(parts))]
    cand_y = [np.concatenate([o[1] for o in out[i * per:(i + 1) * per]]) for i in range(len(parts))]
    if filt == "exact":
        for part, d in zip(parts, cand_d):
            assert np.allclose(d, np.sort(dist[:, part], axis=1)[:, :KOUT])
    return cand_d, cand_y


def coordinate(cand_d, cand_y, coord):
    d, y = np.concatenate(cand_d, 1), np.concatenate(cand_y, 1)
    n = next_pow2(d.shape[1])
    d, y = pad_and_run(d, y, n, tk.network(n, n), SOFT[coord])  # full Bitonic sort
    assert np.isfinite(d).all()
    return d, y


def vote(y, k):
    ss.K = k
    out = ss.onehot_argmax(y[:, :k].sum(1), SIGN)
    pred = out.argmax(1)
    dirty = np.abs(out - np.eye(C)[pred]).max(1) >= 0.1
    return pred, dirty


def exact_knn(dist, lab):
    order = np.argsort(dist, axis=1, kind="stable")[:, :max(KS) + 1]
    ranked = np.take_along_axis(dist, order, axis=1)
    votes = {k: np.stack([(lab[order[:, :k]] == c).sum(1) for c in range(C)], axis=1) for k in KS}
    return ranked, votes, {k: v.argmax(1) for k, v in votes.items()}  # ties -> lowest class


def wilson(hits):
    n, p, z = len(hits), hits.mean(), 1.96
    centre = (p + z * z / (2 * n)) / (1 + z * z / n)
    half = z * np.sqrt(p * (1 - p) / n + z * z / (4 * n * n)) / (1 + z * z / n)
    return f"{100 * p:.2f},{100 * (centre - half):.2f},{100 * min(1.0, centre + half):.2f}"


def load_uci(path):
    train = np.loadtxt(path, delimiter=",", dtype=np.int64)
    assert train.shape == (3823, 65), train.shape
    test = load_digits()
    X, lab = train[:, :64] / 16.0, train[:, 64]
    Q, gt = test.data / 16.0, test.target
    dist = ((Q * Q).sum(1)[:, None] + (X * X).sum(1)[None, :] - 2.0 * Q @ X.T) / 64.0
    assert dist.min() > -1e-12 and dist.max() <= 1.0
    return dist, lab, gt


def main_uci(path):
    dist, lab, gt = load_uci(path)
    n_q = len(gt)
    ranked, exact_votes, exact_pred = exact_knn(dist, lab)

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
        coord_n = next_pow2(m_clouds * KOUT)
        for filt in ("exact", "fine"):
            cand_d, cand_y = local_filter(dist, lab, parts, filt)
            for coord in ("exact", "default", "fine"):
                d, y = coordinate(cand_d, cand_y, coord)
                for k in KS:
                    pred, dirty = vote(y, k)
                    err = np.abs(d[:, :k] - ranked[:, :k]).max(1) * RAW
                    print(f"{m_clouds},{len(parts[0])},{local_n},{len(tk.network(local_n, KOUT))},{coord_n},"
                          f"{len(tk.network(coord_n, coord_n))},{filt},{coord},{k},{wilson(pred == exact_pred[k])},"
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


def main_stress(path):
    dist, lab, gt = load_uci(path)
    _, _, exact_pred = exact_knn(dist, lab)
    shuffled = np.random.default_rng(SEED).permutation(len(lab))
    by_class = np.argsort(lab, kind="stable")  # each cloud holds only a few classes
    scenarios = (("random_split", shuffled, None), ("split_by_class", by_class, None),
                 ("offset_-29..-24", shuffled, (-29, -24)), ("offset_-100..0", shuffled, (-100, 0)))

    print("# PLAINTEXT model, not an encrypted measurement. UCI split, fine comparator in filter and coordinator")
    print("# offset = an independent constant per (query, cloud), uniform in the range, raw squared-distance units,")
    print("# added to that cloud's candidates; -29..-24 is what the encrypted filter runs showed")
    print("scenario,M,k,agree_pct,agree_lo95,agree_hi95,acc_pct,acc_lo95,acc_hi95,argmax_not_onehot_pct")
    for name, order, offset in scenarios:
        for m_clouds in CLOUDS:
            cand_d, cand_y = local_filter(dist, lab, np.array_split(order, m_clouds), "fine")
            if offset:
                off = np.random.default_rng(SEED + 1).uniform(*offset, (len(gt), m_clouds)) / RAW
                cand_d = [d + off[:, m:m + 1] for m, d in enumerate(cand_d)]
            _, y = coordinate(cand_d, cand_y, "fine")
            for k in KS:
                pred, dirty = vote(y, k)
                print(f"{name},{m_clouds},{k},{wilson(pred == exact_pred[k])},{wilson(pred == gt)},"
                      f"{100 * dirty.mean():.2f}", flush=True)


def load_large(name, data_dir, n_q, n_calib):
    """database, labels, queries, query labels, calibration records, two header lines."""
    if name == "mnist":
        data = fetch_openml("mnist_784", version=1, as_frame=False, parser="liac-arff", data_home=data_dir)
        X, y = data.data / 255.0, data.target.astype(int)
        cal = X[60000 + n_q:60000 + n_q + n_calib]  # test images that are neither database nor query
        return (X[:60000], y[:60000], X[60000:60000 + n_q], y[60000:60000 + n_q], cal,
                f"MNIST database=60000 train, queries=first {n_q} test", "[0,1] pixels", "spare test images")
    data = fetch_covtype(data_home=data_dir)
    X = data.data.astype(np.float64)
    lo, hi = X.min(0), X.max(0)
    X, y = (X - lo) / np.where(hi > lo, hi - lo, 1), data.target - 1  # scaling uses the whole dataset
    perm = np.random.default_rng(SEED).permutation(len(y))
    n_db = 81920
    q, cal, db = perm[:n_q], perm[n_q:n_q + n_calib], perm[n_q + n_calib:n_q + n_calib + n_db]
    return (X[db], y[db], X[q], y[q], X[cal],
            f"Covertype database={n_db} SAMPLED of {len(y)}, queries={n_q} others", "min-max scaled features",
            "spare records")


def main_large(name, data_dir, m_clouds=10, n_q=1000, n_calib=2000):
    db, lab, Q, gt, cal, title, units, cal_name = load_large(name, data_dir, n_q, n_calib)
    worst = float(db.shape[1])  # every feature is in [0,1]

    def sqdist(a, b):
        return (a * a).sum(1)[:, None] + (b * b).sum(1)[None, :] - 2.0 * a @ b.T

    sq = np.maximum(sqdist(Q, db), 0.0)
    calib_bound = float(np.ceil(1.2 * sqdist(cal, cal).max()))
    ranked, exact_votes, exact_pred = exact_knn(sq, lab)
    parts = np.array_split(np.random.default_rng(SEED).permutation(len(lab)), m_clouds)
    local_n = next_pow2(max(len(p) for p in parts))

    print("# PLAINTEXT model, not an encrypted measurement; no CKKS or bootstrapping noise")
    print(f"# {title}, M={m_clouds} ({len(parts[0])} per cloud, "
          f"padded to {local_n}, {len(tk.network(local_n, KOUT))} stages), K_out={KOUT}")
    print(f"# distances = squared Euclidean on {units}; worst-case bound {worst:.0f}, calibrated bound {calib_bound:.0f} "
          f"(1.2 x max pairwise distance of {n_calib} {cal_name})")
    print(f"# largest query-database distance {sq.max():.1f}, median nearest {np.median(ranked[:, 0]):.1f}")
    for k in KS:
        print(f"# exact k-NN accuracy k={k}: {100 * (exact_pred[k] == gt).mean():.2f}%")
    print("bound,bound_value,distances_over_bound,filter,coord,k,agree_pct,agree_lo95,agree_hi95,"
          "acc_pct,acc_lo95,acc_hi95,topk_dist_err_median,topk_dist_err_p99,topk_dist_err_max,argmax_not_onehot_pct")

    notes = []
    for name, bound in (("worst_case", worst), ("calibrated", calib_bound)):
        dist = sq / bound
        over = int((dist > 1).sum())
        for filt in ("exact", "fine"):
            cand_d, cand_y = local_filter(dist, lab, parts, filt)
            for coord in ("exact", "fine"):
                d, y = coordinate(cand_d, cand_y, coord)
                for k in KS:
                    pred, dirty = vote(y, k)
                    err = np.abs(d[:, :k] * bound - ranked[:, :k]).max(1)
                    print(f"{name},{bound:.0f},{over},{filt},{coord},{k},{wilson(pred == exact_pred[k])},"
                          f"{wilson(pred == gt)},{np.median(err):.3f},{np.percentile(err, 99):.3f},"
                          f"{err.max():.3f},{100 * dirty.mean():.2f}", flush=True)
                    if filt == "fine" and coord == "fine":
                        top2 = np.sort(exact_votes[k], axis=1)[:, -2:]
                        margin = top2[:, 1] - top2[:, 0]
                        gap = ranked[:, k] - ranked[:, k - 1]
                        bad = pred != exact_pred[k]
                        notes.append(f"{name},{k},{int(bad.sum())},{RESOLUTION * bound:.2f},{np.median(gap):.3f},"
                                     f"{100 * (gap < RESOLUTION * bound).mean():.1f},"
                                     f"{100 * (margin[bad] <= 1).mean() if bad.any() else 0:.1f},"
                                     f"{100 * (margin <= 1).mean():.1f}")
    print("\n# fine/fine: gap = distance(rank k+1) - distance(rank k); margin = winner votes - runner-up votes")
    print("bound,k,disagreeing_queries,comparator_resolution,median_gap,gap_below_resolution_pct,"
          "disagree_with_margin_le1_pct,all_with_margin_le1_pct")
    print("\n".join(notes))


if __name__ == "__main__":
    if sys.argv[1] in ("mnist", "covtype"):
        main_large(sys.argv[1], sys.argv[2])
    elif sys.argv[1] == "stress":
        main_stress(sys.argv[2])
    else:
        main_uci(sys.argv[1])
