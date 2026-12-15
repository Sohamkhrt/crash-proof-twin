/* Gateway / telematics ECU, 50 ms: collects every bus signal and ships one JSON telemetry packet to the dashboard.
 * SPDX-License-Identifier: Apache-2.0 */
#include <arpa/inet.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>
#include "ecu.h"

#define WHEEL_R 0.33f
struct ecu_info { uint16_t period, avg, max, miss, lat, exec; uint32_t cycles; uint64_t hb_ns; };

int main(void)
{
    struct rt_loop L;
    struct can_frame f;
    int fd = bus_open(ECU_GATEWAY), tx = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in host;
    struct ecu_info ei[ECU_COUNT];
    float speed = 0, steer = 0, w[4] = {0};
    uint8_t thr = 0, brk = 0, eng[4] = {255, 0, 0, 0}, abs_[3] = {255, 0, 0}, tc[3] = {255, 0, 0};
    uint8_t alive = 0, mode = 0, restarts = 0;
    int8_t gear = 0;
    uint16_t rpm = 0;
    uint32_t seq = 0, msgs = 0;
    char ev[256];
    int evn = 0;
    uint64_t t0 = now_ns();

    memset(ei, 0, sizeof ei);
    memset(&host, 0, sizeof host);
    host.sin_family = AF_INET;
    host.sin_port = htons(HOST_TLM_PORT);
    inet_pton(AF_INET, HOST_ADDR, &host.sin_addr);
    ev[0] = 0;
    rt_init(&L, "gateway_ecu", ECU_GATEWAY, 50000, 40, fd);
    for (;;) {
        char js[1400];
        int n, i;
        rt_wait(&L);
        while (bus_recv(fd, &f)) {
            if (rt_filter(&L, &f)) continue;
            msgs++;
            if (f.id == CAN_VEH_STATE) { memcpy(&speed, f.data, 4); thr = f.data[4]; brk = f.data[5]; int16_t s; memcpy(&s, f.data + 6, 2); steer = s / 1000.0f; }
            else if (f.id == CAN_VEH_WHEELS) { int16_t r; for (i = 0; i < 4; i++) { memcpy(&r, f.data + 2 * i, 2); w[i] = r * 0.1f * WHEEL_R; } }
            else if (f.id == CAN_VEH_DRIVE) { memcpy(&rpm, f.data, 2); gear = (int8_t)f.data[2]; }
            else if (f.id == CAN_ENGINE_CMD) { eng[0] = f.data[0]; eng[1] = f.data[1]; }
            else if (f.id == CAN_ABS_CMD) memcpy(abs_, f.data, 3);
            else if (f.id == CAN_TC_CMD) memcpy(tc, f.data, 3);
            else if (f.id >= CAN_TIMING_A && f.id < CAN_TIMING_A + ECU_COUNT) {
                struct ecu_info *e = &ei[f.id - CAN_TIMING_A];
                memcpy(&e->period, f.data, 2); memcpy(&e->avg, f.data + 2, 2);
                memcpy(&e->max, f.data + 4, 2); memcpy(&e->miss, f.data + 6, 2);
            } else if (f.id >= CAN_TIMING_B && f.id < CAN_TIMING_B + ECU_COUNT) {
                struct ecu_info *e = &ei[f.id - CAN_TIMING_B];
                memcpy(&e->lat, f.data, 2); memcpy(&e->exec, f.data + 2, 2); memcpy(&e->cycles, f.data + 4, 4);
            } else if (f.id == CAN_SUPV_STATUS) { alive = f.data[0]; mode = f.data[1]; restarts = f.data[2]; }
            else if (f.id == CAN_FAULT_EVENT && evn < 6) {
                uint16_t d; memcpy(&d, f.data + 2, 2);
                n = (int)strlen(ev);
                snprintf(ev + n, sizeof ev - n, "%s[%u,%u,%u,%llu]", evn ? "," : "", f.data[0], f.data[1], d,
                         (unsigned long long)((f.ts_us - t0 / 1000) / 1000));
                evn++;
            }
        }
        /* own timing is not echoed back by the hub: use the local stats */
        ei[ECU_GATEWAY].period = (uint16_t)L.last.period_us; ei[ECU_GATEWAY].avg = (uint16_t)L.last.avg_jit_us;
        ei[ECU_GATEWAY].max = (uint16_t)L.last.max_jit_us; ei[ECU_GATEWAY].miss = (uint16_t)L.last.misses;
        ei[ECU_GATEWAY].lat = (uint16_t)L.last.max_lat_us; ei[ECU_GATEWAY].exec = (uint16_t)L.last.max_exec_us;
        ei[ECU_GATEWAY].cycles = L.last.cycles;
        n = snprintf(js, sizeof js,
            "{\"seq\":%u,\"t\":%llu,\"msgs\":%u,\"speed\":%.2f,\"thr\":%.3f,\"brk\":%.3f,\"steer\":%.3f,"
            "\"gear\":%d,\"rpm\":%u,\"wheel\":[%.2f,%.2f,%.2f,%.2f],"
            "\"eng\":{\"scale\":%.2f,\"lim\":%u},\"abs\":{\"scale\":%.2f,\"on\":%u,\"mask\":%u},"
            "\"tc\":{\"scale\":%.2f,\"on\":%u,\"mask\":%u},\"mode\":%u,\"alive\":%u,\"restarts\":%u,\"ecu\":[",
            seq++, (unsigned long long)((now_ns() - t0) / 1000000ULL), msgs, speed, thr / 255.0, brk / 255.0, steer,
            gear, rpm, w[0], w[1], w[2], w[3], eng[0] / 255.0, eng[1], abs_[0] / 255.0, abs_[1], abs_[2],
            tc[0] / 255.0, tc[1], tc[2], mode, alive, restarts);
        for (i = 0; i < ECU_COUNT; i++)
            n += snprintf(js + n, sizeof js - n, "%s[%u,%u,%u,%u,%u,%u,%u]", i ? "," : "", ei[i].period, ei[i].avg,
                          ei[i].max, ei[i].miss, ei[i].lat, ei[i].exec, ei[i].cycles);
        n += snprintf(js + n, sizeof js - n, "],\"ev\":[%s]}", ev);
        sendto(tx, js, (size_t)n, 0, (struct sockaddr *)&host, sizeof host);
        ev[0] = 0; evn = 0;
    }
}
