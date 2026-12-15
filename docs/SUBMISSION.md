# Devpost submission pack (copy and paste)

Hackathon: **QNX Global Hackathon 2026** on https://qnx.devpost.com/ · Category: **Automotive & Mobility**

## Basics

- **Project name:** APEX
- **Tagline (one line, ≤ 200 chars):** A playable F1 game is the car; four real-time ECUs on QNX 8.0 are its brain, with ABS, traction control and a watchdog that heals the car when you kill one.
- **Thumbnail / cover:** `docs/screenshots/cover.png` (1500×1000, 3:2)
- **Gallery images, in this order:** `cover.png`, `film-title.png`, `01-game-and-cluster.png`, `02-traction-control-active.png`, `film-architecture.png`, `film-ecus.png`, `05-ecu-timing-table.png`, `06-fault-log.png`, `07-fault-log-engine-stall.png`, `08-qnx-qcc-build.png`, `film-heal.png`, `film-stats.png` (all in `docs/screenshots/`)
- **Video:** YouTube, public. Upload `docs/apex-launch-film.mp4` (1:52, 1080p, with sound).
- **Built with (tags):** qnx, qnx-sdp-8.0, c, posix, qemu, real-time, can-bus, node.js, websocket, typescript, three.js, vite

## Project story (Devpost's "About the project" field, Markdown)

### Inspiration
A modern car runs on about a hundred computers, and each one answers to a deadline. ABS that reacts 50 ms late is not ABS. We wanted to *feel* that: real driving data in, real-time control loops on QNX, real consequences back in the car, and a way to break things on purpose and watch the system recover.

### What it does
APEX turns a playable Formula 1 game (APEX FORMULA by BridgeMind, MIT) into the "car" of a software-defined-vehicle demo.
Every physics step, 120 times a second, the game streams speed, throttle, brake, steering, gear, RPM and four wheel speeds into a QNX SDP 8.0 VM. Inside QNX, separate POSIX processes act as the car's ECUs and talk over a CAN-style bus:

- **Engine ECU (10 ms):** rev limiter with hysteresis and smooth throttle cut/restore.
- **Brake / ABS ECU (5 ms):** detects wheel lock from wheel vs vehicle speed and pulses brake pressure.
- **Traction-control ECU (10 ms):** cuts power on driven-wheel spin.
- **Gateway ECU (50 ms):** collects every bus signal and feeds the live cluster.
- **Supervisor / watchdog:** heartbeat monitoring, restart of crashed or hung ECUs, and vehicle modes NORMAL / DEGRADED / SAFE / RECOVERING.

The ECUs' commands go back into the game, so ABS, TC and the limiter physically change how the car drives (closed loop game → QNX → game ≈ 0.6 ms). A live dashboard shows speed and RPM gauges, pedal, wheel-speed and intervention graphs, ABS/TC/limiter lights, every ECU's period, jitter and deadline misses, and a fault log. **Kill** and **stall** buttons inject faults: the watchdog notices within 100 ms, QNX has the ECU running again about 45 ms later, and in between the car falls back to fail-safe defaults (limp throttle, capped power, plain brakes).

### How we built it
- ECUs, bus hub, vehicle interface and supervisor in plain POSIX C, built with `qcc -Vgcc_ntox86_64` for QNX SDP 8.0 and run in a QEMU x86_64 VM.
- Each control loop sleeps on an absolute deadline with `clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME)` under `SCHED_FIFO`; priorities follow safety (ABS 60 > engine 58 > TC 56 > gateway 40), with the bus hub and supervisor above them.
- Frames are CAN-style: 11-bit-style IDs (lower = higher priority), a µs timestamp and 8 data bytes.
- A Node.js bridge links the browser game and dashboard (WebSocket) to the VM (UDP) and measures round-trip time.
- The game gained one small telemetry module (`EcuLink.ts`) that sends state out and applies actuator commands back in.
- Even the launch film is code: a deterministic HTML/canvas timeline rendered frame by frame, with a soundtrack synthesized from the same cue table.

### Challenges we ran into
- **A watchdog that was too eager.** At 80 ms timeouts it kept restarting the healthy 50 ms gateway; each ECU now gets a timeout matched to its period.
- **Blaming the wrong process.** When the host stalled the whole VM, every heartbeat looked late. The supervisor now re-arms its clocks after its own scheduling stall.
- **Faults that were too gentle.** A 60 ms stall didn't trip anything; the stall button now holds an ECU for 150 ms, far past its 10 ms deadline.
- **Making ABS and TC actually fire** with real game physics took tuning the lock and spin thresholds against recorded drives.

### Accomplishments that we're proud of
- A real closed loop: QNX processes change how a real game drives, in under a millisecond.
- Fault → ECU running again in about 150 ms, with the car never losing its brakes in between.
- Every number on screen is measured live: period, jitter, wake latency, execution time, deadline misses.

### What we learned
Determinism is something you measure, not assume. Absolute-deadline sleeps, priority design and process isolation are the difference between "it usually works" and "it fails safely", and QNX makes all three straightforward.

### What's next for APEX
Run the ECUs on real hardware (Raspberry Pi 4 / automotive board) with a physical CAN interface, move the bus to QNX native message passing for comparison, and add more ECUs (steering, battery management) plus scripted fault campaigns.

## QNX-specific fields

- **QNX version:** QNX SDP 8.0
- **Target:** QEMU x86_64 virtual machine (KVM) booted from a QNX 8.0 image
- **Toolchain:** `qcc -Vgcc_ntox86_64` (QNX SDP 8.0 GCC); C with POSIX APIs. Host bridge in Node.js 20+, game in TypeScript/Vite.
- **Build and run:** `./start.sh` (Linux/WSL) or `.\start.ps1` (Windows) builds the game, builds the ECUs with qcc, deploys to the VM, starts `canbus`, `vif`, `supervisor` and the bridge, then open http://localhost:8080. Manual steps are in `README.md`.

## Links to fill in
- Public repository: `https://github.com/<you>/<repo>` (license: Apache-2.0 at repo root; the game keeps its MIT license in `game/LICENSE`)
- Demo video (YouTube, public, < 3 min): `https://youtu.be/<id>`
- Codelab / tutorial (optional bonus): none

## Audio and media rights (for the video)
All music and sound effects in the film were synthesized procedurally for this project by `tools/film_audio.mjs` (no samples, no third-party or copyrighted music). All graphics are original; the only third-party visual is the MIT-licensed game. No third-party logos.
