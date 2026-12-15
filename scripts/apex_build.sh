#!/usr/bin/env bash
# Build the ECU stack with qcc for QNX SDP 8.0 x86_64 and install the Node deps (bridge + game).
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SDP="${QNX_SDP:-$HOME/qnx800}"
export PATH="$HOME/node/bin:/usr/local/bin:/usr/bin:/bin"
# shellcheck disable=SC1091
source "$SDP/qnxsdp-env.sh" >/dev/null
make -C "$ROOT/ecu"
[ -d "$ROOT/bridge/node_modules" ] || (cd "$ROOT/bridge" && npm install --no-audit --no-fund)
[ -d "$ROOT/game/node_modules" ] || (cd "$ROOT/game" && npm install --no-audit --no-fund)
