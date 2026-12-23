cd /mnt/c/Users/cwacwacat/Desktop/ckks/ckks_bitonic/simd_topk; export OPENBLAS_NUM_THREADS=1; D=$HOME/cpknn/split_t13; L=out_split13_q0_native.log; rm -f $D/q0_*
R="$HOME/ckks/bin/python multicloud_split.py run --queries 0 --k 5 --clean --fill random --dir $D"
$R --stage query > $L 2>&1; $R --stage cloud --party 0 >> $L 2>&1 & p=$!
until grep -q "layer 7/31" $L; do sleep 1; kill -0 $p 2>/dev/null || break; done
kill -9 $p; echo "killed after layer 7" >> $L; $R >> $L 2>&1; echo "exit $?" >> $L
kill -CONT $(pgrep -f "[q]ueue1.sh"); echo "queue1 continued $(date)"
