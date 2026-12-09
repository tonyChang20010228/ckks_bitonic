"""CSV for e2e_packed: optdigits.tra (database, file order) followed by the first N_Q sklearn digits (queries).
Also prints the exact plaintext k-NN answer of each query, with the tie rules of e2e_packed.
Usage: python3 -E -P make_uci_e2e_csv.py <optdigits.tra> <out.csv>
"""
import sys
import numpy as np
from sklearn.datasets import load_digits

N_Q, K = 12, 5

train = np.loadtxt(sys.argv[1], delimiter=",", dtype=np.int64)
assert train.shape == (3823, 65), train.shape
test = load_digits()
X = np.vstack([train[:, :64], test.data[:N_Q].astype(np.int64)]) / 16.0
lab = np.concatenate([train[:, 64], test.target[:N_Q]])
assert X.min() >= 0.0 and X.max() <= 1.0
with open(sys.argv[2], "w") as f:
    for yi, xi in zip(lab, X):
        f.write(str(int(yi)) + "," + ",".join(f"{v:.6f}" for v in xi) + "\n")

back = np.loadtxt(sys.argv[2], delimiter=",")
assert back.shape == (3823 + N_Q, 65) and np.array_equal(back[:, 1:], X) and np.array_equal(back[:, 0], lab)
print(f"rows={back.shape[0]} columns={back.shape[1]} range=[{X.min()},{X.max()}]")

db, dlab = X[:3823], lab[:3823]
for r in range(3823, 3823 + N_Q):
    d = ((db - X[r]) ** 2).sum(1) / 64.0
    order = np.argsort(d, kind="stable")
    votes = np.bincount(dlab[order[:K]], minlength=10)
    print(f"expected,query_row,{r},exact_knn,{votes.argmax()},true_label,{lab[r]},"
          f"votes={'/'.join(map(str, votes))},gap_k_to_k+1={d[order[K]] - d[order[K - 1]]:.6f}")
