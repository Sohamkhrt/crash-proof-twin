#!/usr/bin/env bash
# One command (Linux / WSL): build game if needed, boot QNX ECU stack, start bridge. Open http://localhost:8080
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
export PATH="$HOME/node/bin:$PATH"
[ -f "$ROOT/game/dist/index.html" ] || (cd "$ROOT/game" && npm install --no-audit --no-fund && npm run build)
exec bash "$ROOT/scripts/apex_start.sh"
