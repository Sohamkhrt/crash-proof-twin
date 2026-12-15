/* Supervisor / watchdog: spawns the ECUs, watches their heartbeats, restarts a dead or hung ECU
 * and publishes the vehicle's degradation mode. SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <libgen.h>
#include <sched.h>
#include <signal.h>
#include <spawn.h>
#include <stdlib.h>
#include <sys/select.h>
#include <sys/wait.h>
#include <unistd.h>
#include "ecu.h"

extern char **environ;
/* per-ECU heartbeat timeout: ~8x the heartbeat interval (fast control ECUs beat every 20 ms, the 50 ms gateway every 50 ms) */
static const uint64_t hb_timeout_ns[ECU_COUNT] = { 100000000ULL, 100000000ULL, 100000000ULL, 200000000ULL };
#define RESTART_DELAY_NS 20000000ULL
static const char *const names[ECU_COUNT] = { "engine_ecu", "abs_ecu", "tc_ecu", "gateway_ecu" };

struct proc { pid_t pid; uint64_t last_hb, down_at, spawned_at; int up; };

static void spawn_ecu(struct proc *p, int i, const char *dir)
{
    char path[256];
    char *argv[2];
    snprintf(path, sizeof path, "%s/%s", dir, names[i]);
    argv[0] = path; argv[1] = NULL;
    if (posix_spawn(&p->pid, path, NULL, NULL, argv, environ) != 0) { vlog("supervisor", "spawn %s failed", names[i]); p->pid = 0; }
    p->spawned_at = now_ns(); p->last_hb = p->spawned_at;
}

static void event(int bus, int ecu, int ev, int detail)
{
    uint8_t d[4]; uint16_t v = u16c((uint32_t)detail);
    d[0] = (uint8_t)ecu; d[1] = (uint8_t)ev; memcpy(d + 2, &v, 2);
    bus_send(bus, CAN_FAULT_EVENT, d, 4);
}

int main(int argc, char **argv)
{
    char dir[200];
    struct proc p[ECU_COUNT];
    struct sched_param sp = { .sched_priority = 61 };
    int bus = bus_open(NODE_SUPV), i, restarts = 0;
    uint64_t last_status = 0, last_restart = 0, prev_loop = now_ns();
    struct can_frame f;
    (void)argc;
    strncpy(dir, argv[0], sizeof dir - 1); dir[sizeof dir - 1] = 0;
    memmove(dir, dirname(dir), strlen(dirname(dir)) + 1);
    if (sched_setscheduler(0, SCHED_FIFO, &sp) != 0) vlog("supervisor", "warning: no SCHED_FIFO");
    signal(SIGCHLD, SIG_DFL);
    memset(p, 0, sizeof p);
    for (i = 0; i < ECU_COUNT; i++) { spawn_ecu(&p[i], i, dir); p[i].up = 1; }
    vlog("supervisor", "watchdog up, timeout %llu ms, %d ECUs spawned", (unsigned long long)(hb_timeout_ns[0] / 1000000), ECU_COUNT);
    for (;;) {
        fd_set rs; struct timeval tv = { 0, 10000 };
        uint64_t now;
        uint8_t alive = 0, st[4], mode;
        FD_ZERO(&rs); FD_SET(bus, &rs);
        select(bus + 1, &rs, NULL, NULL, &tv);
        now = now_ns();
        if (now - prev_loop > 60000000ULL) {      /* supervisor itself was starved (VM/host stall): do not blame the ECUs */
            for (i = 0; i < ECU_COUNT; i++) if (p[i].up) p[i].last_hb = now;
            vlog("supervisor", "scheduling stall %llu ms - heartbeat clocks re-armed", (unsigned long long)((now - prev_loop) / 1000000));
        }
        prev_loop = now;
        while (bus_recv(bus, &f))
            if (f.id >= CAN_HEARTBEAT && f.id < CAN_HEARTBEAT + ECU_COUNT) {
                struct proc *e = &p[f.id - CAN_HEARTBEAT];
                e->last_hb = now;
                if (!e->up) {
                    e->up = 1;
                    event(bus, (int)(f.id - CAN_HEARTBEAT), EV_RESTARTED, (int)((now - e->down_at) / 1000000));
                    vlog("supervisor", "%s recovered after %llu ms", names[f.id - CAN_HEARTBEAT], (unsigned long long)((now - e->down_at) / 1000000));
                    last_restart = now;
                }
            }
        for (i = 0; i < ECU_COUNT; i++) {
            int status;
            struct proc *e = &p[i];
            if (e->pid > 0 && waitpid(e->pid, &status, WNOHANG) == e->pid) e->pid = 0;      /* reap crashed ECU */
            if (e->up && now - e->last_hb > hb_timeout_ns[i]) {                                 /* missed heartbeats */
                e->up = 0; e->down_at = now;
                vlog("supervisor", "%s DOWN (no heartbeat %llu ms)%s", names[i], (unsigned long long)((now - e->last_hb) / 1000000), e->pid ? " - hung, killing" : " - process gone");
                event(bus, i, EV_DOWN, 0);
                if (e->pid > 0) { kill(e->pid, SIGKILL); waitpid(e->pid, &status, 0); e->pid = 0; }
            }
            if (!e->up && e->pid == 0 && now - e->down_at > RESTART_DELAY_NS) {
                restarts++;
                spawn_ecu(e, i, dir);
                vlog("supervisor", "%s respawned (restart #%d)", names[i], restarts);
            }
            if (e->up) alive |= (uint8_t)(1u << i);
        }
        if (now - last_status > 50000000ULL) {
            last_status = now;
            if (!(alive & 1) || !(alive & 4)) mode = MODE_SAFE;                  /* engine or TC lost */
            else if (alive != 0x0F) mode = MODE_DEGRADED;                        /* ABS or gateway lost */
            else if (last_restart && now - last_restart < 1500000000ULL) mode = MODE_RECOVERING;
            else mode = MODE_NORMAL;
            st[0] = alive; st[1] = mode; st[2] = (uint8_t)restarts;
            bus_send(bus, CAN_SUPV_STATUS, st, 3);
        }
    }
}
