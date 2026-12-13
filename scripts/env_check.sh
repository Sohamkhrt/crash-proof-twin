#!/usr/bin/env bash
# Prints which build/run prerequisites are present (no changes made).
source ~/qnx800/qnxsdp-env.sh >/dev/null 2>&1
for t in make qcc git python3 ssh scp curl; do printf '%-8s %s\n' "$t" "$(command -v $t || echo MISSING)"; done
python3 -c "import pygame; print('pygame', pygame.__version__)" 2>&1 | tail -1
python3 -m venv --help >/dev/null 2>&1 && echo "venv: ok" || echo "venv: MISSING"
python3 -m pip --version 2>&1 | head -1
git config --global user.name || echo "git global user: (none)"
pgrep -a qemu | cut -c1-80
