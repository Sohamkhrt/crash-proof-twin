#!/usr/bin/env bash
# (Re)start the QNX x86_64 QEMU VM in the background.
#  host -> guest: UDP localhost:5005 (sensor data), TCP localhost:2222 (ssh)
#  guest -> host: UDP 10.0.2.2:5006 (vehicle state; the slirp gateway address)
# Uses KVM automatically when /dev/kvm is accessible, else software emulation (slow).
set -euo pipefail
IMG="${QNX_IMAGE_DIR:-$HOME/qnximage}"
pkill -x qemu-system-x86 2>/dev/null || pkill -f 'qemu-system-x86_64.*ifs.bin' 2>/dev/null || true
sleep 1
ACCEL=()
if [ -r /dev/kvm ] && [ -w /dev/kvm ]; then ACCEL=(-enable-kvm); echo "KVM: on"; else echo "KVM: off (TCG emulation - latencies are relative only)"; fi
cd "$IMG"
: > "$HOME/qnxvm.log"
nohup setsid qemu-system-x86_64 "${ACCEL[@]}" -cpu max -smp 2 -m 1G -nographic \
  -serial "file:$HOME/qnxvm.log" -monitor none \
  -kernel output/ifs.bin -drive file=output/disk-qemu.vmdk,if=ide \
  -netdev user,id=net0,hostfwd=tcp::2222-:22,hostfwd=udp::5005-:5005 \
  -device virtio-net-pci,netdev=net0 \
  -object rng-random,filename=/dev/urandom,id=rng0 -device virtio-rng-pci,rng=rng0 \
  > "$HOME/qemu.err" 2>&1 < /dev/null &
echo "waiting for QNX to boot..."
for _ in $(seq 1 90); do
  grep -q "Startup complete" "$HOME/qnxvm.log" 2>/dev/null && break
  sleep 1
done
sleep 5
tail -3 "$HOME/qnxvm.log"
