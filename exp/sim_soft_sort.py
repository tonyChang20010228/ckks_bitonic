#!/usr/bin/env python3
"""How often does the approximate comparator change the coordinator's answer? PLAINTEXT model, no CKKS noise.

Same bitonic network and one-hot ArgMax polynomial (include/sign_stages.h) as the coordinator,
repeated for every comparator design in results/sign_design.json (made by exp/sign_design.py).
Each trial: L random Digits records as the merged candidates, one other record as the query,
k=3, public score range as in exp/boot_coord.cpp. All designs see the same trials.
"""
import json
import pathlib
import re

import numpy as np
from sklearn.datasets import load_digits

K, C, TRIALS = 3, 10, 20000
ROOT = pathlib.Path(__file__).resolve().parent.parent


def stages(header, name):
    body = re.search(name + r" = \{(.*?)\n\};", (ROOT / "include" / header).read_text(), re.S).group(1)
    return [np.array([float(v) for v in row.split(",")]) for row in re.findall(r"\{(.*?)\}", body)]


def compose(z, polys):
    for c in polys:
        z2, power, out = z * z, z, 0.0
        for coef in c:
            out = out + coef * power
            power = power * z2
        z = out
    return z


def soft_sort(d, y, cmp_polys):
    d, y = d.copy(), y.copy()
    n = d.shape[1]
    k = 2
    while k <= n:
        j = k // 2
        while j >= 1:
            for lo in range(n):
                hi = lo ^ j
                if hi <= lo:
                    continue
                a, b = d[:, lo].copy(), d[:, hi].copy()
                ya, yb = y[:, lo].copy(), y[:, hi].copy()
                m = 0.5 - 0.5 * compose(a - b, cmp_polys)  # ~1 iff a < b
                mn, mx = (lo, hi) if lo & k == 0 else (hi, lo)
                d[:, mn], d[:, mx] = b - m * (b - a), a + m * (b - a)
                y[:, mn], y[:, mx] = yb - m[:, None] * (yb - ya), ya + m[:, None] * (yb - ya)
            j //= 2
        k *= 2
    return d, y


def onehot_argmax(votes, sign_polys):
    v = votes / (K + 1)
    out = np.ones_like(v)
    for s in range(1, C):
        off = np.where(np.arange(C) + s < C, 0.5, -0.5) / (K + 1)
        x = v - np.roll(v, -s, axis=1) + off
        out *= 0.5 + 0.5 * compose(x, sign_polys)
    return out


def main():
    data = load_digits()
    X, labels = data.data / 16.0, data.target
    sq = (X * X).sum(axis=1)
    sub = sq[::3, None] - 2 * X[::3] @ X[::3].T
    lo, hi = sub.min(), sub.max()
    lo, hi = lo - 0.01 * (hi - lo), hi + 0.01 * (hi - lo)
    sign_polys = stages("sign_stages.h", "kSignStages")
    designs = json.loads((ROOT / "results" / "sign_design.json").read_text())
    current = stages("sign_cmp.h", "kCmpStages")
    in_use = [name for name, des in designs.items() if len(des["stages"]) == len(current)
              and all(np.array_equal(s["coef"], c) for s, c in zip(des["stages"], current))]

    print("# PLAINTEXT model of the encrypted coordinator (not an encrypted measurement)")
    print(f"# digits, k={K}, classes={C}, trials={TRIALS} per row, seed 1")
    print("# control = the same ArgMax polynomial fed with the votes of an exact sort")
    print(f"# design = gap_error; comparator in include/sign_cmp.h now: {', '.join(in_use) or 'none of these'}")
    print("design,levels_per_cswap,L,wrong_label_pct,control_wrong_label_pct,output_not_clean_onehot_pct,"
          "max_score_err_mean,max_score_err_worst")
    rng = np.random.default_rng(1)
    for L in (8, 16, 32):
        idx = np.array([rng.choice(len(labels), L + 1, replace=False) for _ in range(TRIALS)])
        db, q = idx[:, :L], idx[:, L]
        score = sq[db] - 2 * np.einsum("tld,td->tl", X[db], X[q])
        d = (score - lo) / (hi - lo)
        y = np.eye(C)[labels[db]]
        order = np.argsort(d, axis=1, kind="stable")
        exact_votes = np.take_along_axis(y, order[:, :K, None], axis=1).sum(axis=1)
        expected = exact_votes.argmax(axis=1)  # ties -> lowest class
        control = onehot_argmax(exact_votes, sign_polys).argmax(axis=1) != expected
        for name, des in designs.items():
            sd, sy = soft_sort(d, y, [np.array(s["coef"]) for s in des["stages"]])
            out = onehot_argmax(sy[:, :K].sum(axis=1), sign_polys)
            wrong = out.argmax(axis=1) != expected
            dirty = np.abs(out - np.eye(C)[expected]).max(axis=1) >= 0.1
            err = np.abs(sd - np.take_along_axis(d, order, axis=1)).max(axis=1)
            print(f"{name},{des['levels'] + 1},{L},{100 * wrong.mean():.2f},{100 * control.mean():.2f},"
                  f"{100 * dirty.mean():.2f},{err.mean():.4f},{err.max():.4f}", flush=True)


if __name__ == "__main__":
    main()
