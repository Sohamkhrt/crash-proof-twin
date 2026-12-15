#!/usr/bin/env bash
# Deploy the ECU stack to the QNX VM and start it: canbus, vehicle interface, supervisor (spawns the 4 ECUs).
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/common.sh"
if ! qssh true 2>/dev/null; then "$ROOT/scripts/vm_start.sh"; for _ in $(seq 1 60); do qssh true 2>/dev/null && break; sleep 2; done; fi
qssh 'slay -f supervisor sensor_ecu brake_ecu steering_ecu powertrain_ecu hog canbus vif engine_ecu abs_ecu tc_ecu gateway_ecu 2>/dev/null; sleep 1; rm -rf /data/apex; mkdir -p /data/apex; rm -f /tmp/ecu_timing.csv'
qscp "$ROOT"/ecu/build/* root@localhost:/data/apex/
qssh 'chmod +x /data/apex/*; cd /data/apex; (nohup ./canbus >/tmp/canbus.log 2>&1 </dev/null &); sleep 1; (nohup ./vif >/tmp/vif.log 2>&1 </dev/null &); (nohup ./supervisor >/tmp/supervisor.log 2>&1 </dev/null &); sleep 2; ls /proc/boot >/dev/null 2>&1; cat /tmp/canbus.log /tmp/vif.log /tmp/supervisor.log'
