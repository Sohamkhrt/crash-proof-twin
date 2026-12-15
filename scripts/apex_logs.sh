#!/usr/bin/env bash
# Show the QNX-side logs: supervisor events and the latest per-ECU timing records. Usage: apex_logs.sh [lines]
source "$(dirname "${BASH_SOURCE[0]}")/common.sh"
N="${1:-15}"
qssh "echo '--- supervisor'; tail -$N /tmp/supervisor.log; echo '--- timing csv (t,ecu,period,avg_jit,max_jit,max_lat,max_exec,misses)'; tail -8 /tmp/ecu_timing.csv; echo '--- /data/apex'; ls /data/apex"
