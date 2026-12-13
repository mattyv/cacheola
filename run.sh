#!/bin/bash
set -euo pipefail
cpu=${CPU:-$(awk '/Cpus_allowed_list/{print $2}' /proc/self/status|cut -d, -f1|cut -d- -f1)}
out=$1
mkdir "$out"
build=${2:-build}
test -x "$build/baseline"
{
 date -u
 uname -sr
 cmake --version
 grep -E "CMAKE_(BUILD_TYPE|CXX_COMPILER|CXX_FLAGS)|CACHEOLA_" "$build/CMakeCache.txt"
 echo "cpu=$cpu"
 lscpu
 grep . /sys/devices/system/cpu/cpu"$cpu"/cache/index*/{level,type,size,coherency_line_size,ways_of_associativity,number_of_sets,shared_cpu_list}
 sha256sum baseline.cpp run.sh sources.lock "$build/baseline"
} > "$out/environment.txt"
echo seed,blocks,layout,sample,loads,ns > "$out/raw.csv"
for seed in 31 47 59 73 89; do
 for blocks in 8 12 16 24; do
   taskset -c "$cpu" "$build/baseline" "$blocks" "${SAMPLES:-2000}" "$seed" >> "$out/raw.csv" 2>> "$out/environment.txt"
 done
done
python3 summary.py "$out/raw.csv" > "$out/summary.csv"
