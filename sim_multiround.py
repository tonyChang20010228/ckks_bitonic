"""
Multi-round sample-pivot local filter (candidate fix, NOT the paper's Alg. 5), plaintext.

Round t (capacity schedule n_0=N_i -> K_1 -> ... -> K_T=K_out):
  1. s public PRF indices into the current container (may hit dummies).
  2. pivot p = r_t-th smallest of the sample   (small oblivious sort of s items)
  3. m_j = LE(d_j, p)                           (exact, or soft composite polynomial)
  4. idx = PrefixSum(m);  slot_r = sum_j Eq(idx_j, r) * m_j * (d_j, y_j) + (1 - sum_j Eq*m) * (Delta, 0)
Success: every true local top-k record ends in exactly one slot with weight ~1 and intact distance.

Soft comparator: z = (p - d)/tau clipped, g = f^n(z) with f(x) = 1.5x - 0.5x^3 (odd, sign-sharpening
composite as in Cheon et al.), mask = (g + 1)/2.  Eq(idx, r) idealized as 1[|idx - r| < 0.5]
(so soft errors come from fractional masks shifting prefix sums).
"""
import math
import numpy as np
from sklearn.datasets import load_digits

X, y = load_digits(return_X_y=True)
rng0 = np.random.default_rng(0)
perm = rng0.permutation(len(X)); te, tr = perm[:500], perm[500:]
Xtr, Xte = X[tr], X[te]
k = 5


def soft_le(d, p, tau, n_iter):
    if n_iter is None:
        return (d <= p).astype(float)
    z = np.clip((p - d) / tau, -1, 1)
    for _ in range(n_iter):
        z = 1.5 * z - 0.5 * z ** 3
    return (z + 1) / 2


def filter_rounds(d, caps, s, rs, tau, n_iter, seed, DELTA):
    """d: real distances. Returns (out_d, out_w, out_src) with out_w = weight of real record in slot."""
    rng = np.random.default_rng(seed)
    cur_d = d.copy(); cur_src = np.arange(len(d)); cur_w = np.ones(len(d))
    for K_t, r in zip(caps, rs):
        n = len(cur_d)
        samp = rng.choice(n, min(s, n), replace=False)
        p = np.sort(cur_d[samp])[r - 1]
        m = soft_le(cur_d, p, tau, n_iter) * (cur_d < DELTA / 2)   # dummies never kept (their d=Delta)
        idx = np.cumsum(m)
        new_d = np.full(K_t, DELTA); new_w = np.zeros(K_t); new_src = np.full(K_t, -1)
        slot = np.rint(idx).astype(int)
        sel = (np.abs(idx - slot) < 0.5) & (slot >= 1) & (slot <= K_t) & (m > 1e-3)
        # accumulate (weights may be fractional -> smeared slots)
        acc_w = np.zeros(K_t); acc_d = np.zeros(K_t)
        np.add.at(acc_w, slot[sel] - 1, m[sel] * cur_w[sel])
        np.add.at(acc_d, slot[sel] - 1, m[sel] * cur_d[sel])
        # track the dominant real source per slot
        for j in np.where(sel)[0]:
            r_ = slot[j] - 1
            if new_src[r_] == -1 or m[j] > 0.5:
                new_src[r_] = cur_src[j]
        filled = acc_w > 0
        new_d[filled] = acc_d[filled] + (1 - acc_w[filled]) * DELTA * 0  # distance as weighted sum
        new_w = acc_w
        cur_d, cur_w, cur_src = new_d, new_w, new_src
        cur_d[~filled] = DELTA
    return cur_d, cur_w, cur_src


def schedule(N, K_out, ratio):
    caps = []
    n = N
    while n > K_out * ratio:
        n = int(math.ceil(n / ratio)); caps.append(n)
    caps.append(K_out)
    return caps


def choose_r(n, s, K_t, k_eff):
    # rank target ~ midpoint of [k, K_t] in sample-quantile terms, conservative on the low side
    lo = k_eff / n * s; hi = K_t / n * s
    return max(1, int(round(math.sqrt(max(lo, 0.5) * hi))))


def run(Xc, K_out, ratio, s, n_iter, n_q=200, seeds=5):
    N = len(Xc)
    caps = schedule(N, K_out, ratio)
    sizes = [N] + caps[:-1]
    rs = [choose_r(n, s, K, k) for n, K in zip(sizes, caps)]
    dist_all = np.array([(Xc ** 2).sum(1) - 2 * Xc @ q for q in Xte[:n_q]])
    tau = 2 * np.abs(dist_all).max()           # public range bound (offline estimate)
    ok = tot = 0
    for qi in range(n_q):
        d = dist_all[qi]; DELTA = 1e9
        topk = set(np.argsort(d, kind="stable")[:k])
        for sd in range(seeds):
            od, ow, osrc = filter_rounds(d, caps, s, rs, tau, n_iter, qi * 100 + sd, DELTA)
            good = 0
            for j in topk:
                pos = np.where(osrc == j)[0]
                if len(pos) == 1 and abs(ow[pos[0]] - 1) < 0.05 and abs(od[pos[0]] - d[j]) < 0.05 * abs(d[j]) + 1:
                    good += 1
            ok += (good == k); tot += 1
    return caps, rs, ok / tot


print("digits, k=5; success = all local top-5 survive intact (200 queries x 5 seeds)\n")
print(f"{'N_i':>5} {'K_out':>5} {'ratio':>5} {'s':>3} {'cmp':>8} {'rounds/caps':>24} {'success':>8}")
for M in (1, 10):
    parts = np.array_split(np.arange(len(Xtr)), M)
    Xc = Xtr[parts[0]]
    for K_out in (16, 32):
        for ratio in (4, 8):
            for s in (32, 64):
                for n_iter in (None, 4, 8, 12):
                    caps, rs, succ = run(Xc, K_out, ratio, s, n_iter)
                    cmp = "exact" if n_iter is None else f"f^{n_iter}"
                    print(f"{len(Xc):>5} {K_out:>5} {ratio:>5} {s:>3} {cmp:>8} {str(caps):>24} {succ:>8.3f}")
