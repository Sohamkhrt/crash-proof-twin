# What was built, what changed, and what the numbers show

## 1. Before → after

| | Before (the lane runner) | After (APEX) |
|---|---|---|
| "Car" | 3-lane pygame runner, no vehicle model | **APEX FORMULA** (three.js F1 game, MIT, BridgeMind): gears, RPM, 4 wheel speeds, slip, tyres, track, camera, sound |
| ECUs | 4 C processes in QNX using name_attach/MsgSend, fed by a simple host sim | 4 ECUs **closed-loop with the real game**: state out at 120 Hz, ABS/TC/limiter commands back into the car's pedals |
| Bus | QNX message channels | CAN-style frames (ID, µs timestamp, 8 bytes) on a bus hub process, priorities by ID |
| Dashboard | pygame window | Browser cluster: speed/RPM gauges, 3 live graphs, ABS/TC/limiter/mode lights, per-ECU jitter table, fault log, kill/stall buttons |
| Fault handling | supervisor + restart | watchdog with per-ECU heartbeats, fail-safe defaults, NORMAL/DEGRADED/SAFE/RECOVERING modes |
| Submission | — | README, demo video, Devpost text, checklist |

Your old code (`host/`, `qnx/`, `scripts/`) is untouched; the old README is kept in `legacy/README.crash-proof-twin.md`.

## 2. Measured comparisons (from real runs in this session)

**Watchdog recovery time (QNX VM, injected faults)**

| Version | Heartbeat timeout | Restart delay | ABS / engine "recovered after" |
|---|---|---|---|
| first | 250 ms | 400 ms | 429–432 ms |
| tightened | 80 ms | 20 ms | 46–52 ms (but false trips under load) |
| final | 100 ms (control ECUs), 200 ms (gateway) | 20 ms | 44–47 ms after detection, **≈150 ms fault → running again** |

The 80 ms version restarted a healthy gateway in a loop (its heartbeat interval is 50 ms), so the gateway got its own 200 ms timeout.

**ECU interventions with real game input (same drive, before/after tuning)**

| Setting | Before | After | Samples that fired |
|---|---|---|---|
| ABS lock threshold | wheel 15 % slower than car | 10 % | ABS: 0 → 140–274 |
| Traction spin trigger | > max(1.5 m/s, 12 % speed) | > max(0.8 m/s, 6 % speed) | TC: 0 → 32–112 |

**Timing under load (browser rendering the game on the same laptop as the QEMU VM)**

| ECU | period | typical max jitter (p50) | tail (p99) | deadline misses |
|---|---|---|---|---|
| engine | 10 ms | ~340 µs | 7 ms | 0–1 |
| ABS | 5 ms | ~370 µs | 15 ms | 0–1 |
| traction | 10 ms | ~240 µs | <1 ms | 0 |
| gateway | 50 ms | ~230 µs | <1 ms | 0 |

Closed-loop game → QNX → game latency: **≈0.6 ms** average (bridge-measured, localhost). The 7–15 ms tails appear when the host is busy rendering; on an idle run max jitter stays under 0.5 ms.

## 3. Bugs found and fixed along the way
- Watchdog blamed ECUs when the whole VM stalled → supervisor now re-arms heartbeat clocks after its own scheduling stall.
- Gateway restart loop with 80 ms timeout → per-ECU timeouts.
- 60 ms "stall" fault was too small to trip the watchdog → fault button uses a 150 ms stall (far past the 10 ms deadline).
- Dashboard crashed on first load (null telemetry) → fixed.
- Demo recorder clicked an invisible slide instead of the game → recording pipeline split into cards + real-game clip.

## 4. Honest limits
- ECUs run in a QEMU VM, not on hardware; the "CAN bus" is a UDP hub carrying CAN-style frames.
- In the demo video the pedals are driven by an automated script (no steering), over the real game and the real ECUs; the video says so on screen.
- Jitter tails are host-load effects; the idle numbers are the representative ones.
- The Time Trial button click in my recorder did not take, so the video shows a normal race session with AI cars (the yellow-flag banner is the game's own).
- Dashboard UI polish with the /impeccable skill is NOT done: its reference files are outside the allowed folder (needs `/add-dir C:\Users\soham\.claude\skills\impeccable`).
