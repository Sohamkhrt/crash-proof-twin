#!/usr/bin/env python3
"""Crash-proof vehicle twin - host side: car simulator + dashboard.

Sends sensor data (100 Hz UDP -> localhost:5005, forwarded by QEMU into the QNX
VM), receives actuator commands + supervisor status back (UDP :5006), draws it.

Keys:  arrows drive | K chaos (ssh `slay brake_ecu`) | L force/release limp mode
       H toggle CPU hog at priority 10 (harmless) | J hog above brake (starves it)
       R reset car | Esc quit
SPDX-License-Identifier: Apache-2.0
"""
import argparse
import math
import random
import socket
import struct
import subprocess
import sys
import threading
import time

# ---- wire formats: keep in sync with qnx/include/vehicle.h ----------------------
SENSOR_FMT = "<II5f"            # magic seq speed steer throttle brake obstacle
ACT_FMT = "<II3f4BI"            # magic seq brake steer throttle mode hazard fallback pad lat_us
STATUS_FMT = "<IIBB2x4B4I4I4I4I4III"
MAGIC_SEN, MAGIC_ACT, MAGIC_STA = 0x314E4553, 0x31544341, 0x31415453
ECU_NAMES = ["sensor_ecu", "brake_ecu", "steering_ecu", "powertrain_ecu"]
MODES = ["NORMAL", "LIMP", "RECOVERING"]
QNX_PORT, HOST_PORT = 5005, 5006
BRAKE_DEADLINE_US = 10_000
DECEL_MAX = 8.0
LIMP_SPEED = 8.0

SSH = ["ssh", "-p", "2222", "-o", "StrictHostKeyChecking=no", "-o", "UserKnownHostsFile=/dev/null",
       "-o", "BatchMode=yes", "-o", "LogLevel=ERROR", "-o", "ConnectTimeout=3", "root@localhost"]


def qnx_ssh(cmd):
    """Run a command in the QNX VM without blocking the UI."""
    threading.Thread(target=lambda: subprocess.run(SSH + [cmd], capture_output=True, timeout=30),
                     daemon=True).start()


class Link:
    """UDP link to the QNX VM; holds the latest actuator/status packets."""

    def __init__(self):
        self.tx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.rx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.rx.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.rx.bind(("0.0.0.0", HOST_PORT))
        self.rx.settimeout(0.2)
        self.seq = 0
        self.act = None
        self.act_time = 0.0
        self.status = None
        self.status_time = 0.0
        self.lat_hist = []                 # (t, brake latency us) from each actuator packet
        self.act_count = 0
        self.lock = threading.Lock()
        threading.Thread(target=self._rx_loop, daemon=True).start()

    def send(self, speed, steer, throttle, brake, obstacle):
        self.seq += 1
        pkt = struct.pack(SENSOR_FMT, MAGIC_SEN, self.seq, speed, steer, throttle, brake, obstacle)
        self.tx.sendto(pkt, ("127.0.0.1", QNX_PORT))

    def _rx_loop(self):
        while True:
            try:
                data, _ = self.rx.recvfrom(512)
            except socket.timeout:
                continue
            except OSError:
                return
            now = time.time()
            if len(data) == struct.calcsize(ACT_FMT) and struct.unpack_from("<I", data)[0] == MAGIC_ACT:
                f = struct.unpack(ACT_FMT, data)
                with self.lock:
                    self.act = dict(seq=f[1], brake=f[2], steer=f[3], throttle=f[4], mode=f[5],
                                    hazard=f[6], fallback=f[7], lat_us=f[9])
                    self.act_time = now
                    self.act_count += 1
                    self.lat_hist.append((now, f[9], f[7]))
                    if len(self.lat_hist) > 600:
                        del self.lat_hist[:100]
            elif len(data) == struct.calcsize(STATUS_FMT) and struct.unpack_from("<I", data)[0] == MAGIC_STA:
                f = struct.unpack(STATUS_FMT, data)
                with self.lock:
                    self.status = dict(uptime_ms=f[1], mode=f[2], forced=f[3], state=list(f[4:8]),
                                       restarts=list(f[8:12]), last=list(f[12:16]), avg=list(f[16:20]),
                                       max=list(f[20:24]), misses=list(f[24:28]),
                                       recovery_us=f[28], limp_cmd_us=f[29])
                    self.status_time = now

    def snapshot(self):
        with self.lock:
            return (self.act, self.act_time, self.status, self.status_time,
                    list(self.lat_hist[-300:]))


class Sim:
    """1-D longitudinal car + lateral position on a 3-lane road with obstacles."""
    LANES = [-1, 0, 1]

    def __init__(self):
        self.reset()

    def reset(self):
        self.s = 0.0                       # distance travelled (m)
        self.v = 0.0
        self.lat = 0.0                     # lateral position, lane units
        self.obstacles = []                # (distance ahead along road, lane)
        self.next_spawn = 60.0
        self.collisions = 0
        self.last_hit = -1e9

    def obstacle_dist(self):
        d = 1000.0
        for (pos, lane) in self.obstacles:
            if pos > self.s - 2 and abs(lane - self.lat) < 0.7:
                d = min(d, pos - self.s)
        return d

    def step(self, dt, throttle, brake, steer, have_ecu):
        a = throttle * 4.0 - brake * DECEL_MAX - 0.05 * self.v
        if not have_ecu:                   # no actuator link at all: free coasting
            a = -0.05 * self.v
        self.v = max(0.0, self.v + a * dt)
        self.s += self.v * dt
        self.lat += steer * self.v * dt * 0.08
        self.lat = max(-1.4, min(1.4, self.lat))
        while self.next_spawn < self.s + 220:
            self.obstacles.append((self.next_spawn, random.choice(self.LANES)))
            self.next_spawn += random.uniform(70, 130)
        self.obstacles = [o for o in self.obstacles if o[0] > self.s - 30]
        for (pos, lane) in self.obstacles:
            if abs(pos - self.s) < 2.2 and abs(lane - self.lat) < 0.6 and time.time() - self.last_hit > 1.0:
                self.collisions += 1
                self.last_hit = time.time()
                self.v *= 0.15


def selftest(seconds):
    """Headless: drive straight at constant throttle and report link health."""
    link, sim = Link(), Sim()
    t0 = time.time()
    last = t0
    while time.time() - t0 < seconds:
        now = time.time()
        dt, last = now - last, now
        act, at, st, _, _ = link.snapshot()
        have = act is not None and now - at < 0.5
        thr = act["throttle"] if have else 0
        br = act["brake"] if have else 0
        sim.step(dt, thr if True else 0, br, 0.0, have)
        link.send(sim.v, 0.0, 0.6, 0.0, sim.obstacle_dist())
        time.sleep(0.01)
    act, at, st, _, hist = link.snapshot()
    print(f"actuator packets received: {link.act_count} in {seconds}s (~{link.act_count / seconds:.0f}/s)")
    print("last actuator:", act)
    print("last status  :", st)
    return 0 if link.act_count > 0 else 1


# ---- UI -------------------------------------------------------------------------
def run_ui(fullscreen=False, shot=None):
    import pygame
    last_start = time.time()
    pygame.init()
    W, H = 1240, 680
    screen = pygame.display.set_mode((W, H), pygame.FULLSCREEN if fullscreen else 0)
    pygame.display.set_caption("Crash-proof vehicle twin - QNX 8.0")
    font = pygame.font.SysFont("dejavusansmono,consolas,monospace", 15)
    big = pygame.font.SysFont("dejavusansmono,consolas,monospace", 30, bold=True)
    clock = pygame.time.Clock()
    link, sim = Link(), Sim()
    GREEN, RED, YELLOW, GREY = (60, 200, 90), (220, 60, 60), (240, 190, 40), (90, 90, 100)
    mode_col = {"NORMAL": GREEN, "LIMP": RED, "RECOVERING": YELLOW}
    hog_on = False
    toast, toast_t = "", 0.0
    send_acc, last = 0.0, time.time()
    ROAD_X, ROAD_W = 40, 420

    def say(msg):
        nonlocal toast, toast_t
        toast, toast_t = msg, time.time()

    def text(s, x, y, col=(225, 225, 230), f=font):
        screen.blit(f.render(s, True, col), (x, y))

    running = True
    while running:
        for ev in pygame.event.get():
            if ev.type == pygame.QUIT:
                running = False
            elif ev.type == pygame.KEYDOWN:
                if ev.key == pygame.K_ESCAPE:
                    running = False
                elif ev.key == pygame.K_k:
                    qnx_ssh("slay -f brake_ecu")
                    say("CHAOS: slay brake_ecu")
                elif ev.key == pygame.K_l:
                    _, _, st, _, _ = link.snapshot()
                    force = not (st and st["forced"])
                    qnx_ssh("echo %s > /dev/vehicle/mode" % ("limp" if force else "normal"))
                    say("forcing LIMP via /dev/vehicle/mode" if force else "released: back to automatic")
                elif ev.key == pygame.K_h:
                    hog_on = not hog_on
                    qnx_ssh("slay -f hog" if not hog_on else "cd /data/vehicle && (./hog -p 10 -d 60 >/dev/null 2>&1 </dev/null &)")
                    say("CPU hog (prio 10) " + ("ON" if hog_on else "OFF"))
                elif ev.key == pygame.K_j:
                    qnx_ssh("cd /data/vehicle && (./hog -p 70 -d 6 >/dev/null 2>&1 </dev/null &)")
                    say("hog ABOVE brake priority for 6 s (starves everything)")
                elif ev.key == pygame.K_r:
                    sim.reset()
        keys = pygame.key.get_pressed()
        throttle_in = 1.0 if keys[pygame.K_UP] else 0.0
        brake_in = 1.0 if keys[pygame.K_DOWN] else 0.0
        steer_in = (-0.5 if keys[pygame.K_LEFT] else 0.0) + (0.5 if keys[pygame.K_RIGHT] else 0.0)

        now = time.time()
        dt, last = min(now - last, 0.05), now
        act, at, st, st_t, hist = link.snapshot()
        have = act is not None and now - at < 0.5
        sim.step(dt, act["throttle"] if have else 0, act["brake"] if have else 0,
                 act["steer"] if have else 0, have)
        send_acc += dt
        while send_acc >= 0.01:                         # 100 Hz sensor stream
            link.send(sim.v, steer_in, throttle_in, brake_in, sim.obstacle_dist())
            send_acc -= 0.01

        # ---- road ----
        screen.fill((18, 18, 24))
        pygame.draw.rect(screen, (50, 52, 60), (ROAD_X, 0, ROAD_W, H))
        for ln in (1, 2):
            x = ROAD_X + ln * ROAD_W / 3
            for y in range(-40, H, 60):
                off = int(sim.s * 6) % 60
                pygame.draw.rect(screen, (200, 200, 200), (x - 2, y + off, 4, 30))
        ppm = 6.0                                        # pixels per metre, car at y=520
        for (pos, lane) in sim.obstacles:
            y = 520 - (pos - sim.s) * ppm
            if -40 < y < H:
                x = ROAD_X + ROAD_W / 2 + lane * ROAD_W / 3
                pygame.draw.rect(screen, (230, 120, 40), (x - 28, y - 18, 56, 36), border_radius=6)
                text("!", x - 4, y - 10, (20, 20, 20))
        cx = ROAD_X + ROAD_W / 2 + sim.lat * ROAD_W / 3
        braking = have and act["brake"] > 0.05
        pygame.draw.rect(screen, (70, 140, 230), (cx - 20, 520, 40, 72), border_radius=8)
        if braking:
            pygame.draw.rect(screen, (255, 40, 40), (cx - 18, 586, 36, 6))
        if have and act["hazard"] and int(now * 3) % 2 == 0:
            pygame.draw.circle(screen, YELLOW, (int(cx - 20), 530), 6)
            pygame.draw.circle(screen, YELLOW, (int(cx + 20), 530), 6)
        text("%5.1f m/s  %6.0f m  hits %d" % (sim.v, sim.s, sim.collisions), ROAD_X, 10)

        # ---- panel ----
        px = 500
        mode = MODES[st["mode"]] if st and now - st_t < 1.0 else "NO LINK"
        text("MODE", px, 14)
        pygame.draw.rect(screen, mode_col.get(mode, GREY), (px + 70, 8, 250, 38), border_radius=8)
        text(mode + (" (forced)" if st and st["forced"] else ""), px + 82, 12, (10, 10, 10), big)
        y = 66
        text("%-16s %-9s %7s %7s %7s %6s %s" % ("ECU", "STATE", "last_us", "avg_us", "max_us", "miss", "restarts"),
             px, y, (150, 150, 160))
        for i, name in enumerate(ECU_NAMES):
            y += 28
            up = st and now - st_t < 1.0 and st["state"][i] == 2
            starting = st and st["state"][i] == 1
            col = GREEN if up else (YELLOW if starting else RED)
            pygame.draw.circle(screen, col, (px + 8, y + 9), 8)
            if st:
                text("%-14s %-9s %7d %7d %7d %6d %5d" % (name, ("UP", "STARTING", "UP")[st["state"][i]] if st["state"][i] else "DOWN",
                     st["last"][i], st["avg"][i], st["max"][i], st["misses"][i], st["restarts"][i]), px + 24, y)
            else:
                text(name + "  (waiting for QNX...)", px + 24, y)
        y += 40
        if st:
            text("last recovery: %.2f ms    safe state commanded: %d us after detection" %
                 (st["recovery_us"] / 1000.0, st["limp_cmd_us"]), px, y, YELLOW if st["recovery_us"] else (150, 150, 160))
        y += 36

        # latency graph
        gx, gy, gw, gh = px, y + 18, 560, 210
        text("brake_ecu latency (us), red line = 10 ms hard deadline", px, y - 4, (150, 150, 160))
        pygame.draw.rect(screen, (28, 28, 36), (gx, gy, gw, gh))
        ymax = 12_000.0
        dl = gy + gh - BRAKE_DEADLINE_US / ymax * gh
        pygame.draw.line(screen, RED, (gx, dl), (gx + gw, dl), 1)
        if hist:
            n = len(hist)
            for k, (_, lat, fb) in enumerate(hist):
                x = gx + k * gw / max(300, n)
                h = min(lat, ymax) / ymax * gh
                pygame.draw.line(screen, YELLOW if fb else (90, 200, 255), (x, gy + gh), (x, gy + gh - max(1, h)), 2)
        if have and act["fallback"]:
            text("brake ECU DOWN -> sensor_ecu local fail-safe braking", gx + 8, gy + 6, YELLOW)

        yh = gy + gh + 14
        for line in ("Arrows drive   K chaos: kill brake_ecu   L force limp (/dev/vehicle/mode)",
                     "H CPU hog (low prio)   J hog above brake prio   R reset   Esc quit"):
            text(line, px, yh, (150, 150, 160))
            yh += 20
        if now - toast_t < 3:
            text(toast, ROAD_X, H - 30, YELLOW)
        pygame.display.flip()
        if shot and now - last_start > 4:               # screenshot for README / tests
            pygame.image.save(screen, shot)
            break
        clock.tick(60)
    pygame.quit()
    return 0


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--selftest", type=float, metavar="SECONDS", help="headless link test")
    ap.add_argument("--fullscreen", action="store_true")
    ap.add_argument("--screenshot", metavar="PNG", help="save a screenshot after 4 s and exit")
    a = ap.parse_args()
    sys.exit(selftest(a.selftest) if a.selftest else run_ui(a.fullscreen, a.screenshot))
