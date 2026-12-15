#!/usr/bin/env bash
# One-shot (inside WSL): boot QNX VM if needed -> build ECUs with qcc -> deploy + start them on QNX -> run the bridge.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
export PATH="$HOME/node/bin:/usr/local/bin:/usr/bin:/bin"
bash "$ROOT/scripts/apex_build.sh" >/dev/null
bash "$ROOT/scripts/apex_stack.sh" | tail -8
echo
echo "  dashboard + game :  http://localhost:8080"
echo "  (Ctrl+C stops the bridge; the ECUs keep running in the QNX VM)"
cd "$ROOT/bridge" && exec node server.mjs
