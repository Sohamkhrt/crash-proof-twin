/* Engine ECU, 10 ms: rev limiter with hysteresis, smooth throttle cut/restore, RPM estimate.
 * SPDX-License-Identifier: Apache-2.0 */
#include <stdlib.h>
#include "ecu.h"

#define RPM_CUT     14600
#define RPM_RESUME  14200

int main(void)
{
    struct rt_loop L;
    struct can_frame f;
    int fd = bus_open(ECU_ENGINE);
    float scale = 1.0f, thr = 0;
    int limiter = 0, rpm = 0;
    uint8_t out[8];

    rt_init(&L, "engine_ecu", ECU_ENGINE, 10000, 58, fd);
    for (;;) {
        rt_wait(&L);
        while (bus_recv(fd, &f)) {
            if (rt_filter(&L, &f)) continue;
            if (f.id == CAN_VEH_STATE) thr = f8(f.data[4]);
            else if (f.id == CAN_VEH_DRIVE) { uint16_t r; memcpy(&r, f.data, 2); rpm = r; }
        }
        if (rpm > RPM_CUT) limiter = 1;
        else if (rpm < RPM_RESUME) limiter = 0;
        {   /* slew-limited cut: fast attack (rev limiter bounce), gentle restore */
            float target = limiter ? 0.0f : 1.0f;
            float step = limiter ? 0.5f : 0.25f;
            if (scale < target) { scale += step; if (scale > target) scale = target; }
            else { scale -= step; if (scale < target) scale = target; }
        }
        (void)thr;
        out[0] = u8c(scale); out[1] = (uint8_t)limiter;
        { uint16_t r = u16c((uint32_t)rpm); memcpy(out + 2, &r, 2); }
        bus_send(fd, CAN_ENGINE_CMD, out, 4);
    }
}
