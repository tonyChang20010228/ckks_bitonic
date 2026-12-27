# 8 clouds x 8 = 64 of 64 coordinator slots: labels leave the sort with too few levels for the two vote masks. ring 2^11, NOT 128-bit.
cd "$(dirname "$0")/.."
P=~/ckks/bin/python; D=~/cpknn/vote8_mine; export OMP_NUM_THREADS=8 PYTHONPATH=$PWD PYTHONUNBUFFERED=1
A="run --clouds 8 --k 5 --queries 0 --clean --fill random --logring 11 --prec 18"
echo "### multicloud_split.py NEW vote, full flow"; $P multicloud_split.py $A --dir $D --keep; echo "split new exit $?"
echo "### multicloud_split.py OLD vote, coordinator only"; $P reference/multicloud_split_bak_1225.py $A --dir $D --stage coord; echo "split old exit $?"
echo "### multicloud.py NEW vote, full flow"; $P multicloud.py $A --check; echo "multicloud new exit $?"
echo ALLDONE
