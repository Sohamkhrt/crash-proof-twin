/*
 * Apex ECU stack - shared definitions: CAN-style bus frames, message IDs, real-time loop.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef ECU_H
#define ECU_H
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* ---- bus nodes (each node owns a fixed UDP port so a respawned process keeps its address) ---- */
enum { ECU_ENGINE = 0, ECU_ABS = 1, ECU_TC = 2, ECU_GATEWAY = 3, ECU_COUNT = 4 };
enum { NODE_VIF = 4, NODE_SUPV = 5, NODE_COUNT = 6 };
#define BUS_HUB_PORT   6000
#define BUS_NODE_BASE  6100        /* node n listens on 127.0.0.1:6100+n */
#define HOST_IN_PORT   5005        /* host -> VM : vehicle state + control      */
#define HOST_TLM_PORT  5006        /* VM -> host : gateway telemetry (JSON)      */
#define HOST_ACT_PORT  5007        /* VM -> host : actuator commands             */
#define HOST_ADDR      "10.0.2.2"  /* QEMU slirp gateway = the host              */

/* ---- CAN-style frame: 11-bit style id, 64-bit send timestamp (us, CLOCK_MONOTONIC), 8 data bytes ---- */
struct can_frame { uint32_t id; uint32_t len; uint64_t ts_us; uint8_t data[8]; };

/* message ids (lower id = higher priority, as on a real CAN bus) */
#define CAN_VEH_STATE   0x100  /* f32 speed m/s | u8 throttle | u8 brake | i16 steer mrad           */
#define CAN_VEH_WHEELS  0x101  /* 4 x i16 wheel spin rate, 0.1 rad/s                                */
#define CAN_VEH_DRIVE   0x102  /* u16 rpm | i8 gear | u8 - | u32 host seq                           */
#define CAN_ENGINE_CMD  0x200  /* u8 throttle scale (255=1.0) | u8 limiter | u16 rpm estimate        */
#define CAN_ABS_CMD     0x210  /* u8 brake scale | u8 active | u8 lock mask                         */
#define CAN_TC_CMD      0x220  /* u8 throttle scale | u8 active | u8 spin mask                      */
#define CAN_HEARTBEAT   0x700  /* +ecu : u32 counter                                                */
#define CAN_TIMING_A    0x7A0  /* +ecu : u16 period | u16 avg jitter | u16 max jitter | u16 misses  */
#define CAN_TIMING_B    0x7B0  /* +ecu : u16 max wake latency | u16 max exec | u32 cycles           */
#define CAN_FAULT_CMD   0x7E0  /* u8 target ecu | u8 kind | u16 delay ms                            */
#define CAN_SUPV_STATUS 0x7E1  /* u8 alive mask | u8 mode | u8 restarts total                       */
#define CAN_FAULT_EVENT 0x7E2  /* u8 ecu | u8 event | u16 detail                                    */

enum { FAULT_CLEAR = 0, FAULT_KILL = 1, FAULT_DELAY = 2 };
enum { EV_DOWN = 1, EV_RESTARTED = 2, EV_INJ_KILL = 3, EV_INJ_DELAY = 4 };
enum { MODE_NORMAL = 0, MODE_DEGRADED = 1, MODE_SAFE = 2, MODE_RECOVERING = 3 };

/* ---- host <-> VM datagrams (little endian, native) ---- */
#define HOST_MAGIC_STATE 0x31455341u   /* "ASE1" */
#define HOST_MAGIC_CTRL  0x31435341u   /* "ASC1" */
#define HOST_MAGIC_ACT   0x31415341u   /* "ASA1" */
struct host_state { uint32_t magic, seq; float speed, throttle, brake, steer, rpm, gear, wheel[4]; };
struct host_ctrl  { uint32_t magic, kind, ecu, ms; };
struct host_act   { uint32_t magic, seq; float throttle_scale, brake_scale; uint8_t abs_active, tc_active, limiter, mode; };

/* ---- helpers ---- */
uint64_t now_ns(void);
int  bus_open(int node);
void bus_send(int fd, uint32_t id, const void *data, int len);
int  bus_recv(int fd, struct can_frame *f);        /* non-blocking, 1 = frame returned */

struct rt_stats { uint32_t period_us, avg_jit_us, max_jit_us, misses, max_lat_us, max_exec_us; uint32_t cycles; };

struct rt_loop {
    const char *name; int ecu, bus; uint32_t period_us;
    uint64_t next_ns, prev_wake_ns, wake_ns, win_start_ns, last_log_ns;
    uint32_t hb_div, hb_ctr, hb_seq;
    uint64_t n, jit_sum, jit_max, lat_max, exec_max, misses, total;
    uint32_t inject_delay_us; uint64_t inject_until_ns;
    struct rt_stats last;
    FILE *logf;
};
void rt_init(struct rt_loop *L, const char *name, int ecu, uint32_t period_us, int prio, int bus_fd);
void rt_wait(struct rt_loop *L);                    /* sleep to next absolute deadline + measure */
int  rt_filter(struct rt_loop *L, const struct can_frame *f);  /* handles fault-injection frames; 1 = consumed */
void vlog(const char *who, const char *fmt, ...);

static inline uint8_t  u8c(float v)  { return v <= 0 ? 0 : v >= 1 ? 255 : (uint8_t)(v * 255.0f + 0.5f); }
static inline float    f8(uint8_t v) { return (float)v / 255.0f; }
static inline uint16_t u16c(uint32_t v) { return v > 65535 ? 65535 : (uint16_t)v; }
#endif
