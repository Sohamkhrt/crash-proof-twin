#!/usr/bin/env bash
set -e
D="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
bash "$D/apex_build.sh" >/dev/null
bash "$D/apex_stack.sh" | tail -3
