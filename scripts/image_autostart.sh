#!/usr/bin/env bash
# Bake the twin into the QNX image so it boots with the OS (mkqnximage .custom snippets):
#   system_files.custom -> binaries land in /system/opt/vehicle (system partition mounts at /system)
#   post_start.custom   -> supervisor is launched at the end of boot
# Re-run after every ./build.sh, then reboot the VM with scripts/vm_start.sh.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
IMG="${QNX_IMAGE_DIR:-$HOME/qnximage}"
# shellcheck disable=SC1091
source ~/qnx800/qnxsdp-env.sh >/dev/null
"$ROOT/scripts/build.sh" >/dev/null

# mkqnximage parses the snippets itself; keep our block between markers so the
# files stay idempotent if the user added their own lines.
SN="$IMG/local/snippets"
put() {  # put <file> <content>
  local f="$SN/$1" begin="# >>> crash-proof-twin" end="# <<< crash-proof-twin"
  touch "$f"
  sed -i "/^$begin/,/^$end/d" "$f"
  printf '%s\n%s\n%s\n' "$begin" "$2" "$end" >> "$f"
}

FILES=""
for b in supervisor sensor_ecu brake_ecu steering_ecu powertrain_ecu hog; do
  FILES+="[uid=0 gid=0 perms=755] /opt/vehicle/$b=$ROOT/qnx/build/$b"$'\n'
done
put system_files.custom "${FILES%$'\n'}"
put post_start.custom   $'echo "Starting crash-proof vehicle twin"\n/system/opt/vehicle/supervisor &'

cd "$IMG"
mkqnximage --type=qemu --arch=x86_64 --noprompt --ssh-ident="$HOME/.ssh/id_ed25519.pub" --build 2>&1 | tail -4
