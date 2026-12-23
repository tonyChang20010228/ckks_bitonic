#!/bin/bash
# wait until no other experiment (python process) has run for 60 s, then 128-bit queries 5-9
set -o pipefail
cd /mnt/c/Users/cwacwacat/Desktop/ckks/ckks_bitonic/simd_topk
LOG=out_encdist_fill_secure_q5-9.log
busy(){ ps -C python,python3 -o args= | grep -E 'simd_topk|enc_dist|multicloud|cloud_data|ct_size|count_|compare_' ; }
idle=0
while [ $idle -lt 6 ]; do if busy >/dev/null; then idle=0; else idle=$((idle+1)); fi; sleep 10; done
[ -e $LOG ] && { echo LOG EXISTS; exit 4; }
echo START $(date)
~/ckks/bin/python -u enc_dist.py run --secure --prec 17 --queries 5 6 7 8 9 --kout 8 --clean --onehot --fill random 2>&1 | tee $LOG
