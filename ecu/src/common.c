/* Shared ECU framework: bus access, fixed-period real-time loop, jitter statistics, fault injection.
 * SPDX-License-Identifier: Apache-2.0 */
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <signal.h>
#include <stdarg.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include "ecu.h"

uint64_t now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

void vlog(const char *who, const char *fmt, ...)
{
    char line[256];
    int n = snprintf(line, sizeof line, "[%8.3f] %-11s ", now_ns() / 1e9, who);
    va_list ap;
    va_start(ap, fmt);
    n += vsnprintf(line + n, sizeof line - n - 2, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof line - 2) n = sizeof line - 2;
    line[n++] = '\n';
    if (write(1, line, n) < 0) { /* stdout gone: ignore */ }
}

static struct sockaddr_in loop_addr(int port)
{
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    return a;
}

int bus_open(int node)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0), one = 1;
    struct sockaddr_in a = loop_addr(BUS_NODE_BASE + node);
    if (fd < 0) { perror("socket"); exit(1); }
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    if (bind(fd, (struct sockaddr *)&a, sizeof a) < 0) { perror("bus bind"); exit(1); }
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    return fd;
}

void bus_send(int fd, uint32_t id, const void *data, int len)
{
    struct can_frame f;
    struct sockaddr_in hub = loop_addr(BUS_HUB_PORT);
    memset(&f, 0, sizeof f);
    f.id = id;
    f.len = (uint32_t)(len > 8 ? 8 : len);
    f.ts_us = now_ns() / 1000;
    memcpy(f.data, data, f.len);
    sendto(fd, &f, sizeof f, 0, (struct sockaddr *)&hub, sizeof hub);
}

int bus_recv(int fd, struct can_frame *f)
{
    return recv(fd, f, sizeof *f, 0) == (ssize_t)sizeof *f;
}

void rt_init(struct rt_loop *L, const char *name, int ecu, uint32_t period_us, int prio, int bus_fd)
{
    struct sched_param sp;
    memset(L, 0, sizeof *L);
    L->name = name; L->ecu = ecu; L->period_us = period_us; L->bus = bus_fd;
    L->hb_div = period_us >= 20000 ? 1 : 20000 / period_us;
    sp.sched_priority = prio;
    if (sched_setscheduler(0, SCHED_FIFO, &sp) != 0)
        vlog(name, "warning: SCHED_FIFO prio %d not granted (%s)", prio, strerror(errno));
    signal(SIGPIPE, SIG_IGN);
    L->logf = fopen("/tmp/ecu_timing.csv", "a");
    if (L->logf) setvbuf(L->logf, NULL, _IOLBF, 0);
    L->wake_ns = L->prev_wake_ns = L->win_start_ns = L->last_log_ns = now_ns();
    L->next_ns = L->wake_ns + (uint64_t)period_us * 1000;
    vlog(name, "started: period %u us, SCHED_FIFO prio %d, pid %d", period_us, prio, (int)getpid());
}

static void report(struct rt_loop *L, uint64_t now)
{
    uint8_t a[8], b[8];
    uint16_t v;
    struct rt_stats s;
    s.period_us = L->period_us;
    s.avg_jit_us = L->n ? (uint32_t)(L->jit_sum / L->n) : 0;
    s.max_jit_us = (uint32_t)L->jit_max;
    s.misses = (uint32_t)L->misses;
    s.max_lat_us = (uint32_t)L->lat_max;
    s.max_exec_us = (uint32_t)L->exec_max;
    s.cycles = (uint32_t)L->total;
    L->last = s;
    v = u16c(s.period_us);   memcpy(a, &v, 2);
    v = u16c(s.avg_jit_us);  memcpy(a + 2, &v, 2);
    v = u16c(s.max_jit_us);  memcpy(a + 4, &v, 2);
    v = u16c(s.misses);      memcpy(a + 6, &v, 2);
    bus_send(L->bus, CAN_TIMING_A + L->ecu, a, 8);
    v = u16c(s.max_lat_us);  memcpy(b, &v, 2);
    v = u16c(s.max_exec_us); memcpy(b + 2, &v, 2);
    memcpy(b + 4, &s.cycles, 4);
    bus_send(L->bus, CAN_TIMING_B + L->ecu, b, 8);
    if (L->logf && now - L->last_log_ns >= 1000000000ULL) {
        fprintf(L->logf, "%.3f,%s,%u,%u,%u,%u,%u,%u\n", now / 1e9, L->name, s.period_us, s.avg_jit_us,
                s.max_jit_us, s.max_lat_us, s.max_exec_us, s.misses);
        L->last_log_ns = now;
    }
    L->n = L->jit_sum = L->jit_max = L->lat_max = L->exec_max = L->misses = 0;
    L->win_start_ns = now;
}

void rt_wait(struct rt_loop *L)
{
    uint64_t now = now_ns();
    uint64_t exec_us = (now - L->wake_ns) / 1000;
    struct timespec ts;
    int64_t interval_us, dev;
    uint64_t period_ns = (uint64_t)L->period_us * 1000;

    if (exec_us > L->exec_max) L->exec_max = exec_us;
    if (L->inject_delay_us && now >= L->inject_until_ns) {
        L->inject_delay_us = 0;
        vlog(L->name, "injected delay expired");
    }
    if (L->inject_delay_us) {                       /* simulated stall: ECU stops meeting its deadline */
        ts.tv_sec = 0; ts.tv_nsec = (long)L->inject_delay_us * 1000;
        nanosleep(&ts, NULL);
        now = now_ns();
    }
    if (++L->hb_ctr >= L->hb_div) {
        L->hb_ctr = 0;
        L->hb_seq++;
        bus_send(L->bus, CAN_HEARTBEAT + L->ecu, &L->hb_seq, 4);
    }
    L->next_ns += period_ns;
    if (now > L->next_ns) {                         /* deadline overrun: count, skip lost cycles */
        L->misses++;
        L->next_ns += ((now - L->next_ns) / period_ns + 1) * period_ns;
    }
    ts.tv_sec = (time_t)(L->next_ns / 1000000000ULL);
    ts.tv_nsec = (long)(L->next_ns % 1000000000ULL);
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR) { }

    L->wake_ns = now_ns();
    interval_us = (int64_t)(L->wake_ns - L->prev_wake_ns) / 1000;
    L->prev_wake_ns = L->wake_ns;
    dev = interval_us - (int64_t)L->period_us;
    if (dev < 0) dev = -dev;
    L->jit_sum += (uint64_t)dev;
    if ((uint64_t)dev > L->jit_max) L->jit_max = (uint64_t)dev;
    {
        uint64_t lat = (L->wake_ns - L->next_ns) / 1000;
        if (lat > L->lat_max) L->lat_max = lat;
    }
    L->n++; L->total++;
    if (L->wake_ns - L->win_start_ns >= 500000000ULL) report(L, L->wake_ns);
}

int rt_filter(struct rt_loop *L, const struct can_frame *f)
{
    if (f->id != CAN_FAULT_CMD) return 0;
    if (f->data[0] != (uint8_t)L->ecu) return 1;
    switch (f->data[1]) {
    case FAULT_KILL:
        vlog(L->name, "FAULT INJECTION: simulated crash");
        _exit(86);
    case FAULT_DELAY: {
        uint16_t ms;
        memcpy(&ms, f->data + 2, 2);
        L->inject_delay_us = (uint32_t)ms * 1000;
        L->inject_until_ns = now_ns() + 4000000000ULL;
        vlog(L->name, "FAULT INJECTION: +%u ms stall per cycle for 4 s", ms);
        break; }
    default:
        L->inject_delay_us = 0;
    }
    return 1;
}
