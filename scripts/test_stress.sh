#!/usr/bin/env bash
# A/B stress test with the live host sensor stream.
#   A: hog at 10 (normal app)       -> expect no misses, NORMAL
#   B: hog at 61 (above brake_ecu)  -> brake/sensor starved; supervisor (62) should notice
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/common.sh"
VENV="${TWIN_VENV:-$HOME/twin-venv}"
show() { qssh 'cat /dev/vehicle/status | grep -E "^mode|^last_|_ecu "; grep -E "MISS|SAFE|LIMP|silent|HEARTBEAT|stale" /tmp/vehicle.log | tail -6'; }

qssh 'slay -f hog 2>/dev/null' || true
(SDL_VIDEODRIVER=dummy "$VENV/bin/python" "$ROOT/host/twin.py" --selftest 70 >/tmp/self.out 2>&1 &)
sleep 6
echo "=== baseline ==="; show
echo "=== A: hog @10 for 8 s ==="
"$ROOT/scripts/stress.sh" 10 8; sleep 5; show
sleep 6
echo "=== B: hog @61 (above brake) for 8 s ==="
"$ROOT/scripts/stress.sh" 61 8; sleep 14; show
