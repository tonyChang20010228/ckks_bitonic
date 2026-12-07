#!/bin/bash
cd ~/cpknn/repro
N=${1:-64}; Q=${2:-2}; KC=${3:-16}
/usr/bin/time -v ./packed_filter --data digits.csv --n $N --queries $Q --kcap $KC --k 5 --ring 32768 --after 26 --design cmp --threads 16 2>&1 | grep -E "###|setup|query|summary|Elapsed|Maximum resident|rror|what"
