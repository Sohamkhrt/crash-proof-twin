#!/usr/bin/env bash
# Milestone 2 acceptance: /dev/vehicle resource manager.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/common.sh"

qssh 'slay -f supervisor sensor_ecu brake_ecu steering_ecu powertrain_ecu 2>/dev/null; rm -f /tmp/vehicle.log; sleep 1
      cd /data/vehicle && (nohup ./supervisor -synthetic >/tmp/sup.out 2>&1 </dev/null &) ; sleep 5'
echo "=== cat /dev/vehicle/status ==="
qssh 'cat /dev/vehicle/status'
echo "=== cat /dev/vehicle/mode ==="
qssh 'cat /dev/vehicle/mode'
echo "=== echo limp > /dev/vehicle/mode ==="
qssh 'echo limp > /dev/vehicle/mode; sleep 1; cat /dev/vehicle/mode'
echo "=== echo normal > /dev/vehicle/mode (expect RECOVERING then NORMAL) ==="
qssh 'echo normal > /dev/vehicle/mode; cat /dev/vehicle/mode; sleep 1; cat /dev/vehicle/mode'
echo "=== bad command (expect error) ==="
qssh 'echo bogus > /dev/vehicle/mode' || echo "rejected, rc=$?"
echo "=== status after kill ==="
qssh 'slay -f brake_ecu; sleep 3; cat /dev/vehicle/status' || true
