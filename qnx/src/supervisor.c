/*
 * supervisor - spawns the ECUs, watches their heartbeat pulses, and on a crash
 * or hang commands LIMP mode immediately, respawns the ECU, and returns to
 * NORMAL once it is healthy again.  Recovery time is measured in microseconds
 * with ClockCycles().  Also hosts the /dev/vehicle resource manager (see
 * vehicle_rm.c) and streams state to the host over UDP.
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include "vehicle.h"

extern char **environ;

static vstate_t vs;
static int g_chid, g_self_coid;
static int g_synthetic;
static char g_bindir[256] = "/data/vehicle";
static const int g_prio[ECU_COUNT] = { PRIO_SENSOR, PRIO_BRAKE, PRIO_STEERING, PRIO_POWERTRAIN };

#define LOCK()   pthread_mutex_lock(&vs.mu)
#define UNLOCK() pthread_mutex_unlock(&vs.mu)

/* ---- Process management ------------------------------------------------- */

static int spawn_ecu(int i)
{
    char path[320];
    snprintf(path, sizeof path, "%s/%s", g_bindir, ecu_proc_name[i]);

    /* Start the child already running SCHED_FIFO at its priority. */
    posix_spawnattr_t at;
    struct sched_param sp;
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = g_prio[i];
    posix_spawnattr_init(&at);
    posix_spawnattr_setschedpolicy(&at, SCHED_FIFO);
    posix_spawnattr_setschedparam(&at, &sp);
    posix_spawnattr_setflags(&at, POSIX_SPAWN_SETSCHEDULER | POSIX_SPAWN_SETSCHEDPARAM);

    char *argv[3] = { path, NULL, NULL };
    if (i == ECU_SENSOR && g_synthetic) argv[1] = "-synthetic";

    pid_t pid;
    int rc = posix_spawn(&pid, path, NULL, &at, argv, environ);
    posix_spawnattr_destroy(&at);
    if (rc != 0) {
        vlog("supervisor", "FATAL: posix_spawn(%s): %s", path, strerror(rc));
        return -1;
    }
    vs.ecu[i].pid = pid;
    vs.ecu[i].state = ST_STARTING;
    vs.ecu[i].last_hb_ns = now_ns();
    return 0;
}

/* Reaps children; reports each death to the main loop as a pulse. */
static void *reaper(void *arg)
{
    (void)arg;
    set_fifo_prio(PRIO_SUPERVISOR);
    for (;;) {
        int st = 0;
        pid_t p = waitpid(-1, &st, 0);
        if (p < 0) {
            if (errno == ECHILD) usleep(50000);
            continue;
        }
        uint64_t cyc = ClockCycles();            /* detection timestamp */
        int idx = -1;
        LOCK();
        for (int i = 0; i < ECU_COUNT; i++)
            if (vs.ecu[i].pid == p) { idx = i; vs.ecu[i].pid = 0; vs.ecu[i].t_detect_cyc = cyc; }
        UNLOCK();
        if (idx >= 0) {
            vlog("supervisor", "DETECT %s pid=%d died (%s %d)", ecu_proc_name[idx], p,
                 WIFSIGNALED(st) ? "signal" : "exit",
                 WIFSIGNALED(st) ? WTERMSIG(st) : WEXITSTATUS(st));
            MsgSendPulse(g_self_coid, PRIO_SUPERVISOR, PULSE_CHILD_DEAD, idx);
        }
    }
    return NULL;
}

/* ---- Mode state machine (call with the lock held) ------------------------ */

static uint64_t g_recover_until;

static void broadcast_mode(void)
{
    for (int i = 0; i < ECU_COUNT; i++)
        if (vs.ecu[i].coid >= 0)
            MsgSendPulse(vs.ecu[i].coid, PRIO_SUPERVISOR, PULSE_MODE, (int)vs.mode);
}

static void set_mode(uint32_t m)
{
    if (m == vs.mode) return;
    vlog("supervisor", "MODE %s -> %s", mode_name(vs.mode), mode_name(m));
    vs.mode = m;
    broadcast_mode();
}

static void recompute_mode(void)
{
    int fault = 0;
    for (int i = 0; i < ECU_COUNT; i++)
        if (vs.ecu[i].state != ST_UP && vs.ecu[i].ever_up) fault = 1;

    uint64_t t = now_ns();
    if (vs.forced || fault) {
        set_mode(MODE_LIMP);
        g_recover_until = 0;
    } else if (vs.mode == MODE_LIMP) {
        set_mode(MODE_RECOVERING);
        g_recover_until = t + RECOVER_HOLD_NS;
    } else if (vs.mode == MODE_RECOVERING && t >= g_recover_until) {
        set_mode(MODE_NORMAL);
    }
}

/* ---- Event handlers -------------------------------------------------------- */

static void on_child_dead(int i)
{
    LOCK();
    vs.ecu[i].state = ST_DOWN;
    if (vs.ecu[i].coid >= 0) { name_close(vs.ecu[i].coid); vs.ecu[i].coid = -1; }

    uint32_t before = vs.mode;
    recompute_mode();                         /* -> LIMP, broadcast to the rest */
    if (before != MODE_LIMP && vs.mode == MODE_LIMP) {
        vs.last_limp_cmd_us = (uint32_t)cycles_to_us(ClockCycles() - vs.ecu[i].t_detect_cyc);
        vlog("supervisor", "SAFE STATE commanded %u us after detection", vs.last_limp_cmd_us);
    }

    if (spawn_ecu(i) == 0) {
        vs.ecu[i].restarts++;
        vlog("supervisor", "RESPAWN %s pid=%d (restart #%u)", ecu_proc_name[i],
             vs.ecu[i].pid, vs.ecu[i].restarts);
    }
    UNLOCK();
}

static void on_heartbeat(int value)
{
    int i = value & 0xff;
    unsigned pidtag = (unsigned)value >> 8;
    if (i < 0 || i >= ECU_COUNT) return;

    LOCK();
    if (vs.ecu[i].state != ST_DOWN &&
        pidtag == ((unsigned)vs.ecu[i].pid & 0xffffffu)) {  /* ignore stale */
        vs.ecu[i].last_hb_ns = now_ns();
        if (vs.ecu[i].state == ST_STARTING) {
            vs.ecu[i].state = ST_UP;
            vs.ecu[i].coid = name_open(ecu_chan_name[i], 0);
            if (vs.ecu[i].ever_up) {
                vs.last_recovery_us = (uint32_t)cycles_to_us(ClockCycles() - vs.ecu[i].t_detect_cyc);
                vlog("supervisor", "UP %s pid=%d RECOVERY %u us (detect -> first heartbeat)",
                     ecu_proc_name[i], vs.ecu[i].pid, vs.last_recovery_us);
            } else {
                vlog("supervisor", "UP %s pid=%d", ecu_proc_name[i], vs.ecu[i].pid);
            }
            vs.ecu[i].ever_up = 1;
            if (vs.ecu[i].coid >= 0)          /* tell the newcomer the mode */
                MsgSendPulse(vs.ecu[i].coid, PRIO_SUPERVISOR, PULSE_MODE, (int)vs.mode);
            recompute_mode();
        }
    }
    UNLOCK();
}

static int g_udp = -1;
static struct sockaddr_in g_host;

static void send_status(void)
{
    status_pkt_t p;
    memset(&p, 0, sizeof p);
    p.magic = MAGIC_STA;
    p.uptime_ms = (uint32_t)((now_ns() - vs.t_start_ns) / 1000000ULL);
    p.mode = (uint8_t)vs.mode;
    p.forced = (uint8_t)vs.forced;
    for (int i = 0; i < ECU_COUNT; i++) {
        p.ecu_state[i] = (uint8_t)vs.ecu[i].state;
        p.restarts[i] = vs.ecu[i].restarts;
        p.last_us[i] = vs.ecu[i].lat.last_us;
        p.avg_us[i] = vs.ecu[i].lat.avg_us;
        p.max_us[i] = vs.ecu[i].lat.max_us;
        p.misses[i] = vs.ecu[i].lat.misses;
    }
    p.last_recovery_us = vs.last_recovery_us;
    p.last_limp_cmd_us = vs.last_limp_cmd_us;
    sendto(g_udp, &p, sizeof p, 0, (struct sockaddr *)&g_host, sizeof g_host);
}

static void on_tick(void)
{
    static unsigned n;
    uint64_t t = now_ns();
    LOCK();
    for (int i = 0; i < ECU_COUNT; i++) {
        if (vs.ecu[i].state == ST_UP && t - vs.ecu[i].last_hb_ns > HB_TIMEOUT_NS) {
            vlog("supervisor", "HANG %s pid=%d: no heartbeat for %llu ms -> SIGKILL",
                 ecu_proc_name[i], vs.ecu[i].pid,
                 (unsigned long long)((t - vs.ecu[i].last_hb_ns) / 1000000ULL));
            vs.ecu[i].last_hb_ns = t;
            kill(vs.ecu[i].pid, SIGKILL);     /* reaper then reports the death */
        }
    }
    recompute_mode();
    if (++n % 5 == 0) send_status();          /* 20 Hz */
    UNLOCK();
}

static void on_stats(const stats_msg_t *sm)
{
    LOCK();
    for (int i = 0; i < ECU_COUNT; i++) {
        uint32_t cum_max = vs.ecu[i].lat.max_us;
        vs.ecu[i].lat = sm->lat[i];
        if (cum_max > vs.ecu[i].lat.max_us) vs.ecu[i].lat.max_us = cum_max;
    }
    UNLOCK();
}

/* ---- Setup -------------------------------------------------------------------- */

static void find_bindir(void)
{
    int fd = open("/proc/self/exefile", O_RDONLY);
    if (fd < 0) return;
    ssize_t n = read(fd, g_bindir, sizeof g_bindir - 1);
    close(fd);
    if (n <= 0) { strcpy(g_bindir, "/data/vehicle"); return; }
    g_bindir[n] = 0;
    char *slash = strrchr(g_bindir, '/');
    if (slash) *slash = 0;
}

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "-synthetic")) g_synthetic = 1;

    find_bindir();
    pthread_mutex_init(&vs.mu, NULL);
    vs.mode = MODE_NORMAL;
    vs.t_start_ns = now_ns();
    for (int i = 0; i < ECU_COUNT; i++) vs.ecu[i].coid = -1;

    int rc = set_fifo_prio(PRIO_SUPERVISOR);
    if (rc) vlog("supervisor", "WARN: cannot set FIFO %d: %s", PRIO_SUPERVISOR, strerror(rc));

    name_attach_t *att = name_attach(NULL, SUPERVISOR_CHAN, 0);
    if (!att) { vlog("supervisor", "FATAL: name_attach: %s", strerror(errno)); return 1; }
    g_chid = att->chid;
    g_self_coid = ConnectAttach(0, 0, g_chid, _NTO_SIDE_CHANNEL, 0);

    g_udp = socket(AF_INET, SOCK_DGRAM, 0);
    memset(&g_host, 0, sizeof g_host);
    g_host.sin_family = AF_INET;
    g_host.sin_port = htons(HOST_STATE_PORT);
    inet_pton(AF_INET, HOST_STATE_ADDR, &g_host.sin_addr);

    vlog("supervisor", "started pid=%d bindir=%s synthetic=%d", getpid(), g_bindir, g_synthetic);

    pthread_t th;
    pthread_create(&th, NULL, reaper, NULL);

    LOCK();
    for (int i = 0; i < ECU_COUNT; i++) spawn_ecu(i);
    UNLOCK();

    if (vrm_start(&vs, g_self_coid) != 0)
        vlog("supervisor", "WARN: /dev/vehicle resource manager not started");

    struct sigevent ev;
    SIGEV_PULSE_INIT(&ev, g_self_coid, SIGEV_PULSE_PRIO_INHERIT, PULSE_SUP_TICK, 0);
    timer_t tid;
    timer_create(CLOCK_MONOTONIC, &ev, &tid);
    struct itimerspec it;
    it.it_value.tv_sec = 0;    it.it_value.tv_nsec = SUP_TICK_NS;
    it.it_interval.tv_sec = 0; it.it_interval.tv_nsec = SUP_TICK_NS;
    timer_settime(tid, 0, &it, NULL);

    union { uint16_t type; struct _pulse pulse; stats_msg_t stats; } m;
    for (;;) {
        int rcvid = MsgReceive(g_chid, &m, sizeof m, NULL);
        if (rcvid == -1) continue;
        if (rcvid == 0) {
            switch (m.pulse.code) {
            case PULSE_HB:         on_heartbeat(m.pulse.value.sival_int); break;
            case PULSE_SUP_TICK:   on_tick(); break;
            case PULSE_CHILD_DEAD: on_child_dead(m.pulse.value.sival_int); break;
            case PULSE_RECOMPUTE:  LOCK(); recompute_mode(); UNLOCK(); break;
            default: break;
            }
            continue;
        }
        if (m.type == _IO_CONNECT) { MsgReply(rcvid, EOK, NULL, 0); continue; }
        if (m.type == MSG_STATS)   { on_stats(&m.stats); MsgReply(rcvid, EOK, NULL, 0); continue; }
        MsgError(rcvid, ENOSYS);
    }
}
