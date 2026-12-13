#!/usr/bin/env bash
# Build all QNX binaries with qcc for QNX SDP 8.0 x86_64.
set -euo pipefail
SDP="${QNX_SDP:-$HOME/qnx800}"
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
# shellcheck disable=SC1091
source "$SDP/qnxsdp-env.sh" >/dev/null
make -C "$ROOT/qnx" "$@"
ls -l "$ROOT"/qnx/build
