"""
Alternative local filter: SIMD-packed Bitonic top-K_out selection (no prefix-sum compaction).

All N_i distances (padded to 2^m with dummies) sit in slots of ONE ciphertext; each Bitonic stage is
a single slot-wise compare-exchange (rotation + comparator polynomial + 2 mask multiplications),
applied identically to the label ciphertexts.  Output = first K_out slots.

Top-K selection network (cheaper than a full sort):
  sort blocks of size K_out (alternating direction)  -> log2(K)(log2(K)+1)/2 stages
  then repeat: pairwise elementwise min of adjacent blocks (1 stage) + re-sort merged block (log2 K stages)
  until one block remains                             -> log2(N/K) * (1 + log2 K) stages

Comparator: exact, or soft m = (f^n(z)+1)/2, z = (b - a)/tau, f(x) = 1.5x - 0.5x^3.
Soft compare-exchange blends records whose distances are close -> labels may smear.
Success metrics per query:
  topk_set : the k smallest output slots carry exactly the true top-k records (label purity >= 0.95)
  label    : vote over the k smallest output slots equals plaintext kNN vote
"""
import math
import numpy as np
from sklearn.datasets import load_digits

X, y = load_digits(return_X_y=True)
rng0 = np.random.default_rng(0)
perm = rng0.permutation(len(X)); te, tr = perm[:500], perm[500:]
Xtr, ytr, Xte = X[tr], y[tr], X[te]
k, C = 5, 10


def lt_mask(a, b, tau, n_iter):
    if n_iter is None:
        return (a < b).astype(float)
    z = np.clip((b - a) / tau, -1, 1)
    for _ in range(n_iter):
        z = 1.5 * z - 0.5 * z ** 3
    return (z + 1) / 2


def cex(d, Y, i, j, asc, tau, n_iter, stats):
    """compare-exchange slots i<->j (vectorized over many pairs). asc: bool array per pair."""
    a, b = d[i], d[j]
    m = lt_mask(a, b, tau, n_iter)            # ~1 if a<b
    m = np.where(asc, m, 1 - m)               # keep-a-at-i weight
    stats["cmp"] += len(i)
    na = m * a + (1 - m) * b; nb = (1 - m) * a + m * b
    Ya, Yb = Y[i], Y[j]
    nYa = m[:, None] * Ya + (1 - m[:, None]) * Yb; nYb = (1 - m[:, None]) * Ya + m[:, None] * Yb
    d[i], d[j], Y[i], Y[j] = na, nb, nYa, nYb


def bitonic_sort_blocks(d, Y, K, tau, n_iter, stats):
    n = len(d); idx = np.arange(n)
    size = 2
    while size <= K:
        stride = size // 2
        while stride >= 1:
            stats["stages"] += 1
            partner = idx ^ stride
            sel = partner > idx
            i, j = idx[sel], partner[sel]
            blk = i // K
            asc = (((i & size) == 0) ^ (blk % 2 == 1)) if size < K else (blk % 2 == 0)
            if size < K:
                asc = ((i & size) == 0)
                asc = np.where(blk % 2 == 0, asc, ~asc)
            cex(d, Y, i, j, asc, tau, n_iter, stats)
            stride //= 2
        size *= 2


def bitonic_merge_block(d, Y, K, asc_per_block, tau, n_iter, stats):
    n = len(d); idx = np.arange(n)
    stride = K // 2
    while stride >= 1:
        stats["stages"] += 1
        partner = idx ^ stride
        sel = partner > idx
        i, j = idx[sel], partner[sel]
        asc = asc_per_block[i // K]
        cex(d, Y, i, j, asc, tau, n_iter, stats)
        stride //= 2


def simd_topk(d, Y, K, tau, n_iter):
    stats = {"stages": 0, "cmp": 0}
    d = d.copy(); Y = Y.copy()
    bitonic_sort_blocks(d, Y, K, tau, n_iter, stats)       # block b ascending if b even, else descending
    while len(d) > K:
        nb = len(d) // K
        A = d.reshape(nb, K); YA = Y.reshape(nb, K, C)
        # adjacent asc/desc blocks: elementwise min gives a bitonic sequence holding the K smallest
        a, b = A[0::2], A[1::2]; ya, yb = YA[0::2], YA[1::2]
        m = lt_mask(a, b, tau, n_iter); stats["stages"] += 1; stats["cmp"] += a.size
        d = (m * a + (1 - m) * b).reshape(-1)
        Y = (m[..., None] * ya + (1 - m[..., None]) * yb).reshape(-1, C)
        nb2 = len(d) // K
        asc = (np.arange(max(nb2, 1)) % 2 == 0) if nb2 > 1 else np.array([True])
        bitonic_merge_block(d, Y, K, asc, tau, n_iter, stats)
    return d, Y, stats


def run(M, K_out, n_iter, n_q=200):
    parts = np.array_split(np.arange(len(Xtr)), M)
    Xc, yc = Xtr[parts[0]], ytr[parts[0]]
    N = len(Xc); P = 1 << math.ceil(math.log2(max(N, K_out)))
    dist = np.array([(Xc ** 2).sum(1) - 2 * Xc @ q for q in Xte[:n_q]])
    tau = 2 * (dist.max() - dist.min())        # public bound on |a-b|
    DUMMY = dist.max() + 0.25 * tau            # larger than any valid distance, inside comparator range
    ok_set = ok_lab = ok_dist = 0
    for qi in range(n_q):
        d = np.full(P, DUMMY); d[:N] = dist[qi]
        Y = np.zeros((P, C)); Y[np.arange(N), yc] = 1
        od, oY, st = simd_topk(d, Y, K_out, tau, n_iter)
        order = np.argsort(od, kind="stable")[:k]
        true = np.argsort(dist[qi], kind="stable")[:k]
        got = sorted(int(np.argmax(oY[o])) for o in order)
        pure = all(oY[o].max() >= 0.95 for o in order)
        ok_set += pure and got == sorted(yc[true].tolist()) and np.allclose(np.sort(od[order]), np.sort(dist[qi][true]), atol=1e-6 * tau + 1e-3)
        ok_dist += np.allclose(np.sort(od)[:k], np.sort(dist[qi])[:k], atol=1e-3 * (dist.max()-dist.min()))
        ok_lab += int(np.argmax(oY[order].sum(0))) == int(np.argmax(np.bincount(yc[true], minlength=C)))
    return N, P, st, ok_set / n_q, ok_lab / n_q, ok_dist / n_q


print("SIMD Bitonic top-K_out as local filter (digits, k=5, 200 queries)\n")
print(f"{'N_i':>5} {'pad':>5} {'K_out':>5} {'cmp':>6} {'stages':>6} {'pairs':>7} {'topk_set':>8} {'topk_dist':>9} {'label':>6}")
for M in (1, 10):
    for K_out in (16, 64):
        for n_iter in (None, 6, 10, 14, 18):
            N, P, st, s1, s2, s3 = run(M, K_out, n_iter)
            if P <= K_out:
                continue
            cmp = "exact" if n_iter is None else f"f^{n_iter}"
            print(f"{N:>5} {P:>5} {K_out:>5} {cmp:>6} {st['stages']:>6} {st['cmp']:>7} {s1:>8.3f} {s3:>9.3f} {s2:>6.3f}")
