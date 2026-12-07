#!/bin/bash
# Build the Chapter-7 reproduction harness against git-HEAD sources (isolated copy in ~/cpknn/repro).
# Usage (from WSL): bash repro_build.sh <windows-repo-mounted-path> <head-src-mounted-path>
set -e
REPO="$1"        # e.g. /mnt/c/Users/cwacwacat/Desktop/ckks/ckks_bitonic
HEADSRC="$2"     # directory holding `git show HEAD:` extracts (src/, include/)
R=~/cpknn/repro
OF=~/cpknn/ckks_bitonic
mkdir -p $R/src $R/include $R/exp $R/out
cp $HEADSRC/src/CloudEntities.cpp $HEADSRC/src/KeyManager.cpp $HEADSRC/src/Querist.cpp $R/src/
cp $HEADSRC/include/*.h $R/include/
cp $REPO/exp/repro_ch7.cpp $REPO/exp/onehot_argmax.h $REPO/exp/sign_stages.h $R/exp/
cd $R
INC="-I$OF/openfhe-source/src/core/include -I$OF/build/openfhe-build/src/core -I$OF/openfhe-source/src/pke/include -I$OF/build/openfhe-build/src/pke -I$OF/openfhe-source/src/binfhe/include -I$OF/build/openfhe-build/src/binfhe -I$OF/openfhe-source/third-party/cereal/include"
LIBS="-Wl,-rpath,$OF/build/lib $OF/build/lib/libOPENFHEpke.so.1.4.2 $OF/build/lib/libOPENFHEbinfhe.so.1.4.2 $OF/build/lib/libOPENFHEcore.so.1.4.2 -fopenmp -ldl"
g++ -O3 -DNDEBUG -std=gnu++17 -fopenmp $INC exp/repro_ch7.cpp src/CloudEntities.cpp src/KeyManager.cpp src/Querist.cpp -o repro_ch7 $LIBS 2>&1 | grep -E "error|Error" | head -30 || true
ls -la repro_ch7
