#!/usr/bin/env bash
# Stress demo: CPU hogs on every core.
#   stress.sh            hogs at priority 10 (ordinary app)  -> brake_ecu keeps its deadline
#   stress.sh 70 [secs]  hogs ABOVE brake_ecu (60)           -> deadline misses appear
# Hogs terminate themselves after [secs] (default 15); above priority 60 they also
# starve sshd, so the VM looks frozen until they exit.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/common.sh"
PRIO="${1:-10}"; SECS="${2:-15}"
qssh "cd /system/opt/vehicle 2>/dev/null || cd /data/vehicle; (nohup ./hog -p $PRIO -d $SECS >/tmp/hog.out 2>&1 </dev/null &) ; sleep 1; cat /tmp/hog.out" || true
echo "hog running at SCHED_RR $PRIO for ${SECS}s ..."
