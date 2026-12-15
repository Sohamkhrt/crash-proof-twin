#!/usr/bin/env bash
# Is the host UI running, and can WSLg show it?
pgrep -af "twin.py" | cut -c1-120 || echo "twin.py: not running"
echo "DISPLAY=${DISPLAY:-unset} WAYLAND_DISPLAY=${WAYLAND_DISPLAY:-unset}"
ls /mnt/wslg 2>&1 | head -3
