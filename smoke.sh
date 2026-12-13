#!/bin/bash
set -euo pipefail
cpu=$(awk '/Cpus_allowed_list/{print $2}' /proc/self/status | cut -d, -f1 | cut -d- -f1)
taskset -c "$cpu" "$1" 8 10 31 | awk -F, '
  NF!=6 || $1!=31 || $2!=8 || $4!=counts[$3]++ || $5!=1024 || $6<=0 {exit 1}
  END {if(NR!=50 && NR!=60) exit 1}'
