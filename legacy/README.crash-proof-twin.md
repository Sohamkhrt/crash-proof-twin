# Crash-proof vehicle twin (QNX SDP 8.0)

A car simulator on a Linux host whose **ECUs run as separate QNX processes** in a QNX 8.0
x86_64 QEMU VM. Kill the brake ECU mid-drive: the supervisor detects it, commands a safe
state (limp mode, hazard lights), respawns the ECU and returns to normal - while the
other ECUs keep running. It shows why the microkernel and real-time scheduling matter.

![UI](docs/ui.png)

Built for the QNX Global Hackathon (Automotive & Mobility). License: Apache-2.0.

## Architecture

```mermaid
flowchart LR
  subgraph Host["Linux host (WSL2) - host/twin.py (pygame)"]
    UI[Car sim + status panel]
  end
  subgraph QNX["QNX SDP 8.0 x86_64 VM"]
    S[sensor_ecu<br/>prio 58 FIFO]
    B[brake_ecu<br/>prio 60 FIFO, 10 ms deadline]
    St[steering_ecu<br/>prio 50]
    P[powertrain_ecu<br/>prio 40]
    SUP[supervisor<br/>prio 62 + /dev/vehicle resmgr]
  end
  UI -- "UDP 5005, 100 Hz sensors" --> S
  S -- "MsgSend (name_open)" --> B
  S -- MsgSend --> St
  S -- MsgSend --> P
  B & St & P & S -- "heartbeat MsgSendPulse" --> SUP
  SUP -- "mode pulses (NORMAL/LIMP/RECOVERING)" --> B & St & P & S
  SUP -. "posix_spawn / waitpid respawn" .-> B
  S -- "UDP 5006 actuators" --> UI
  SUP -- "UDP 5006 status" --> UI
```

Message flow: `sensor_ecu` sends one request per sample to brake, steering and
powertrain (QNX synchronous message passing, each ECU is a `name_attach()`ed channel).
If an ECU does not answer, the sensor ECU uses a conservative fallback (e.g. full brake).
Each ECU also sends a heartbeat pulse to the supervisor from its own receive loop, so a
*hung* ECU stops beating, not only a dead one.

## QNX features used

| Feature | Where |
|---|---|
| Native message passing (`MsgSend`/`MsgReceive`/`MsgReply`) | [sensor_ecu.c:69](qnx/src/sensor_ecu.c#L69), [common.c:160](qnx/src/common.c#L160), [common.c:191](qnx/src/common.c#L191) |
| Named channels (`name_attach` / `name_open`) | [common.c:101](qnx/src/common.c#L101), [sensor_ecu.c:60](qnx/src/sensor_ecu.c#L60) |
| Real-time priorities (`SCHED_FIFO`) | [common.c:74](qnx/src/common.c#L74), priorities in [vehicle.h](qnx/include/vehicle.h) |
| Pulses + kernel timers (heartbeats) | [common.c:112](qnx/src/common.c#L112), [supervisor.c:291](qnx/src/supervisor.c#L291) |
| Microkernel fault isolation: crash -> detect -> respawn (`posix_spawn`, `waitpid`) | [supervisor.c:56](qnx/src/supervisor.c#L56), [supervisor.c:75](qnx/src/supervisor.c#L75) |
| Recovery time in microseconds (`ClockCycles`) | [supervisor.c:80](qnx/src/supervisor.c#L80) |
| Send timeouts (`TimerTimeout`) so a dead ECU never blocks the sensor | [sensor_ecu.c:67](qnx/src/sensor_ecu.c#L67) |
| Resource manager `/dev/vehicle/{status,mode}` (`resmgr_attach`, `iofunc`) | [vehicle_rm.c:143](qnx/src/vehicle_rm.c#L143), [vehicle_rm.c:150](qnx/src/vehicle_rm.c#L150) |
| Boot customization: twin baked into the image, autostarts with the OS (mkqnximage snippets) | [image_autostart.sh](scripts/image_autostart.sh) |
| Stress tool (`SCHED_RR` CPU hogs, one per core) | [hog.c:26](qnx/src/hog.c#L26) |

Priority inheritance note: a QNX server thread runs at the priority of the client it is
serving, so `brake_ecu` handles each request at the sensor ECU's priority (58) or its own
(60), whichever is higher.

## Requirements

- QNX SDP 8.0 (QNX Software Center, free non-commercial license) at `~/qnx800`
- Linux or WSL2 Ubuntu host; `qemu-system-x86_64`; Python 3 (pygame-ce is installed into a venv by `scripts/setup_host.sh`)
- Toolchain: `qcc -Vgcc_ntox86_64` (GCC 12.2 from the SDP)

## Build and run

```bash
source ~/qnx800/qnxsdp-env.sh
# one-time: build a QNX image with your ssh key (see mkqnximage docs), in ~/qnximage:
mkdir -p ~/qnximage && cd ~/qnximage
mkqnximage --type=qemu --arch=x86_64 --noprompt --ssh-ident=$HOME/.ssh/id_ed25519.pub --build
cd -

scripts/setup_host.sh     # python venv + pygame-ce, no sudo
scripts/vm_start.sh       # boots the VM (KVM if /dev/kvm is usable), forwards ssh 2222, udp 5005
scripts/build.sh          # qcc -> qnx/build/*
scripts/run_demo.sh       # deploy + start supervisor + pygame UI
```

`scripts/image_autostart.sh` bakes the binaries into the image so the twin starts at boot
(`/system/opt/vehicle`); then `run_demo.sh` only needs the UI.

Controls: arrows drive, **K** kill `brake_ecu` (chaos), **L** force limp via
`/dev/vehicle/mode`, **H** CPU hog at a low priority, **J** hog above brake priority, **R** reset.

In the VM:

```
cat /dev/vehicle/status      # mode, per-ECU latency (last/avg/max us), misses, restarts
echo limp   > /dev/vehicle/mode
echo normal > /dev/vehicle/mode
```

Tests (scripted, run against the live VM): `scripts/test_m1.sh` (kill and recover),
`scripts/test_m2.sh` (resource manager), `scripts/test_stress.sh` (A/B stress).

## Results (single run, QEMU with KVM, this machine)

Latencies are measured inside the VM and depend heavily on the host and on whether KVM is
available (without KVM everything is far slower), so treat them as relative, not absolute.

- Kill `brake_ecu`: safe state commanded 58-259 us after detection; ECU respawned and back
  to NORMAL in about 11-15 ms.
- Hog at priority 10 (normal app) on both cores: brake_ecu max latency stayed around
  1.2 ms against its 10 ms deadline, 0 misses.
- Hog at priority 61 (above brake_ecu): brake and sensor starve, one deadline miss is
  logged, the supervisor (62) notices the missing heartbeats and recovers the ECUs.

## Demo video shot list (under 3 minutes)

1. (0:00) Title, one sentence pitch. Show the architecture diagram.
2. (0:15) Boot: QNX comes up in the terminal and the twin starts by itself.
3. (0:30) UI: drive, obstacle appears, brake_ecu green, latency graph near zero.
4. (1:00) `cat /dev/vehicle/status` in an ssh terminal beside the UI.
5. (1:15) Press **K**: brake goes red, mode LIMP + hazard, then RECOVERING -> NORMAL; point at "last recovery" in microseconds.
6. (1:45) Press **H** (hog): deadlines still met. Press **J**: misses, supervisor reacts.
7. (2:20) `echo limp > /dev/vehicle/mode`, then show the source table in the README.
8. (2:45) Close: microkernel isolation + real-time priorities + resource manager.

## Not done

- `secpol` rules restricting writers of `/dev/vehicle` (the resource manager is open to any process).
