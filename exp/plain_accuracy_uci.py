#!/usr/bin/env python3
"""Plaintext k-NN with the UCI optdigits training set as database (not an encrypted measurement).

Usage: python3 -E -P plain_accuracy_uci.py <optdigits.tra>
File: https://archive.ics.uci.edu/ml/machine-learning-databases/optdigits/optdigits.tra
Queries come from sklearn's load_digits (the UCI test set). This is the split the thesis
wording ("500 random queries sampled from the UCI Digits test set") points to.
"""
import os
import sys

import numpy as np
from sklearn.datasets import load_digits

sys.path.append(os.path.dirname(os.path.abspath(__file__)))  # -P drops the script folder
import plain_accuracy as pa

N_TEST, SAMPLES = 500, 10000
TARGET = (491, 494)  # 98.2 % and 98.8 % of 500


def main():
    train = np.loadtxt(sys.argv[1], delimiter=",", dtype=np.int64)
    test = load_digits()
    assert train.shape == (3823, 65), train.shape
    assert train[:, :64].min() >= 0 and train[:, :64].max() <= 16
    assert set(train[:, 64]) == set(range(10))
    n_db, n_q = len(train), len(test.target)
    X = np.vstack([train[:, :64], test.data]) / 16.0
    y = np.concatenate([train[:, 64], test.target])
    db = np.arange(n_db)
    overlap = len({r.tobytes() for r in train[:, :64]} & {r.tobytes() for r in test.data.astype(np.int64)})

    print("# PLAINTEXT k-NN (not an encrypted measurement)")
    print(f"# database=optdigits.tra n={n_db}, queries from sklearn digits n={n_q}, identical rows in both: {overlap}")
    for k in (3, 5):
        pa.K = k
        hit = np.array([pa.evaluate(X, y, np.array([n_db + i]), db) for i in range(n_q)]).astype(int)
        names = ("top1", "top3_voted_classes", "top3_nearest_records")
        full = 100 * hit.mean(axis=0)
        print(f"\n## k={k}")
        print("all_queries," + ",".join(f"{n}={v:.2f}" for n, v in zip(names, full)))
        for label, part in (("first_500", hit[:N_TEST]), ("last_500", hit[-N_TEST:])):
            print(f"{label}," + ",".join(f"{n}={v:.2f}" for n, v in zip(names, 100 * part.mean(axis=0))))
        counts = np.array([hit[np.random.default_rng(s).choice(n_q, N_TEST, replace=False)].sum(axis=0)
                           for s in range(SAMPLES)])
        print(f"# {SAMPLES} random samples of {N_TEST} queries (seeds 0..{SAMPLES - 1})")
        print("metric,mean,std,min,max")
        for col, name in enumerate(names):
            v = 100 * counts[:, col] / N_TEST
            print(f"{name},{v.mean():.2f},{v.std():.2f},{v.min():.2f},{v.max():.2f}")
        for col, name in ((1, names[1]), (2, names[2])):
            both = (counts[:, 0] == TARGET[0]) & (counts[:, col] == TARGET[1])
            print(f"# samples with top1=98.2 and {name}=98.8 exactly: {int(both.sum())} of {SAMPLES}")


if __name__ == "__main__":
    main()
