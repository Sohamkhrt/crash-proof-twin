# APEX — a race car's ECUs, running live on QNX 8.0

![APEX](docs/screenshots/cover.png)

**A playable Formula 1 game is the car. Four ECUs on QNX are its brain.**
Every physics step (120 Hz) the game streams its live state into a QNX SDP 8.0 VM. Separate POSIX processes act as the
car's ECUs, talk over a CAN-style bus, run fixed-period real-time loops, and send ABS, traction-control and rev-limiter
commands **back into the game**. Kill or stall any ECU from the dashboard and watch the QNX supervisor detect it,
respawn it and keep the car in a safe state while it does.

**▶ Launch film (1:52):** `https://youtu.be/<id>` ·
Category: **Automotive & Mobility** · QNX Global Hackathon 2026

---

## Why

A modern car runs on about a hundred computers, and each one answers to a deadline. ABS that reacts 50 ms late is not
ABS. APEX makes that visible: a real game produces real driving data, QNX runs the control loops on absolute deadlines,
and the dashboard shows every loop's timing and what happens when one of them dies.

## What it does

| | |
|---|---|
| **Closed loop** | Game → bridge → QNX ECUs → bridge → game. The ECUs' commands physically change the car: ABS pulses the brakes, TC cuts throttle on wheelspin, the limiter bounces the engine. ≈ **0.6 ms** round trip (bridge-measured). |
| **Four ECUs + supervisor** | Engine 10 ms · ABS 5 ms · Traction 10 ms · Gateway 50 ms, each its own `SCHED_FIFO` process, plus a watchdog supervisor. |
| **Measured determinism** | Every loop reports period, average/max jitter, wake latency, execution time and deadline misses, live on the dashboard and to `/tmp/ecu_timing.csv`. |
| **Fault injection** | Kill / stall buttons per ECU. The supervisor detects the missing heartbeat (100 ms), kills and respawns the ECU (~45 ms), and the vehicle goes NORMAL → DEGRADED / SAFE → RECOVERING → NORMAL. Fault → running again ≈ **150 ms**. |
| **Fail-safe defaults** | If an ECU's commands go stale: engine lost → limp throttle (35 %), traction lost → 80 % power cap, ABS lost → plain brakes. |

| Game + live cluster | Traction control firing |
|---|---|
| ![game and cluster](docs/screenshots/01-game-and-cluster.png) | ![TC active](docs/screenshots/02-traction-control-active.png) |

| ECU timing (QNX, `SCHED_FIFO`) | Fault log after killing the ABS ECU |
|---|---|
| ![timing table](docs/screenshots/05-ecu-timing-table.png) | ![fault log](docs/screenshots/06-fault-log.png) |

Built with the QNX SDP 8.0 toolchain; the binaries are QNX executables (`ldqnx-64.so.2`):

![qcc build](docs/screenshots/08-qnx-qcc-build.png)

## How it works

![architecture](docs/screenshots/film-architecture.png)

```
 Browser                                   Host (Windows/WSL)                    QNX 8.0 VM (QEMU, x86_64)
┌──────────────┐  ws :8765 state   ┌────────────────────────┐  udp :5005   ┌────────────────────────────────────────┐
│ Apex Formula │ ───────────────▶ │  bridge/server.mjs      │ ───────────▶ │ vif ──▶ ┌────────── canbus hub ─────────┐│
│  (three.js)  │ ◀─────────────── │  ws <-> udp, RTT probe  │ ◀─────────── │ (SCHED_FIFO 62)  │ id │ ts │ 8 data bytes │ │
└──────────────┘  actuators        │  serves dashboard :8080 │  udp :5007   │        engine_ecu  10 ms  prio 58      ││
┌──────────────┐  ws telemetry     │                         │  udp :5006   │        abs_ecu      5 ms  prio 60      ││
│  Dashboard   │ ◀─────────────── │                         │ ◀─────────── │        tc_ecu      10 ms  prio 56      ││
│ gauges/graphs│ ── fault cmd ──▶ │                         │ ───────────▶ │        gateway_ecu 50 ms  prio 40 ─────┘│
└──────────────┘                   └────────────────────────┘              │ supervisor (watchdog, prio 61)          │
                                                                           └────────────────────────────────────────┘
```

| Part | Real-car analogue | Period |
|---|---|---|
| `vif` | sensor cluster + actuator drivers (wheel-speed, pedal sensors, brake/throttle actuators) | event-driven |
| `canbus` | CAN bus (broadcast, 11-bit-style IDs, lower ID = higher priority, µs timestamp) | – |
| `engine_ecu` | Engine control unit: rev limiter with hysteresis, throttle cut/restore | 10 ms |
| `abs_ecu` | Brake / ABS module: detects wheel lock from wheel vs vehicle speed, pulses brake pressure | 5 ms |
| `tc_ecu` | Traction control: cuts power on driven-wheel spin | 10 ms |
| `gateway_ecu` | Gateway / telematics: collects all bus signals, ships telemetry to the cluster | 50 ms |
| `supervisor` | Safety supervisor / watchdog: heartbeats, restart, degraded modes | 10 ms poll |

CAN IDs are in [`ecu/include/ecu.h`](ecu/include/ecu.h) (`0x100` vehicle state, `0x200/0x210/0x220` ECU commands,
`0x700+` heartbeats, `0x7A0/0x7B0` timing, `0x7E0` fault injection, …).

### Real-time and QNX ideas used

- **Fixed-period loops on absolute deadlines**: `clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME)`, so no drift.
- **Priority scheduling**: every ECU runs `SCHED_FIFO` (ABS 60 > engine 58 > TC 56 > gateway 40); the bus hub and
  supervisor sit above the ECUs so communication and supervision are never starved by control work.
- **Process isolation**: each ECU is its own process; a crash cannot corrupt another ECU. The fault demo relies on this.
- **Watchdog and safe state**: heartbeat timeouts of 100 ms (control ECUs) and 200 ms (50 ms gateway); the supervisor
  re-arms its clocks after its own scheduling stall so a whole-VM pause is not blamed on an ECU.
- Pure POSIX C (`<sched.h>`, `<time.h>`, `<spawn.h>`, sockets), built with `qcc -Vgcc_ntox86_64 ... -lsocket`.

## Build and run

- **QNX version:** QNX SDP 8.0
- **Target:** QEMU x86_64 virtual machine (KVM) booted from a QNX 8.0 image (`scripts/vm_start.sh`)
- **Toolchain:** `qcc -Vgcc_ntox86_64` (see [`ecu/Makefile`](ecu/Makefile)); bridge/dashboard on Node.js 20+; game in TypeScript + Vite
- **Host:** Windows with WSL, or Linux, with QNX SDP 8.0 installed at `~/qnx800`

One command:

```powershell
.\start.ps1        # Windows: builds the game, builds the ECUs with qcc, boots/deploys to the QNX VM, starts the bridge, opens the browser
```
```bash
./start.sh         # Linux / WSL, then open http://localhost:8080
```

Click **START**, pick *Quick Race*, drive with **W/S or ↑/↓** (throttle/brake) and **A/D or ←/→**.
Use the **kill** / **stall** buttons in the ECU timing table to inject faults.

Manual steps: `source ~/qnx800/qnxsdp-env.sh && make -C ecu` → `scripts/apex_stack.sh` (copies `ecu/build/*` to
`/data/apex` on the VM and starts `canbus`, `vif`, `supervisor`) → `cd bridge && npm install && node server.mjs`.
Headless checks: `tests/sim_drive.py` (scripted drive, prints RTT and per-ECU jitter), `tests/fault_test.py`,
`tests/drive_game_cdp.mjs` (drives the real game). Logs on target: `scripts/apex_logs.sh`.

## Measured (QEMU on a laptop)

| | Result |
|---|---|
| Closed loop game → QNX → game | ≈ 0.6 ms average (bridge-measured, localhost) |
| Average jitter, idle run | 35–60 µs per ECU, max a few hundred µs, 0 deadline misses |
| Average jitter, game rendering on the same laptop | 140–240 µs; tails of 7–15 ms when the host stalls the VM |
| Fault → ECU running again | ≈ 150 ms (100 ms detection + ~45 ms respawn) |

More numbers and the tuning history are in [`docs/WHAT_I_DID.md`](docs/WHAT_I_DID.md).

## Repository layout

```
ecu/         QNX ECUs, bus hub, vehicle interface, supervisor (C, qcc)
bridge/      WebSocket ⇄ UDP bridge, RTT probe, serves the dashboard (Node.js)
dashboard/   live cluster (index.html) and the launch film source (film.html)
game/        APEX FORMULA (MIT, BridgeMind) + our telemetry link
scripts/     build, deploy, VM and stack helpers
tests/       scripted drive, fault test, game driver
tools/       film renderer and procedural soundtrack
host/, qnx/  the earlier lane-runner prototype
```

## The launch film

The launch film is generated entirely from code: [`dashboard/film.html`](dashboard/film.html) draws every
frame deterministically, [`tools/render_film.mjs`](tools/render_film.mjs) renders it through headless Edge, and
[`tools/film_audio.mjs`](tools/film_audio.mjs) synthesizes the score and sound design from the film's own cue table
(no samples, no third-party music). The "up close" section uses photos from a real run of the game with the
real QNX ECUs, and animates the traction-control and ABS logic the ECUs implement (labelled as illustration on screen).

```bash
node tools/render_film.mjs cues build_film/cues.json
node tools/render_film.mjs video build_film/film_video.mp4
node tools/film_audio.mjs build_film/cues.json build_film/score.wav
# then mux: ffmpeg -i film_video.mp4 -i score.wav -c:v copy -c:a aac -b:a 192k -af loudnorm=I=-14:TP=-1.5 out.mp4
```

## Known limits

- ECUs run in a QEMU VM, not on automotive hardware; the "CAN bus" is a UDP hub carrying CAN-style frames.
- Wheel physics come from the game's tyre model; ABS lock-up only triggers under hard braking at speed.
- Under heavy host load the VM can stall, which the watchdog may report as a (self-recovering) fault.

## License and credits

The vehicle is **[APEX FORMULA](https://github.com/bridge-mind/apex-formula)** by **BridgeMind** (MIT), vendored in
[`game/`](game/) with its original [`LICENSE`](game/LICENSE). Our changes there: `game/src/telemetry/EcuLink.ts`
(state out / actuators in) and a few lines in `game/src/main.ts`. Everything else is original work under Apache-2.0
(see [`LICENSE`](LICENSE)), including the film and its procedurally generated soundtrack.
