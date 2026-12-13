/*
 * steering_ecu - limits the steering angle by speed; narrower in limp mode.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "vehicle.h"

static float decide_steer(const ecu_req_t *r, uint32_t mode)
{
    float lim = 0.6f / (1.0f + r->speed / 12.0f);   /* less lock at speed */
    if (mode == MODE_LIMP) lim *= 0.5f;
    float s = r->steer_cmd;
    return s > lim ? lim : (s < -lim ? -lim : s);
}

int main(void)
{
    ecu_t e;
    ecu_start(&e, ECU_STEERING, PRIO_STEERING);
    ecu_serve(&e, decide_steer, STEERING_DEADLINE_US);
    return 0;
}
