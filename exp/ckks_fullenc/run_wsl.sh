#!/bin/bash
# Run inside WSL from this folder:  bash run_wsl.sh probe | quick | secure
set -e
cd "$(dirname "$0")"
python3 -c "import openfhe, sklearn" 2>/dev/null || pip install --user openfhe scikit-learn numpy
mkdir -p out
case "$1" in
  probe)  /usr/bin/time -v python3 probe_secure.py 2>&1 | tee out/probe.txt ;;
  quick)  # NOT secure, ring 2^13: reproduces the cloud run (about 1 h per query on 2 cores)
          python3 ckks_fullenc.py --queries ${2:-6} --kout 128 2>&1 | tee out/fullenc_2p13.txt ;;
  secure) # 128-bit: ring 2^17, 32768 slots (25 copies of idx per ciphertext -> 6 scatter batches for K_out=128)
          /usr/bin/time -v python3 ckks_fullenc.py --secure --logring 17 --logslots 15 --queries ${2:-3} --kout 128 \
            2>&1 | tee out/fullenc_secure.txt ;;
  *) echo "usage: bash run_wsl.sh probe | quick [nq] | secure [nq]"; exit 1 ;;
esac
