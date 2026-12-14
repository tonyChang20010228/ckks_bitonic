import numpy as np
from oblivious_quickselect import oblivious_qs_filter
rng = np.random.default_rng(1)
bad = 0
for trial in range(3000):
    N = int(rng.integers(1, 300)); K = int(rng.integers(1, 80)); T = int(rng.integers(0, 12))
    d = rng.permutation(N).astype(float) + 1            # distinct grid distances
    Y = np.eye(10)[rng.integers(0, 10, N)]
    od, oy, info = oblivious_qs_filter(d, Y, K, T, rng.random(T), D_max=1e6)
    real = od[od < 1e6]
    # 1) exactly min(N,K) real items, label rows of empty slots are 0
    assert len(real) == min(N, K) and info["nkeep"] == min(N, K)
    assert np.all(oy[od >= 1e6] == 0)
    # 2) every accepted item is among the K smallest; A <= K <= B (when N>=K)
    if N >= K: assert info["nA"] <= K <= info["nB"]
    # 3) everything with rank <= nA is kept
    nA = int(info["nA"]); assert set(np.sort(d)[:nA]) <= set(real)
print("invariants OK over 3000 random cases")

# 性質 4（T = N 時確定正確）與 ρ 規則的不變量
rng = np.random.default_rng(3)
for trial in range(1500):
    N = int(rng.integers(1, 200)); K = int(rng.integers(1, 60))
    d = rng.permutation(N).astype(float) + 1
    Y = np.eye(10)[rng.integers(0, 10, N)]
    # 4) T = N rounds -> output is exactly the min(N, K) smallest
    od, _, _ = oblivious_qs_filter(d, Y, K, N, rng.random(N), D_max=1e6)
    assert sorted(od[od < 1e6]) == sorted(np.sort(d)[:min(N, K)])
    # same invariants as above under the random-position (rho) pivot rule
    T = int(rng.integers(0, 12))
    od, oy, info = oblivious_qs_filter(d, Y, K, T, rng.random(T), D_max=1e6, pivot_rule="rho")
    real = od[od < 1e6]
    assert len(real) == min(N, K) and info["nkeep"] == min(N, K)
    assert np.all(oy[od >= 1e6] == 0)
    if N >= K: assert info["nA"] <= K <= info["nB"]
    assert set(np.sort(d)[:int(info["nA"])]) <= set(real)
print("T=N exactness and rho-rule invariants OK over 1500 random cases")

# 順序很差時「取第一個」規則退化成 N 輪（遞減排列、K=1）：T=N-1 未收斂，T=N 收斂
N = 100; d = np.arange(N, 0, -1).astype(float); Y = np.eye(10)[np.zeros(N, int)]
_, _, info = oblivious_qs_filter(d, Y, 1, N - 1, None, 1e6)
assert info["nA"] == 0 and info["nB"] == 1
_, _, info = oblivious_qs_filter(d, Y, 1, N, None, 1e6)
assert info["nA"] == 1 and info["nB"] == 1
print("adversarial order: needs exactly N rounds (as expected)")

# 使用者的例子：N=10, K_out=6
d = np.array([9,3,10,6,1,8,7,2,4,5], float); Y = np.eye(10)[np.zeros(10, int)]
for T in [1,2,3,5]:
    od, _, info = oblivious_qs_filter(d, Y, 6, T, np.random.default_rng(7).random(T), 1e6)
    print(f"T={T}: |A|={int(info['nA'])} |B|={int(info['nB'])} out={[int(x) if x<1e6 else 'Dmax' for x in od]}")
