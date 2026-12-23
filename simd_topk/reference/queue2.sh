# 128-bit two-cloud run, query 0: starts right after queue1.sh, only if every ring 2^13 check passed
cd /mnt/c/Users/cwacwacat/Desktop/ckks/ckks_bitonic/simd_topk
while pgrep -f "[q]ueue1.sh" >/dev/null; do sleep 10; done
ok=$(cat out_split13_q0.log out_split13_ties*.log | grep -a "^RESULT" | grep -c "'cloud_ok': True.*'sort_ok': True.*'vote_ok': True"); all=$(cat out_split13_q0.log out_split13_ties*.log | grep -ac "^RESULT")
echo "ring 2^13 checks: $ok of $all correct, 92 expected"; [ "$ok" = 92 ] && [ "$all" = 92 ] || { echo "NOT STARTED"; exit 1; }
pgrep -f "[m]ulticloud.*py run|[e]nc_dist.py|[s]imd_topk.py run" && { echo "machine busy, NOT STARTED"; exit 1; }
echo "start $(date)"; export OPENBLAS_NUM_THREADS=1
~/ckks/bin/python multicloud_split.py run --secure --prec 17 --clouds 2 --k 5 --kout 8 --queries 0 --clean --fill random --dir $HOME/cpknn/split_t17 > out_split_secure_q0.log 2>&1
echo "exit $? $(date)"
