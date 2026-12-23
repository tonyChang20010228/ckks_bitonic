cd /mnt/c/Users/cwacwacat/Desktop/ckks/ckks_bitonic/simd_topk; export OMP_NUM_THREADS=2 OPENBLAS_NUM_THREADS=1; D=$HOME/cpknn/split_t11; L=out_split_resume11.log
R="nice -n 19 $HOME/ckks/bin/python multicloud_split.py --logring 11 run --queries 0 --k 5 --clean --fill random --dir $D"
$R --stage query > $L 2>&1; $R --stage cloud --party 0 >> $L 2>&1 & p=$!
until ls $D/ckpt_q0_c0.json >/dev/null 2>&1 && grep -q "layer 7/31" $L; do sleep 1; kill -0 $p 2>/dev/null || break; done
kill -9 $p; echo "killed after layer 7" >> $L; $R >> $L 2>&1; echo "exit $?" >> $L
