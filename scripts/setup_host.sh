#!/usr/bin/env bash
# Create the host-side Python venv with pygame. No sudo needed: Ubuntu's python3
# often lacks ensurepip, so bootstrap pip with get-pip.py when required.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
VENV="${TWIN_VENV:-$HOME/twin-venv}"
if [ ! -x "$VENV/bin/python" ]; then
  python3 -m venv "$VENV" 2>/dev/null || python3 -m venv --without-pip "$VENV"
fi
if ! "$VENV/bin/python" -m pip --version >/dev/null 2>&1; then
  curl -sSL https://bootstrap.pypa.io/get-pip.py -o /tmp/get-pip.py
  "$VENV/bin/python" /tmp/get-pip.py -q
fi
"$VENV/bin/python" -m pip install -q -r "$ROOT/host/requirements.txt"
SDL_VIDEODRIVER=dummy "$VENV/bin/python" -c "import pygame; print('pygame', pygame.version.ver, 'ready in', '$VENV')"
