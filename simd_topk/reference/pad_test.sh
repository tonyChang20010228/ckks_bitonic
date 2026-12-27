# 3 clouds x 8 = 24 of 32 coordinator slots: new (distinct) vs old (0.95) padding on the same cloud outputs. ring 2^11, NOT 128-bit.
cd "$(dirname "$0")/.."
P=~/ckks/bin/python; D=~/cpknn/pad_new; export OMP_NUM_THREADS=8 PYTHONPATH=$PWD PYTHONUNBUFFERED=1
A="run --clouds 3 --k 5 --queries 0 --clean --fill random --logring 11 --prec 11 --dir $D"
echo "### NEW padding, full flow"; $P multicloud_split.py $A --keep
echo "### OLD padding, coordinator only"; $P reference/multicloud_split_bak_1224.py $A --stage coord; echo "old exit $?"
echo ALLDONE
