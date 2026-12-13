#!/usr/bin/env bash
# Investigation helper: how does mkqnximage take custom files/startup snippets?
M=~/qnx800/host/common/mkqnximage
grep -rn "local/snippets\|snippets" "$M/functions" ~/qnx800/host/common/bin/mkqnximage 2>/dev/null | head -12
echo "--- data_files.builtin"; sed -n 1,25p "$M/snippets/data_files.builtin"
echo "--- post_start"; cat "$M/qemu/snippets/post_start.~50.type_qemu" | head -15
echo "--- file-expansion docs"; mkqnximage --help 2>&1 | grep -i -B2 -A6 "snippet\|local" | head -40
