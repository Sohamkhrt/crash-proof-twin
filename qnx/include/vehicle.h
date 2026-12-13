/*
 * Crash-proof vehicle twin - shared definitions for all QNX-side processes.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef VEHICLE_H
#define VEHICLE_H

#include <stdint.h>
#include <pthread.h>
#include <sys/neutrino.h>
#include <sys/iomsg.h>
#include <sys/dispatch.h>

/* ---- ECUs -------------------------------------------------------------- */
enum { ECU_SENSOR, ECU_BRAKE, ECU_STEERING, ECU_POWERTRAIN, ECU_COUNT };

extern const char *const ecu_proc_name[ECU_COUNT]; /* process / slay name  */
extern const char *const ecu_chan_name[ECU_COUNT]; /* name_attach() name   */
#define SUPERVISOR_CHAN "supervisor"

/* ---- Real-time priorities (SCHED_FIFO) ---------------------------------- */
#define PRIO_SUPERVISOR 62
#define PRIO_BRAKE      60  /* highest-priority ECU                         */
#define PRIO_SENSOR     58  /* feeds the others; kept above brake's work    */
#define PRIO_STEERING   50
#define PRIO_POWERTRAIN 40
/* Ordinary applications (sshd, shells, the stress hog) run at 10. */

/* ---- Deadlines / tuning -------------------------------------------------- */
#define BRAKE_DEADLINE_US     10000   /* hard 10 ms                          */
#define STEERING_DEADLINE_US  20000
#define POWERTRAIN_DEADLINE_US 50000
#define HB_PERIOD_NS          10000000ULL  /* ECU heartbeat period: 10 ms    */
#define HB_TIMEOUT_NS         60000000ULL  /* declare hung after 6 missed    */
#define SUP_TICK_NS           10000000ULL
#define RECOVER_HOLD_NS       400000000ULL /* RECOVERING shown for 400 ms    */
#define LIMP_SPEED_MPS        8.0f
#define DECEL_MAX_MPS2        8.0f

/* ---- Vehicle modes -------------------------------------------------------- */
enum { MODE_NORMAL, MODE_LIMP, MODE_RECOVERING };
const char *mode_name(uint32_t mode);

/* ---- Pulses ---------------------------------------------------------------- */
enum {
    PULSE_HB_TICK  = _PULSE_CODE_MINAVAIL + 0, /* ECU's own timer -> own chan  */
    PULSE_HB       = _PULSE_CODE_MINAVAIL + 1, /* ECU -> supervisor; val=ecu id*/
    PULSE_MODE     = _PULSE_CODE_MINAVAIL + 2, /* supervisor -> ECU; val=mode  */
    PULSE_SUP_TICK = _PULSE_CODE_MINAVAIL + 3, /* supervisor timer             */
    PULSE_CHILD_DEAD = _PULSE_CODE_MINAVAIL + 4, /* reaper -> supervisor       */
    PULSE_RECOMPUTE  = _PULSE_CODE_MINAVAIL + 5  /* resmgr -> supervisor       */
};

/* ---- Messages (types must be above _IO_MAX) -------------------------------- */
#define MSG_REQ   (_IO_MAX + 1)  /* sensor_ecu -> ECU : compute a decision     */
#define MSG_STATS (_IO_MAX + 2)  /* sensor_ecu -> supervisor : latency stats   */

typedef struct {
    uint16_t type;
    uint16_t pad;
    uint32_t seq;
    uint64_t t_stamp_ns;      /* CLOCK_MONOTONIC just before MsgSend()        */
    float    speed;           /* m/s                                          */
    float    steer_cmd;       /* rad, driver request                          */
    float    throttle_cmd;    /* 0..1                                         */
    float    brake_pedal;     /* 0..1                                         */
    float    obstacle_dist;   /* m, 1000 = nothing ahead                      */
    uint32_t mode;
} ecu_req_t;

typedef struct {
    float    out;             /* brake force / steering angle / throttle      */
    uint32_t latency_us;      /* request stamp -> reply ready, measured in ECU*/
    uint32_t missed;          /* 1 if latency exceeded the ECU's deadline     */
} ecu_rep_t;

typedef struct {
    uint32_t last_us, avg_us, max_us;   /* over the last reporting window     */
    uint32_t count, misses, fallbacks;  /* cumulative                         */
} lat_stat_t;

typedef struct {
    uint16_t type;
    uint16_t pad;
    lat_stat_t lat[ECU_COUNT];
} stats_msg_t;

/* ---- UDP wire formats (little-endian, packed) ------------------------------ */
#define HOST_SENSOR_PORT  5005   /* host -> guest (QEMU hostfwd)              */
#define HOST_STATE_ADDR   "10.0.2.2"  /* QEMU user-net gateway = the host     */
#define HOST_STATE_PORT   5006   /* guest -> host                             */

#define MAGIC_SEN 0x314e4553u  /* 'SEN1' */
#define MAGIC_ACT 0x31544341u  /* 'ACT1' */
#define MAGIC_STA 0x31415453u  /* 'STA1' */

typedef struct __attribute__((packed)) {   /* host -> sensor_ecu              */
    uint32_t magic, seq;
    float speed, steer_cmd, throttle_cmd, brake_pedal, obstacle_dist;
} sensor_pkt_t;

typedef struct __attribute__((packed)) {   /* sensor_ecu -> host, ~100 Hz     */
    uint32_t magic, seq;
    float brake, steer, throttle;
    uint8_t mode, hazard, brake_fallback, pad;
    uint32_t brake_lat_us;
} act_pkt_t;

typedef struct __attribute__((packed)) {   /* supervisor -> host, 20 Hz       */
    uint32_t magic, uptime_ms;
    uint8_t mode, forced, pad[2];
    uint8_t ecu_state[ECU_COUNT];          /* 0 down, 1 starting, 2 up        */
    uint32_t restarts[ECU_COUNT];
    uint32_t last_us[ECU_COUNT], avg_us[ECU_COUNT], max_us[ECU_COUNT];
    uint32_t misses[ECU_COUNT];
    uint32_t last_recovery_us;
    uint32_t last_limp_cmd_us;
} status_pkt_t;

/* ---- Common helpers (common.c) ---------------------------------------------- */
uint64_t now_ns(void);                      /* CLOCK_MONOTONIC                */
double   cycles_to_us(uint64_t cycles);     /* ClockCycles() delta -> us      */
void     vlog(const char *who, const char *fmt, ...)
         __attribute__((format(printf, 2, 3)));
int      set_fifo_prio(int prio);           /* current thread                 */

/* ---- ECU framework (common.c) ------------------------------------------------ */
typedef struct {
    int id;
    const char *name;
    int prio;
    name_attach_t *att;
    int self_coid;                  /* connection to our own channel          */
    int sup_coid;                   /* connection to the supervisor           */
    volatile uint32_t mode;
} ecu_t;

typedef float (*decide_fn)(const ecu_req_t *req, uint32_t mode);

/* Attach the channel name, go real-time, start the heartbeat timer. */
void ecu_start(ecu_t *e, int id, int prio);
/* Handle the framework's pulses (heartbeat tick, mode change). */
void ecu_handle_pulse(ecu_t *e, const struct _pulse *p);
/* Generic MsgReceive loop for brake/steering/powertrain: never returns. */
void ecu_serve(ecu_t *e, decide_fn decide, uint32_t deadline_us);

/* ---- Supervisor shared state (supervisor.c, vehicle_rm.c) -------------------- */
enum { ST_DOWN, ST_STARTING, ST_UP };

typedef struct {
    pthread_mutex_t mu;
    uint32_t mode;
    int      forced;                        /* set by /dev/vehicle/mode       */
    uint64_t t_start_ns;
    uint32_t last_recovery_us;
    uint32_t last_limp_cmd_us;
    struct {
        int state;
        int ever_up;
        int pid;
        int coid;                           /* supervisor -> ECU (pulses)     */
        uint32_t restarts;
        uint64_t last_hb_ns;
        uint64_t t_detect_cyc;
        lat_stat_t lat;
    } ecu[ECU_COUNT];
} vstate_t;

/* vehicle_rm.c: start the /dev/vehicle resource manager thread. */
int  vrm_start(vstate_t *vs, int sup_self_coid);

#endif
