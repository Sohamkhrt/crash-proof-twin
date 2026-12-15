/* Vehicle interface: the "sensor cluster + actuator bridge" between the game (host) and the CAN bus.
 * Host state -> CAN frames; latest ECU commands (with freshness + safe defaults) -> actuator datagram back.
 * SPDX-License-Identifier: Apache-2.0 */
#include <arpa/inet.h>
#include <sched.h>
#include <stdlib.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#include "ecu.h"

#define STALE_NS 60000000ULL   /* ECU command older than this = ECU considered dead */

int main(void)
{
    int bus = bus_open(NODE_VIF), in = socket(AF_INET, SOCK_DGRAM, 0), one = 1;
    struct sockaddr_in a, host;
    struct sched_param sp = { .sched_priority = 62 };
    struct can_frame f;
    uint8_t eng[4] = {255, 0, 0, 0}, abs_[3] = {255, 0, 0}, tc[3] = {255, 0, 0}, mode = 0;
    uint64_t t_eng = 0, t_abs = 0, t_tc = 0;

    setsockopt(in, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons(HOST_IN_PORT); a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(in, (struct sockaddr *)&a, sizeof a) < 0) { perror("vif bind"); return 1; }
    memset(&host, 0, sizeof host);
    host.sin_family = AF_INET; host.sin_port = htons(HOST_ACT_PORT);
    inet_pton(AF_INET, HOST_ADDR, &host.sin_addr);
    if (sched_setscheduler(0, SCHED_FIFO, &sp) != 0) vlog("vif", "warning: no SCHED_FIFO");
    vlog("vif", "vehicle interface up: host udp/%d in, actuators -> %s:%d", HOST_IN_PORT, HOST_ADDR, HOST_ACT_PORT);
    for (;;) {
        fd_set rs;
        int mx = (in > bus ? in : bus) + 1;
        FD_ZERO(&rs); FD_SET(in, &rs); FD_SET(bus, &rs);
        if (select(mx, &rs, NULL, NULL, NULL) < 0) continue;
        while (bus_recv(bus, &f)) {
            uint64_t t = now_ns();
            if (f.id == CAN_ENGINE_CMD) { memcpy(eng, f.data, 4); t_eng = t; }
            else if (f.id == CAN_ABS_CMD) { memcpy(abs_, f.data, 3); t_abs = t; }
            else if (f.id == CAN_TC_CMD) { memcpy(tc, f.data, 3); t_tc = t; }
            else if (f.id == CAN_SUPV_STATUS) mode = f.data[1];
        }
        if (FD_ISSET(in, &rs)) {
            uint8_t buf[128];
            ssize_t n;
            while ((n = recv(in, buf, sizeof buf, MSG_DONTWAIT)) > 0) {
                uint32_t magic;
                if (n < 4) continue;
                memcpy(&magic, buf, 4);
                if (magic == HOST_MAGIC_CTRL && n >= (ssize_t)sizeof(struct host_ctrl)) {
                    struct host_ctrl c; uint8_t d[4]; uint16_t ms;
                    memcpy(&c, buf, sizeof c);
                    d[0] = (uint8_t)c.ecu; d[1] = (uint8_t)c.kind; ms = u16c(c.ms); memcpy(d + 2, &ms, 2);
                    bus_send(bus, CAN_FAULT_CMD, d, 4);
                    d[1] = (uint8_t)(c.kind == FAULT_KILL ? EV_INJ_KILL : EV_INJ_DELAY);
                    if (c.kind != FAULT_CLEAR) bus_send(bus, CAN_FAULT_EVENT, d, 4);
                } else if (magic == HOST_MAGIC_STATE && n >= (ssize_t)sizeof(struct host_state)) {
                    struct host_state s; struct host_act act; uint8_t d[8]; int16_t i16; uint16_t u16; int i;
                    uint64_t t = now_ns();
                    float ts, bs;
                    memcpy(&s, buf, sizeof s);
                    memcpy(d, &s.speed, 4); d[4] = u8c(s.throttle); d[5] = u8c(s.brake);
                    i16 = (int16_t)(s.steer * 1000.0f); memcpy(d + 6, &i16, 2);
                    bus_send(bus, CAN_VEH_STATE, d, 8);
                    for (i = 0; i < 4; i++) { float r = s.wheel[i] * 10.0f; i16 = (int16_t)(r > 32000 ? 32000 : r < -32000 ? -32000 : r); memcpy(d + 2 * i, &i16, 2); }
                    bus_send(bus, CAN_VEH_WHEELS, d, 8);
                    u16 = u16c((uint32_t)(s.rpm < 0 ? 0 : s.rpm)); memcpy(d, &u16, 2); d[2] = (uint8_t)(int8_t)s.gear; d[3] = 0;
                    memcpy(d + 4, &s.seq, 4);
                    bus_send(bus, CAN_VEH_DRIVE, d, 8);
                    /* fail-safe: a silent ECU gets a safe default instead of its last command */
                    ts = 1.0f; bs = 1.0f;
                    if (t - t_eng > STALE_NS) ts *= 0.35f; else ts *= eng[0] / 255.0f;   /* engine lost: limp throttle */
                    if (t - t_tc > STALE_NS) ts *= 0.8f;   else ts *= tc[0] / 255.0f;    /* TC lost: conservative cap */
                    if (t - t_abs <= STALE_NS) bs = abs_[0] / 255.0f;                     /* ABS lost: plain brakes */
                    memset(&act, 0, sizeof act);
                    act.magic = HOST_MAGIC_ACT; act.seq = s.seq; act.throttle_scale = ts; act.brake_scale = bs;
                    act.abs_active = (t - t_abs <= STALE_NS) ? abs_[1] : 0;
                    act.tc_active = (t - t_tc <= STALE_NS) ? tc[1] : 0;
                    act.limiter = (t - t_eng <= STALE_NS) ? eng[1] : 0;
                    act.mode = mode;
                    sendto(in, &act, sizeof act, 0, (struct sockaddr *)&host, sizeof host);
                }
            }
        }
    }
}
