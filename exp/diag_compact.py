#!/usr/bin/env python3
"""Replay qs::Compact in plaintext on the decrypted mask of a `qs_filter --debug 1` run.

usage: diag_compact.py results/qs_diag_n32_q1.txt results/sign_design.json_or_sign_eq.h [N] [K_cap] [esq]
Checks (1) whether the plaintext replay matches the encrypted slot masses f_r, (2) what happens if the
mask is rounded to {0,1}, (3) how far idx_j may be from an integer before the selector fails.
"""
import re
import sys

import numpy as np


def load_stages(path):
    txt = open(path).read()
    body = txt[txt.index("kEqStages"):]
    return [[float(v) for v in s.split(",")] for s in re.findall(r"\{([^{}]+)\},", body)]


def sign(z, stages):
    for c in stages:
        z = sum(ck * z ** (2 * k + 1) for k, ck in enumerate(c))
    return z


def selector(delta, N, stages, esq):
    e = 1 - sign(delta / N, stages) ** 2
    return e ** (2 ** esq)


def compact(m, N, K, stages, esq):
    idx = np.cumsum(m)
    r = np.arange(1, K + 1)
    em = selector(idx[None, :] - r[:, None], N, stages, esq) * m[None, :]
    return idx, em


def main():
    log, header = sys.argv[1], sys.argv[2]
    N = int(sys.argv[3]) if len(sys.argv) > 3 else 32
    K = int(sys.argv[4]) if len(sys.argv) > 4 else 16
    esq = int(sys.argv[5]) if len(sys.argv) > 5 else 2
    stages = load_stages(header)
    m, mstar, amb, dn, f_enc, cs = [], [], [], [], {}, []
    for line in open(log):
        p = line.strip().split(",")
        if p[:2] == ["dbg", "j"]:
            m.append(float(p[4]))
            mstar.append(float(p[6]))
            amb.append(int(p[8]))
            dn.append(float(p[10]))
        elif p[:2] == ["dbg", "r"]:
            f_enc[int(p[2])] = float(p[6])
        elif p[:2] == ["dbg", "c"]:
            cs.append(line.strip())
    m, mstar = np.array(m), np.array(mstar)
    assert len(m) == N, (len(m), N)

    print("== count tests ==")
    print("\n".join(cs))
    idx, em = compact(m, N, K, stages, esq)
    print("== records (storage order) ==")
    print("j  m  mstar  amb  dn  idx  best_slot  selector*m")
    for j in range(N):
        r = int(np.argmax(em[:, j]))
        print(f"{j:2d} {m[j]:12.8f} {int(mstar[j])} {amb[j]} {dn[j]:.4f} {idx[j]:9.5f} {r + 1:3d} {em[r, j]:8.5f}")
    f = em.sum(axis=1)
    print("== slots: encrypted f_r vs plaintext replay ==")
    for r in range(1, K + 1):
        print(f"r={r:2d} enc={f_enc.get(r, float('nan')):9.5f} replay={f[r - 1]:9.5f}")
    if f_enc:
        diff = max(abs(f_enc[r] - f[r - 1]) for r in f_enc)
        print(f"max |enc - replay| = {diff:.3e}")

    _, em_round = compact(np.round(np.clip(m, 0, 1)), N, K, stages, esq)
    print(f"filled slots: replay={int((f > 0.5).sum())} rounded_mask={int((em_round.sum(axis=1) > 0.5).sum())} "
          f"plaintext_kept={int(mstar.sum())}")
    print(f"sum|m - round(m)| = {np.abs(m - np.round(m)).sum():.6f}, sum|m - mstar| = {np.abs(m - mstar).sum():.6f}")

    print("== selector value at idx = r + delta ==")
    for d in [0, 0.005, 0.01, 0.02, 0.05, 0.1, 0.25, 0.5, 1, 2, 3]:
        print(f"delta={d:6.3f} selector={selector(np.float64(d), N, stages, esq):.5f}")


if __name__ == "__main__":
    main()
