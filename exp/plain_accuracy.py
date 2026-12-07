#!/usr/bin/env python3
"""Plaintext k-NN accuracy on sklearn Digits (manuscript Table II setup: N_test=500, k=5).

The manuscript does not say how the split was made or what "Top-3" means, so this
reports many random splits and both readings of Top-3. Nothing here is encrypted.
"""
import sys

import numpy as np
from sklearn.datasets import load_digits
from sklearn.model_selection import train_test_split

N_TEST, SPLITS, CLASSES = 500, 100, 10
K = 5  # manuscript says 5, the thesis says 3 (override: argv[1])


def fixed_splits(y):
    """Common non-random choices someone might have used, as (name, test indices, database indices)."""
    n = np.arange(len(y))
    yield "last_500_as_test", n[-N_TEST:], n[:-N_TEST]
    yield "first_500_as_test", n[:N_TEST], n[N_TEST:]
    for seed in (0, 42):
        db, test = train_test_split(n, test_size=N_TEST, random_state=seed)
        yield f"train_test_split_seed{seed}", test, db
        db, test = train_test_split(n, test_size=N_TEST, random_state=seed, stratify=y)
        yield f"train_test_split_seed{seed}_stratified", test, db


def evaluate(X, y, test, db):
    d = ((X[test, None, :] - X[db][None, :, :]) ** 2).sum(axis=2)
    nn = y[db][np.argsort(d, axis=1, kind="stable")[:, :K]]
    votes = np.stack([(nn == c).sum(axis=1) for c in range(CLASSES)], axis=1)
    rank = np.argsort(-votes, axis=1, kind="stable")  # ties -> smaller class id
    gt = y[test]
    top1 = (rank[:, 0] == gt).mean()
    # reading (i): among the 3 most voted classes that received at least one vote
    got_vote = np.take_along_axis(votes, rank[:, :3], axis=1) > 0
    top3_vote = ((rank[:, :3] == gt[:, None]) & got_vote).any(axis=1).mean()
    # reading (ii): among the labels of the 3 nearest records
    top3_near = (nn[:, :3] == gt[:, None]).any(axis=1).mean()
    return top1, top3_vote, top3_near


def main():
    data = load_digits()
    X, y = data.data / 16.0, data.target
    perms = [np.random.default_rng(s).permutation(len(y)) for s in range(SPLITS)]
    res = np.array([evaluate(X, y, p[:N_TEST], p[N_TEST:]) for p in perms]) * 100
    print("# PLAINTEXT k-NN (not an encrypted measurement)")
    print(f"# sklearn digits n={len(y)}, features/16, test={N_TEST}, database={len(y) - N_TEST}, "
          f"k={K}, splits={SPLITS} (seeds 0..{SPLITS - 1})")
    print("metric,mean,std,min,max,manuscript,splits_reaching_manuscript")
    for name, col, ref in (("top1", 0, 98.2), ("top3_voted_classes", 1, 98.8), ("top3_nearest_records", 2, 98.8)):
        v = res[:, col]
        print(f"{name},{v.mean():.2f},{v.std():.2f},{v.min():.2f},{v.max():.2f},{ref},"
              f"{int((v >= ref - 1e-9).sum())}")
    both = (np.abs(res[:, 0] - 98.2) < 1e-6)
    for name, col in (("top3_voted_classes", 1), ("top3_nearest_records", 2)):
        match = int((both & (np.abs(res[:, col] - 98.8) < 1e-6)).sum())
        print(f"# splits with top1=98.2 and {name}=98.8 exactly: {match}")
    print("fixed_split,top1,top3_voted_classes,top3_nearest_records")
    for name, test, db in fixed_splits(y):
        a, b, c = (100 * v for v in evaluate(X, y, test, db))
        print(f"{name},{a:.2f},{b:.2f},{c:.2f}")


if __name__ == "__main__":
    K = int(sys.argv[1]) if len(sys.argv) > 1 else K
    main()
