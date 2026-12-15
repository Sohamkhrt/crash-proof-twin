/* Brake/ABS ECU, 5 ms: detect wheel lock-up from wheel speeds vs vehicle speed, pulse brake pressure.
 * SPDX-License-Identifier: Apache-2.0 */
#include <math.h>
#include <stdlib.h>
#include "ecu.h"

#define WHEEL_R      0.33f   /* m */
#define LOCK_SLIP   -0.10f   /* wheel slower than car by >15 % under braking = locking */
#define RELEASE_NS   30000000ULL
#define REAPPLY_NS   25000000ULL

int main(void)
{
    struct rt_loop L;
    struct can_frame f;
    int fd = bus_open(ECU_ABS);
    float speed = 0, brake = 0, w[4] = {0, 0, 0, 0};
    uint64_t release_until = 0, reapply_until = 0, last_active = 0;
    float scale = 1.0f;
    uint8_t out[8], mask = 0;

    rt_init(&L, "abs_ecu", ECU_ABS, 5000, 60, fd);
    for (;;) {
        uint64_t now;
        rt_wait(&L);
        now = L.wake_ns;
        while (bus_recv(fd, &f)) {
            if (rt_filter(&L, &f)) continue;
            if (f.id == CAN_VEH_STATE) { memcpy(&speed, f.data, 4); brake = f8(f.data[5]); }
            else if (f.id == CAN_VEH_WHEELS) {
                int i; int16_t r;
                for (i = 0; i < 4; i++) { memcpy(&r, f.data + 2 * i, 2); w[i] = (float)r * 0.1f * WHEEL_R; }
            }
        }
        mask = 0;
        if (brake > 0.15f && speed > 8.0f) {
            int i;
            for (i = 0; i < 4; i++)
                if ((w[i] - speed) / speed < LOCK_SLIP) mask |= (uint8_t)(1u << i);
        }
        if (now < release_until) scale = 0.2f;              /* pulse: dump pressure */
        else if (now < reapply_until) scale = 1.0f;          /* pulse: reapply */
        else if (mask) { release_until = now + RELEASE_NS; reapply_until = release_until + REAPPLY_NS; scale = 0.2f; }
        else scale = 1.0f;
        if (scale < 1.0f) last_active = now;
        out[0] = u8c(scale);
        out[1] = (now - last_active < 120000000ULL && last_active) ? 1 : 0;
        out[2] = mask;
        bus_send(fd, CAN_ABS_CMD, out, 3);
    }
}
