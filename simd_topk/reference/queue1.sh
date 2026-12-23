# ring 2^13 jobs (NOT 128-bit): waits until nothing else has used the machine for 5 minutes
cd /mnt/c/Users/cwacwacat/Desktop/ckks/ckks_bitonic/simd_topk; PY=~/ckks/bin/python; D=$HOME/cpknn/split_t13; idle=0
while [ $idle -lt 20 ]; do
 if pgrep -f "[e]nc_dist.py|[m]ulticloud.*py run|[s]imd_topk.py run|[l]etter.*sh|scratchpad/[t]3.sh|scratchpad/[t]est1.sh" >/dev/null; then idle=0; else idle=$((idle+1)); fi; sleep 15; done
echo "start $(date)"; export OPENBLAS_NUM_THREADS=1
$PY multicloud_split.py run --queries 0 --k 5 --clean --fill random --dir $D > out_split13_q0.log 2>&1; echo "q0 exit $?"
export OMP_NUM_THREADS=5                                  # three queries at a time: correctness only, times not comparable
i=0; for qs in "186 389 338 124 240" "249 41 243 478" "91 93 303 162"; do i=$((i+1))
 $PY multicloud_split.py run --queries $qs --k 2 3 4 5 6 7 8 --clean --fill random --dir $D > out_split13_ties$i.log 2>&1 & done; wait
echo "ties done $(date)"; unset OMP_NUM_THREADS
$PY count_qs.py --queries 1 --kout 128 --maxb 0 > out_qs13_k128_noscatter.log 2>&1; echo "qs noscatter exit $?"
$PY count_qs.py --queries 3 --kout 128 > out_qs13_k128.log 2>&1; echo "qs exit $?"
$PY count_qs.py --queries 1 --kout 8 > out_qs13_k8.log 2>&1; echo "qs k8 exit $?"
echo "end $(date)"
