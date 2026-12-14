"""
Oblivious Quick-Select local filter (fixed T rounds, rank tracking) -- plaintext reference.

Every step uses only: add, multiply, public rotations (prefix sums), and a comparator
step(x) ~ 1[x > 0].  No branch depends on data, so each line maps 1:1 to a CKKS op.

State per element j (two 0/1 masks, encrypted in CKKS):
    A_j = 1[d_j <= L]   accepted  (definitely among the K_out smallest)
    B_j = 1[d_j <= H]   not rejected
    U_j = B_j - A_j     undecided, L < d_j <= H
Invariant: sum(A) <= K_out <= sum(B)   (L, H bracket the K_out-th smallest distance)

Round t (public random rho_t in (0,1)):
    P_j   = prefix_sum(U)_j                       # position among undecided
    sel_j = U_j * step(1.5 - P_j)                 # first undecided element (default rule)
          [alt. 'random': tgt = rho_t*sum(U)+0.5,
                sel_j = U_j*(step(P_j-tgt+0.5) - step(P_j-tgt-0.5))]
    Slot order must be a public random shuffle (done once by the data owner), so the
    first undecided element is a uniformly random pivot.
    p     = sum_j sel_j * d_j                     # pivot value
    c_j   = step(p + delta - d_j)                 # 1[d_j <= p]
    r     = sum(c)                                # global rank of pivot
    b     = step(K_out + 0.5 - r)                 # 1[r <= K_out] -> move L up, else H down
    e     = step(sum(U) - 0.5)                    # no-op once nothing is undecided
    A    <- A + e*b*(c - A)
    B    <- B + e*(1-b)*(c - sel - B)

Finish ("left side all kept, fill K_out - |A| from the right"):
    need  = K_out - sum(A)
    Q_j   = prefix_sum(U)_j
    keep  = A + U * step(need + 0.5 - Q)
Then the usual prefix-sum compaction into K_out slots, empty slots get D_max.
"""
import numpy as np
from sklearn.datasets import load_digits


def step(x):
    """Exact comparator. In CKKS this is the composite polynomial (f3^28)."""
    return (x > 0).astype(np.float64) if isinstance(x, np.ndarray) else float(x > 0)


def oblivious_qs_filter(d, labels_onehot, K_out, T, rhos, D_max, cmp=step, pivot_rule="first", gap=None):
    N = len(d)
    # half of the public tie-break grid spacing (must match how d was tie-broken)
    delta = 0.5 * (gap if gap is not None else 1.0 / (N + 1))
    A = np.zeros(N)
    B = np.ones(N)
    for t in range(T):
        U = B - A
        nU = U.sum()
        P = np.cumsum(U)                   # CKKS: log N rotations
        if pivot_rule == "first":          # first undecided in (randomly shuffled) slot order
            sel = U * cmp(1.5 - P)         # 1[P_j == 1]; comparator margin >= 0.5
        else:                              # random undecided via public rho_t
            tgt = rhos[t] * nU + 0.5
            sel = U * (cmp(P - tgt + 0.5) - cmp(P - tgt - 0.5))
        p = (sel * d).sum()                # CKKS: rotate-and-sum, then broadcast
        c = cmp(p + delta - d)
        r = c.sum()
        b = cmp(K_out + 0.5 - r)
        e = cmp(nU - 0.5)
        A = A + e * b * (c - A)
        B = B + e * (1 - b) * (c - sel - B)   # rank(p) > K_out -> p itself is rejected too
    U = B - A
    need = K_out - A.sum()
    Q = np.cumsum(U)
    keep = A + U * cmp(need + 0.5 - Q)

    # prefix-sum compaction into exactly K_out slots (slot r <- element with prefix == r)
    pos = np.cumsum(keep)
    out_d = np.empty(K_out)
    out_y = np.zeros((K_out, labels_onehot.shape[1]))
    for rr in range(1, K_out + 1):
        W = keep * cmp(0.5 - np.abs(pos - rr))   # 1[pos_j == rr] for kept j
        occ = W.sum()
        out_d[rr - 1] = (W * d).sum() + (1 - occ) * D_max
        out_y[rr - 1] = W @ labels_onehot
    info = dict(nA=A.sum(), nB=B.sum(), nkeep=keep.sum())
    return out_d, out_y, info


def knn_label(dist, onehot, k):
    idx = np.argsort(dist, kind="stable")[:k]
    votes = onehot[idx].sum(0)
    return int(np.argmax(votes)), set()


def run(M, K_out, T_list, k=5, n_test=500, seed=0, pivot_rule="first"):
    X, y = load_digits(return_X_y=True)
    rng = np.random.default_rng(seed)
    perm = rng.permutation(len(X))
    X, y = X[perm], y[perm]
    Xtr, ytr, Xte = X[:1297], y[:1297], X[1297:1297 + n_test]
    Ytr = np.eye(10)[ytr]
    N = len(Xtr)
    D_max = 64 * 16 ** 2 + 1.0            # above any squared distance + tie offset
    clouds = np.array_split(np.arange(N), M)

    res = {T: dict(topk=0, label=0, nA_min=1e9, guarantee=0) for T in T_list}
    for qi, q in enumerate(Xte):
        d_all = ((Xtr - q) ** 2).sum(1) + np.arange(N) / (N + 1)   # global tie-break
        true_top = set(np.argsort(d_all)[:k])
        true_lab = int(np.argmax(Ytr[np.argsort(d_all)[:k]].sum(0)))
        for T in T_list:
            pool_d, pool_y, pool_id = [], [], []
            ok_guar = True
            for ci, ids in enumerate(clouds):
                prng = np.random.default_rng(hash((seed, qi, ci)) % 2**32)  # public PRF
                rhos = prng.random(T)
                od, oy, info = oblivious_qs_filter(d_all[ids], Ytr[ids], K_out, T, rhos, D_max, pivot_rule=pivot_rule, gap=1.0 / (N + 1))
                pool_d.append(od); pool_y.append(oy)
                # map back to ids for recall check (plaintext bookkeeping only)
                pool_id.append([ids[np.argmin(np.abs(d_all[ids] - v))] if v < D_max else -1 for v in od])
                res[T]["nA_min"] = min(res[T]["nA_min"], info["nA"])
                n_local = len(ids)
                local_need = min(k, n_local)
                if not (info["nA"] >= local_need or info["nB"] <= K_out):
                    ok_guar = False
            pd = np.concatenate(pool_d); py = np.vstack(pool_y); pid = np.concatenate(pool_id)
            order = np.argsort(pd, kind="stable")[:k]
            got = set(pid[order])
            lab = int(np.argmax(py[order].sum(0)))
            res[T]["topk"] += (got == true_top)
            res[T]["label"] += (lab == true_lab)
            res[T]["guarantee"] += ok_guar
    return res, n_test


if __name__ == "__main__":
    import sys
    M = int(sys.argv[1]); K_out = int(sys.argv[2])
    T_list = [int(t) for t in sys.argv[3].split(",")]
    rule = sys.argv[4] if len(sys.argv) > 4 else "first"
    res, n = run(M, K_out, T_list, pivot_rule=rule)
    print(f"M={M} N_i~{1297//M} K_out={K_out} pivot={rule}")
    print("T | top-k set exact | label agree | certified (|A|>=k or |B|<=K_out, all clouds)")
    for T in T_list:
        r = res[T]
        print(f"{T:2d} | {r['topk']/n*100:6.1f}% | {r['label']/n*100:6.1f}% | {r['guarantee']/n*100:6.1f}%")
