#!/usr/bin/env bash
# Milestone 1 acceptance: supervisor + ECUs (synthetic input), kill brake_ecu,
# expect detect -> LIMP -> respawn -> NORMAL with a recovery time.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/common.sh"

qssh 'slay -f supervisor sensor_ecu brake_ecu steering_ecu powertrain_ecu 2>/dev/null; rm -f /tmp/vehicle.log; sleep 1
      cd /data/vehicle && (nohup ./supervisor -synthetic >/tmp/sup.out 2>&1 </dev/null &) ; sleep 6'
echo "=== pidin (priorities; f = SCHED_FIFO) ==="
qssh 'pidin -F "%a %b %N %p %J" | grep -E "ecu|supervisor"' || true
echo "=== log before kill ==="
qssh 'tail -12 /tmp/vehicle.log'
OLD=$(qssh 'pidin -p brake_ecu -F "%a" 2>/dev/null | tail -1' || true)
echo "=== slay brake_ecu ==="
qssh 'slay -f brake_ecu' || true   # slay exits 1 here although the signal was delivered
sleep 5
echo "=== log after kill ==="
qssh 'grep -E "DETECT|SAFE STATE|MODE|RESPAWN|UP |RECOVERY|brake_ecu" /tmp/vehicle.log | tail -16'
echo "=== pidin after recovery ==="
qssh 'pidin -F "%a %b %N %p %J" | grep -E "brake_ecu"' || true
