# 2-minute demo script (hackathon limit: < 3 min, public YouTube, no third-party logos or copyrighted music)

Screen layout: browser, game left, dashboard right. Record at 1080p. No music, or royalty-free only.

| Time | Show | Say |
|---|---|---|

| 0:10 | Click START, quick race, lights out | "The game streams speed, pedals, steering, gear, RPM and four wheel speeds, 120 times a second, over a bridge into a QNX VM." |
| 0:25 | Accelerate; point at gauges + graphs | "Four ECUs run as separate SCHED_FIFO processes on a CAN-style bus: engine 10 ms, ABS 5 ms, traction 10 ms, gateway 50 ms." |
| 0:40 | Launch hard so TC light flashes | "Wheelspin: traction control sees the rear wheels outrun the car and cuts throttle — through QNX and back into the game." |
| 0:55 | Brake hard from top speed; ABS light + red trace | "ABS detects lock-up and pulses brake pressure. Round trip game → QNX → game is under a millisecond to a few ms." |
| 1:10 | Scroll to the timing table | "Every loop reports period, jitter and deadline misses. Average jitter is tens of microseconds, zero misses." |
| 1:25 | Click **kill** on ABS | "Now I crash the ABS ECU. The supervisor misses its heartbeat, the dashboard goes DEGRADED, and QNX respawns it." |
| 1:40 | Click **stall** on ENGINE | "Stall the engine ECU (150 ms per cycle, far past its 10 ms deadline): the watchdog kills and restarts it, the vehicle drops to SAFE mode with limp throttle until it recovers, then returns to NORMAL." |
| 1:52 | Fault log | "Process isolation and a watchdog are why QNX runs in millions of cars." |
| 1:58 | Title / repo URL | "Code is open source, MIT game plus Apache-2.0 ECU stack." |

Screenshots to take (save under `docs/`): 1) title screen; 2) dashboard + game mid-race (full window); 3) TC light lit under launch;
4) ABS light lit while braking; 5) ECU timing table close-up; 6) fault log after a kill (DOWN → recovered); 7) SAFE-mode state;
8) terminal showing `qcc` build + supervisor log on QNX; 9) architecture diagram.
