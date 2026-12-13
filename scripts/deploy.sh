#!/usr/bin/env bash
# Copy the built binaries to /data/vehicle in the running QNX VM.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/common.sh"
qssh 'slay -f supervisor sensor_ecu brake_ecu steering_ecu powertrain_ecu hog 2>/dev/null; mkdir -p /data/vehicle; rm -f /data/vehicle/*'
qscp "$ROOT"/qnx/build/* root@localhost:/data/vehicle/
qssh 'chmod +x /data/vehicle/*; ls -l /data/vehicle'
