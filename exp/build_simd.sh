#!/bin/bash
# Build the main program and exp/simd_e2e.cpp against an installed OpenFHE (tested with 1.4.2), without rebuilding OpenFHE.
# Usage (WSL): bash exp/build_simd.sh OPENFHE_PREFIX BUILD_DIR
#   e.g. bash exp/build_simd.sh ~/cpknn/openfhe-install ~/cpknn/simd-cpp
set -e
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
P="$1"; B="$2"
[ -d "$P/include/openfhe" ] && [ -n "$B" ] || { echo "usage: $0 OPENFHE_PREFIX BUILD_DIR"; exit 1; }
mkdir -p "$B"
I="$P/include/openfhe"
FLAGS="-O3 -DNDEBUG -std=gnu++17 -fopenmp -Wall -Wno-parentheses -Wno-unknown-pragmas -DMATHBACKEND=4 -I$I -I$I/core -I$I/pke -I$I/binfhe -I$I/third-party/include"
LIBS="-L$P/lib -Wl,--disable-new-dtags,-rpath,$P/lib -lOPENFHEpke -lOPENFHEbinfhe -lOPENFHEcore -fopenmp"
for f in CloudEntities KeyManager Querist main; do echo "compile $f"; g++ $FLAGS -c "$REPO/src/$f.cpp" -o "$B/$f.o"; done
echo "compile simd_e2e"; g++ $FLAGS -c "$REPO/exp/simd_e2e.cpp" -o "$B/simd_e2e.o"
CORE="$B/CloudEntities.o $B/KeyManager.o $B/Querist.o"
g++ "$B/main.o" $CORE -o "$B/cp_knn_exec" $LIBS
g++ "$B/simd_e2e.o" $CORE -o "$B/simd_e2e" $LIBS
ls -la "$B/cp_knn_exec" "$B/simd_e2e"
