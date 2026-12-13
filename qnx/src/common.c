/*
 * Shared helpers + the small ECU framework (channel, heartbeat, serve loop).
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sched.h>
#include <signal.h>
#include <sys/siginfo.h>
#include <sys/syspage.h>
#include "vehicle.h"

const char *const ecu_proc_name[ECU_COUNT] = {
    "sensor_ecu", "brake_ecu", "steering_ecu", "powertrain_ecu"
};
const char *const ecu_chan_name[ECU_COUNT] = {
    "sensor", "brake", "steering", "powertrain"
};

const char *mode_name(uint32_t mode)
{
    switch (mode) {
    case MODE_NORMAL:     return "NORMAL";
    case MODE_LIMP:       return "LIMP";
    case MODE_RECOVERING: return "RECOVERING";
    default:              return "?";
    }
}

uint64_t now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

double cycles_to_us(uint64_t cycles)
{
    return (double)cycles * 1e6 / (double)SYSPAGE_ENTRY(qtime)->cycles_per_sec;
}

/* One write() per line so concurrent processes do not interleave mid-line. */
void vlog(const char *who, const char *fmt, ...)
{
    static int fd = -1;
    char line[320];
    int n;
    va_list ap;

    if (fd < 0) {
        signal(SIGPIPE, SIG_IGN);   /* stderr may be a closed ssh session */
        const char *path = getenv("VEHICLE_LOG");
        fd = open(path ? path : "/tmp/vehicle.log",
                  O_WRONLY | O_CREAT | O_APPEND, 0644);
    }
    uint64_t t = now_ns();
    n = snprintf(line, sizeof line, "[%9.3f] %-14s ",
                 (double)t / 1e9, who);
    va_start(ap, fmt);
    n += vsnprintf(line + n, sizeof line - (size_t)n - 2, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof line - 2) n = (int)sizeof line - 2;
    line[n++] = '\n';
    if (fd >= 0) write(fd, line, (size_t)n);
    write(STDERR_FILENO, line, (size_t)n);
}

int set_fifo_prio(int prio)
{
    struct sched_param sp;
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = prio;
    return pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
}

/* ------------------------------------------------------------------------- */
/* ECU framework                                                             */
/* ------------------------------------------------------------------------- */

void ecu_start(ecu_t *e, int id, int prio)
{
    memset(e, 0, sizeof *e);
    e->id = id;
    e->name = ecu_chan_name[id];
    e->prio = prio;
    e->sup_coid = -1;
    e->mode = MODE_NORMAL;

    int rc = set_fifo_prio(prio);
    if (rc != 0)
        vlog(ecu_proc_name[id], "WARN: cannot set SCHED_FIFO %d: %s",
             prio, strerror(rc));

    /* Registers /dev/name/local/<name>; clients find us with name_open(). */
    e->att = name_attach(NULL, e->name, 0);
    if (!e->att) {
        vlog(ecu_proc_name[id], "FATAL: name_attach(%s): %s",
             e->name, strerror(errno));
        exit(1);
    }

    /* Heartbeat: a timer pulses *our own* channel; the serve loop turns each
     * tick into a pulse to the supervisor.  A hung loop => no heartbeats. */
    e->self_coid = ConnectAttach(0, 0, e->att->chid, _NTO_SIDE_CHANNEL, 0);
    struct sigevent ev;
    SIGEV_PULSE_INIT(&ev, e->self_coid, SIGEV_PULSE_PRIO_INHERIT,
                     PULSE_HB_TICK, 0);
    timer_t tid;
    if (timer_create(CLOCK_MONOTONIC, &ev, &tid) == -1) {
        vlog(ecu_proc_name[id], "FATAL: timer_create: %s", strerror(errno));
        exit(1);
    }
    struct itimerspec it;
    it.it_value.tv_sec = 0;    it.it_value.tv_nsec = HB_PERIOD_NS;
    it.it_interval.tv_sec = 0; it.it_interval.tv_nsec = HB_PERIOD_NS;
    timer_settime(tid, 0, &it, NULL);

    vlog(ecu_proc_name[id], "started pid=%d chan=%s prio=%d (FIFO)",
         getpid(), e->name, prio);
}

void ecu_handle_pulse(ecu_t *e, const struct _pulse *p)
{
    switch (p->code) {
    case PULSE_HB_TICK:
        if (e->sup_coid < 0)
            e->sup_coid = name_open(SUPERVISOR_CHAN, 0);
        if (e->sup_coid >= 0 &&
            MsgSendPulse(e->sup_coid, e->prio, PULSE_HB,
                         ((int)getpid() << 8) | e->id) == -1) {
            name_close(e->sup_coid);
            e->sup_coid = -1;
        }
        break;
    case PULSE_MODE:
        e->mode = (uint32_t)p->value.sival_int;
        vlog(ecu_proc_name[e->id], "mode -> %s", mode_name(e->mode));
        break;
    default:
        break;
    }
}

void ecu_serve(ecu_t *e, decide_fn decide, uint32_t deadline_us)
{
    union {
        uint16_t type;
        struct _pulse pulse;
        ecu_req_t req;
    } m;
    uint32_t misses = 0;

    for (;;) {
        int rcvid = MsgReceive(e->att->chid, &m, sizeof m, NULL);
        if (rcvid == -1) {
            if (errno != EINTR)
                vlog(ecu_proc_name[e->id], "MsgReceive: %s", strerror(errno));
            continue;
        }
        if (rcvid == 0) {                       /* pulse */
            ecu_handle_pulse(e, &m.pulse);
            continue;
        }
        if (m.type == _IO_CONNECT) {            /* from name_open() */
            MsgReply(rcvid, EOK, NULL, 0);
            continue;
        }
        if (m.type != MSG_REQ) {
            MsgError(rcvid, ENOSYS);
            continue;
        }

        ecu_rep_t rep;
        rep.out = decide(&m.req, e->mode);
        uint64_t lat = (now_ns() - m.req.t_stamp_ns) / 1000;
        rep.latency_us = (uint32_t)lat;
        rep.missed = lat > deadline_us;
        if (rep.missed) {
            misses++;
            if (misses <= 20 || misses % 100 == 0)
                vlog(ecu_proc_name[e->id],
                     "DEADLINE MISS %llu us > %u us (seq=%u, total=%u)",
                     (unsigned long long)lat, deadline_us, m.req.seq, misses);
        }
        MsgReply(rcvid, EOK, &rep, sizeof rep);
    }
}
