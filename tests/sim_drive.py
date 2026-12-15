#!/usr/bin/env python3
"""Headless closed-loop check of the ECU stack (no game needed).
Plays a scripted drive: accelerate with wheelspin, brake hard with front-wheel lock-up, hit the rev limiter.
Sends host_state packets at 120 Hz to the VM (udp 5005), reads actuator replies (5007) + telemetry (5006).
Usage: sim_drive.py [seconds]    (run in WSL; needs the stack from scripts/apex_stack.sh)"""
import json, math, socket, struct, sys, time

dur = float(sys.argv[1]) if len(sys.argv) > 1 else 12
tx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
act = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); act.bind(("0.0.0.0", 5007)); act.setblocking(False)
tlm = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); tlm.bind(("0.0.0.0", 5006)); tlm.setblocking(False)
R = 0.33
t0 = time.time(); seq = 0; speed = 5.0; last = None; stats = dict(tc=0, abs=0, lim=0, act=0); rtts = []; sent = {}
next_t = t0
last_tlm = None
while time.time() - t0 < dur:
    t = time.time() - t0
    # script: 0-4 s full throttle (rear wheelspin), 4-8 s hard brake (fronts lock), 8-12 s throttle again
    if t < 4: thr, brk = 1.0, 0.0
    elif t < 8: thr, brk = 0.0, 1.0
    else: thr, brk = 1.0, 0.0
    ts = last["throttle_scale"] if last else 1.0
    bs = last["brake_scale"] if last else 1.0
    thr_eff, brk_eff = thr * ts, brk * bs
    speed = max(0.0, speed + (thr_eff * 14.0 - brk_eff * 45.0) * (1 / 120))
    spin = 1.0 + (0.35 * thr_eff if t < 4 else 0)                   # rear wheels spin when power is applied
    lock = 0.55 if (brk_eff > 0.5 and speed > 3) else 1.0            # fronts lock when braking hard
    w = [speed / R * lock, speed / R * lock, speed / R * spin, speed / R * spin]
    rpm = 6000 + speed * 120
    pkt = struct.pack("<II10f", 0x31455341, seq, speed, thr, brk, 0.0, rpm, 5.0, *w)
    sent[seq] = time.time(); tx.sendto(pkt, ("127.0.0.1", 5005)); seq += 1
    try:
        while True:
            b, _ = act.recvfrom(64)
            m, s, ts_, bs_, a, c, l, mode = struct.unpack("<IIffBBBB", b[:20])
            last = dict(throttle_scale=ts_, brake_scale=bs_)
            stats["act"] += 1; stats["abs"] += a; stats["tc"] += c; stats["lim"] += l
            if s in sent: rtts.append((time.time() - sent.pop(s)) * 1000)
    except BlockingIOError:
        pass
    try:
        while True: last_tlm = json.loads(tlm.recvfrom(2048)[0])
    except BlockingIOError:
        pass
    next_t += 1 / 120
    time.sleep(max(0, next_t - time.time()))
rtts.sort()
print(f"sent {seq} state packets, {stats['act']} actuator replies")
if rtts: print(f"closed-loop RTT ms: median {rtts[len(rtts)//2]:.2f}  p99 {rtts[int(len(rtts)*.99)]:.2f}  max {rtts[-1]:.2f}")
print(f"ABS active replies: {stats['abs']}   TC active replies: {stats['tc']}   limiter: {stats['lim']}")
if last_tlm:
    print("mode", last_tlm["mode"], "alive", bin(last_tlm["alive"]))
    for n, e in zip(["engine", "abs", "tc", "gateway"], last_tlm["ecu"]):
        print(f"  {n:8s} period {e[0]:6d} us  avg jitter {e[1]:5d}  max jitter {e[2]:6d}  misses {e[3]}  max exec {e[5]} us  cycles {e[6]}")
else:
    print("NO TELEMETRY received from gateway")
