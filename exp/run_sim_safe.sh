#!/usr/bin/env bash
# Plaintext filter simulation on all three datasets. Run inside WSL:
#   bash exp/run_sim_safe.sh [n_queries]
# Data is downloaded once into ~/cpknn/datasets (MNIST from openml.org, Covertype via scikit-learn).
set -euo pipefail
REPO="$(cd "$(dirname "$0")/.." && pwd)"
DATA="$HOME/cpknn/datasets"
mkdir -p "$DATA" "$REPO/results"
for ds in digits mnist covtype; do
    python3 -P "$REPO/exp/sim_safe_filter.py" "$ds" "$DATA" "$REPO/results" "${1:-100}"
done
