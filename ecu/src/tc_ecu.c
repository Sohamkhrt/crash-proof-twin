/* Traction control ECU, 10 ms: cut engine power when driven (rear) wheels spin faster than the car moves.
 * SPDX-License-Identifier: Apache-2.0 */
#include <stdlib.h>
#include "ecu.h"

#define WHEEL_R 0.33f

int main(void)
{
    struct rt_loop L;
    struct can_frame f;
    int fd = bus_open(ECU_TC);
    float speed = 0, thr = 0, w[4] = {0, 0, 0, 0}, scale = 1.0f;
    uint8_t out[8];
    uint64_t last_active = 0;

    rt_init(&L, "tc_ecu", ECU_TC, 10000, 56, fd);
    for (;;) {
        uint8_t mask = 0;
        float slip;
        rt_wait(&L);
        while (bus_recv(fd, &f)) {
            if (rt_filter(&L, &f)) continue;
            if (f.id == CAN_VEH_STATE) { memcpy(&speed, f.data, 4); thr = f8(f.data[4]); }
            else if (f.id == CAN_VEH_WHEELS) {
                int i; int16_t r;
                for (i = 0; i < 4; i++) { memcpy(&r, f.data + 2 * i, 2); w[i] = (float)r * 0.1f * WHEEL_R; }
            }
        }
        slip = (w[2] > w[3] ? w[2] : w[3]) - (speed > 0 ? speed : 0);
        if (thr > 0.2f && slip > (0.8f > 0.06f * speed ? 0.8f : 0.06f * speed)) {
            scale -= 0.12f; if (scale < 0.15f) scale = 0.15f;
            mask = (uint8_t)((w[2] - speed > 0.8f ? 4 : 0) | (w[3] - speed > 0.8f ? 8 : 0));
            last_active = L.wake_ns;
        } else {
            scale += 0.06f; if (scale > 1.0f) scale = 1.0f;
        }
        out[0] = u8c(scale);
        out[1] = (last_active && L.wake_ns - last_active < 150000000ULL) ? 1 : 0;
        out[2] = mask;
        bus_send(fd, CAN_TC_CMD, out, 3);
    }
}
