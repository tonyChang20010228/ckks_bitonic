#!/bin/bash
# Build exp/packed_filter.cpp (slot-packed local filter prototype) against the OpenFHE build in ~/cpknn/ckks_bitonic.
# Usage (WSL): bash build_packed.sh /mnt/c/Users/cwacwacat/Desktop/ckks/ckks_bitonic
set -e
REPO="$1"
R=~/cpknn/repro
OF=~/cpknn/ckks_bitonic
mkdir -p $R/exp
cp $REPO/exp/packed_filter.cpp $REPO/exp/packed_sort.h $REPO/exp/onehot_argmax.h $REPO/exp/sign_cmp.h $REPO/exp/sign_stages.h $R/exp/
cd $R
INC="-I$OF/openfhe-source/src/core/include -I$OF/build/openfhe-build/src/core -I$OF/openfhe-source/src/pke/include -I$OF/build/openfhe-build/src/pke -I$OF/openfhe-source/src/binfhe/include -I$OF/build/openfhe-build/src/binfhe -I$OF/openfhe-source/third-party/cereal/include"
LIBS="-Wl,-rpath,$OF/build/lib $OF/build/lib/libOPENFHEpke.so.1.4.2 $OF/build/lib/libOPENFHEbinfhe.so.1.4.2 $OF/build/lib/libOPENFHEcore.so.1.4.2 -fopenmp -ldl"
g++ -O3 -DNDEBUG -std=gnu++17 -fopenmp $INC exp/packed_filter.cpp -o packed_filter $LIBS 2>&1 | grep -E "error|Error" | head -30 || true
ls -la packed_filter
