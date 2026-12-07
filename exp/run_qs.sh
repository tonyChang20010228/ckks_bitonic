#!/bin/bash
# usage: run_qs.sh <outfile-name> <qs_filter args...>
cd ~/cpknn/repro
OUT=$1; shift
/usr/bin/time -v ./qs_filter --data digits.csv "$@" > out/$OUT.txt 2> out/$OUT.err
grep -E "Elapsed|Maximum resident" out/$OUT.err >> out/$OUT.txt
cp out/$OUT.txt /mnt/c/Users/cwacwacat/Desktop/ckks/ckks_bitonic/results/$OUT.txt
