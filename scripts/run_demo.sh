#!/usr/bin/env bash
# One-shot demo: boot VM (if needed) -> build -> deploy -> start the twin in QNX -> host UI.
#   run_demo.sh            full demo with the pygame window (needs WSLg / an X display)
#   run_demo.sh --selftest N   headless link check for N seconds
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/common.sh"
VENV="${TWIN_VENV:-$HOME/twin-venv}"

if ! qssh true 2>/dev/null; then "$ROOT/scripts/vm_start.sh"; fi
"$ROOT/scripts/build.sh" >/dev/null
"$ROOT/scripts/deploy.sh" >/dev/null
qssh 'rm -f /tmp/vehicle.log; cd /data/vehicle && (nohup ./supervisor >/tmp/sup.out 2>&1 </dev/null &); sleep 3; cat /dev/vehicle/mode'
exec "$VENV/bin/python" "$ROOT/host/twin.py" "$@"
