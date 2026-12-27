#!/bin/bash
# 128-bit: rerun only the coordinator (--merge) on stored cloud outputs. ISOLET 2 clouds, then Letter 5 clouds.
# New dirs hold symlinks to the old keys / candidates / json; old results are not written to.
# usage: coord_merge_secure.sh prepare | queue (wait for idle, take the lock, then run) | run
cd "$(dirname "$0")/.." || exit 1
P=~/ckks/bin/python; B=~/cpknn
busy(){ ps -C python,python3 -o args= | grep -qE "multicloud|simd_topk|enc_dist"; }
prep(){ # old new clouds
  mkdir -p $2; for f in $1/*.pk $1/*.sk $1/*.rk $1/q0_cand*.ct $1/q0_cloud*.json $1/q0_query*.json; do [ -e "$f" ] && ln -sfn "$f" $2/; done
  cp $1/setting.json $2/; echo "$2: cand $(ls $2/q0_cand*.ct | wc -l) (want $((27*$3))) cloud json $(ls $2/q0_cloud*.json | wc -l)"; ls $2 | grep -E 'json|res'; cat $2/setting.json; echo; }
one(){ # name dir args...
  local log=out_v2_$1_coord.log mem=out_v2_$1_coord_mem.csv d=$2; shift 2
  if [ -e $d/q0_coord.json ]; then echo "$d already has a coordinator result, skip"; return 0; fi
  if busy; then echo "another experiment is running, stop"; exit 2; fi
  echo "time,pid,VmRSS_kB,VmSwap_kB,VmHWM_kB" > $mem
  ( while sleep 60; do for p in $(pgrep -f "python.*--stage coord.*|python.*$d.*--stage coord"); do
      awk -v t="$(date '+%F %T')" -v p=$p '/^VmRSS/{r=$2}/^VmSwap/{s=$2}/^VmHWM/{h=$2}END{if(r>1e6)print t","p","r","s","h}' /proc/$p/status 2>/dev/null >> $mem; done; done ) & local s=$!
  /usr/bin/time -v $P multicloud_split_data.py run "$@" --secure --prec 17 --k 5 --kout 8 --queries 0 --clean --fill random --merge --keep --dir $d > $log 2>&1; local r=$?
  kill $s; echo "$log exit $r"; grep -E '^RESULT|Elapsed' $log; return $r; }
case $1 in
 prepare) prep $B/splitd_isolet17 $B/v2_isolet17 2; prep $B/splitd_letter17 $B/v2_letter17_m5 5;;
 queue) n=0; while [ $n -lt 4 ]; do if busy; then n=0; else n=$((n+1)); fi; sleep 30; done; echo "idle, start $(date)"; exec flock $B/run128.lock bash "$0" run;;
 run) one isolet_secure_m2 $B/v2_isolet17 --data isolet --clouds 2 --query-per-cloud
      one letter_secure_m5 $B/v2_letter17_m5 --data letter --clouds 5;;
esac
