/*
 * sensor_ecu - receives wheel speed / steering / obstacle distance from the
 * host over UDP (or generates them with -synthetic) and forwards each sample
 * to the brake, steering and powertrain ECUs with native QNX message passing
 * (MsgSend).  If an ECU is unreachable it falls back to a conservative local
 * decision, keeps retrying name_open(), and reconnects when the supervisor has
 * respawned the ECU.  Actuation results go back to the host over UDP.
 *
 * Two threads: the main thread serves the ECU channel (heartbeat + mode
 * pulses); the worker thread runs the sample pipeline.
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include "vehicle.h"

#define CALL_TIMEOUT_NS   15000000ULL   /* never block forever on a hung ECU */
#define RETRY_NS          20000000ULL
#define STATS_PERIOD_NS   100000000ULL

static ecu_t g_ecu;
static int g_synthetic;
static int g_udp = -1;
static struct sockaddr_in g_host;

/* Worker-thread state: connections to the other ECUs. */
static int      g_coid[ECU_COUNT] = { -1, -1, -1, -1 };
static uint64_t g_retry_at[ECU_COUNT];
static int      g_stats_coid = -1;

typedef struct {
    uint64_t sum;
    uint32_t n, last, max;
    uint32_t count, misses, fallbacks;       /* cumulative */
} acc_t;
static acc_t g_acc[ECU_COUNT];

static void acc_add(int i, uint32_t us)
{
    acc_t *a = &g_acc[i];
    a->sum += us; a->n++; a->last = us; a->count++;
    if (us > a->max) a->max = us;
}

/* One request/reply round trip.  Returns 0 on success, -1 on any failure. */
static int call_ecu(int idx, ecu_req_t *rq, ecu_rep_t *rp)
{
    uint64_t t = now_ns();

    if (g_coid[idx] < 0) {
        if (t < g_retry_at[idx]) return -1;
        g_coid[idx] = name_open(ecu_chan_name[idx], 0);
        if (g_coid[idx] < 0) { g_retry_at[idx] = t + RETRY_NS; return -1; }
        vlog("sensor_ecu", "connected to %s", ecu_chan_name[idx]);
    }

    rq->t_stamp_ns = now_ns();
    uint64_t to = CALL_TIMEOUT_NS;
    TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY,
                 NULL, &to, NULL);
    if (MsgSend(g_coid[idx], rq, sizeof *rq, rp, sizeof *rp) == -1) {
        int err = errno;
        vlog("sensor_ecu", "MsgSend(%s) failed: %s -> fallback",
             ecu_chan_name[idx], strerror(err));
        if (err != ETIMEDOUT) {
            name_close(g_coid[idx]);
            g_coid[idx] = -1;
            g_retry_at[idx] = now_ns() + RETRY_NS;
        }
        return -1;
    }
    return 0;
}

static void push_stats(void)
{
    stats_msg_t sm;
    memset(&sm, 0, sizeof sm);
    sm.type = MSG_STATS;
    for (int i = 0; i < ECU_COUNT; i++) {
        acc_t *a = &g_acc[i];
        sm.lat[i].last_us = a->last;
        sm.lat[i].avg_us = a->n ? (uint32_t)(a->sum / a->n) : 0;
        sm.lat[i].max_us = a->max;
        sm.lat[i].count = a->count;
        sm.lat[i].misses = a->misses;
        sm.lat[i].fallbacks = a->fallbacks;
        a->sum = 0; a->n = 0; a->max = 0;     /* new window */
    }
    if (g_stats_coid < 0)
        g_stats_coid = name_open(SUPERVISOR_CHAN, 0);
    if (g_stats_coid < 0) return;
    uint64_t to = CALL_TIMEOUT_NS;
    TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY,
                 NULL, &to, NULL);
    if (MsgSend(g_stats_coid, &sm, sizeof sm, NULL, 0) == -1) {
        name_close(g_stats_coid);
        g_stats_coid = -1;
    }
}

static void process_sample(const sensor_pkt_t *s)
{
    uint64_t t0 = now_ns();
    ecu_req_t rq;
    ecu_rep_t rp;
    float out[ECU_COUNT] = { 0 };
    int fb_brake = 0;
    static const int order[3] = { ECU_BRAKE, ECU_STEERING, ECU_POWERTRAIN };
    uint32_t brake_lat = 0;

    memset(&rq, 0, sizeof rq);
    rq.type = MSG_REQ;
    rq.seq = s->seq;
    rq.speed = s->speed;
    rq.steer_cmd = s->steer_cmd;
    rq.throttle_cmd = s->throttle_cmd;
    rq.brake_pedal = s->brake_pedal;
    rq.obstacle_dist = s->obstacle_dist;
    rq.mode = g_ecu.mode;

    for (int k = 0; k < 3; k++) {
        int i = order[k];
        uint64_t a = now_ns();
        if (call_ecu(i, &rq, &rp) == 0) {
            out[i] = rp.out;
            if (rp.missed) g_acc[i].misses++;
            if (i == ECU_BRAKE) brake_lat = rp.latency_us;
            acc_add(i, (uint32_t)((now_ns() - a) / 1000));
        } else {
            /* Fail-safe local decisions while the ECU is down. */
            g_acc[i].fallbacks++;
            if (i == ECU_BRAKE) {
                fb_brake = 1;
                out[i] = s->speed > LIMP_SPEED_MPS ? 0.5f : s->brake_pedal;
                if (out[i] < s->brake_pedal) out[i] = s->brake_pedal;
            } else if (i == ECU_STEERING) {
                out[i] = s->steer_cmd > 0.2f ? 0.2f :
                         (s->steer_cmd < -0.2f ? -0.2f : s->steer_cmd);
            } else {
                out[i] = 0.0f;                 /* coast */
            }
        }
    }
    acc_add(ECU_SENSOR, (uint32_t)((now_ns() - t0) / 1000));

    act_pkt_t act;
    memset(&act, 0, sizeof act);
    act.magic = MAGIC_ACT;
    act.seq = s->seq;
    act.brake = out[ECU_BRAKE];
    act.steer = out[ECU_STEERING];
    act.throttle = out[ECU_POWERTRAIN];
    act.mode = (uint8_t)g_ecu.mode;
    act.hazard = g_ecu.mode == MODE_LIMP;
    act.brake_fallback = (uint8_t)fb_brake;
    act.brake_lat_us = brake_lat;
    if (g_udp >= 0)
        sendto(g_udp, &act, sizeof act, 0,
               (struct sockaddr *)&g_host, sizeof g_host);
}

static void *worker(void *arg)
{
    (void)arg;
    set_fifo_prio(PRIO_SENSOR);
    uint64_t next_stats = now_ns() + STATS_PERIOD_NS;
    uint32_t seq = 0;

    if (g_synthetic) {
        uint64_t t_next = now_ns();
        for (;;) {
            double t = (double)(now_ns()) / 1e9;
            sensor_pkt_t s = {
                .magic = MAGIC_SEN, .seq = seq++,
                .speed = (float)(14.0 + 8.0 * sin(t * 0.4)),
                .steer_cmd = (float)(0.3 * sin(t * 0.7)),
                .throttle_cmd = 0.5f, .brake_pedal = 0.0f,
                .obstacle_dist = (float)(40.0 + 35.0 * sin(t * 0.25 + 1.0)),
            };
            process_sample(&s);
            if (now_ns() >= next_stats) { push_stats(); next_stats += STATS_PERIOD_NS; }
            t_next += 10000000ULL;
            struct timespec ts = { (time_t)(t_next / 1000000000ULL),
                                   (long)(t_next % 1000000000ULL) };
            clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL);
        }
    }

    for (;;) {
        sensor_pkt_t s;
        ssize_t n = recvfrom(g_udp, &s, sizeof s, 0, NULL, NULL);
        if (n == (ssize_t)sizeof s && s.magic == MAGIC_SEN)
            process_sample(&s);
        if (now_ns() >= next_stats) { push_stats(); next_stats = now_ns() + STATS_PERIOD_NS; }
    }
    return NULL;
}

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "-synthetic")) g_synthetic = 1;

    ecu_start(&g_ecu, ECU_SENSOR, PRIO_SENSOR);

    g_udp = socket(AF_INET, SOCK_DGRAM, 0);
    if (g_udp < 0) { vlog("sensor_ecu", "FATAL: socket: %s", strerror(errno)); return 1; }
    if (!g_synthetic) {
        struct sockaddr_in me;
        memset(&me, 0, sizeof me);
        me.sin_family = AF_INET;
        me.sin_addr.s_addr = htonl(INADDR_ANY);
        me.sin_port = htons(HOST_SENSOR_PORT);
        if (bind(g_udp, (struct sockaddr *)&me, sizeof me) < 0) {
            vlog("sensor_ecu", "FATAL: bind %d: %s", HOST_SENSOR_PORT, strerror(errno));
            return 1;
        }
        struct timeval tv = { 0, 100000 };   /* wake every 100 ms for stats */
        setsockopt(g_udp, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    }
    memset(&g_host, 0, sizeof g_host);
    g_host.sin_family = AF_INET;
    g_host.sin_port = htons(HOST_STATE_PORT);
    inet_pton(AF_INET, HOST_STATE_ADDR, &g_host.sin_addr);

    pthread_t th;
    pthread_create(&th, NULL, worker, NULL);
    vlog("sensor_ecu", "input: %s", g_synthetic ? "synthetic" : "UDP :5005");

    /* Main thread: heartbeat + mode pulses (+ name_open connect messages). */
    union { uint16_t type; struct _pulse pulse; } m;
    for (;;) {
        int rcvid = MsgReceive(g_ecu.att->chid, &m, sizeof m, NULL);
        if (rcvid == -1) continue;
        if (rcvid == 0) { ecu_handle_pulse(&g_ecu, &m.pulse); continue; }
        if (m.type == _IO_CONNECT) { MsgReply(rcvid, EOK, NULL, 0); continue; }
        MsgError(rcvid, ENOSYS);
    }
}
