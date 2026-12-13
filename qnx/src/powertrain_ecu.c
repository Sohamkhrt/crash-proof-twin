/*
 * powertrain_ecu - throttle shaping.  Limp mode caps speed (no throttle above
 * LIMP_SPEED_MPS); throttle is also cut when an obstacle is close.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "vehicle.h"

static float decide_power(const ecu_req_t *r, uint32_t mode)
{
    float t = r->throttle_cmd;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    if (mode == MODE_LIMP && r->speed > LIMP_SPEED_MPS) t = 0;
    if (r->obstacle_dist < 15.0f) t = 0;
    return t;
}

int main(void)
{
    ecu_t e;
    ecu_start(&e, ECU_POWERTRAIN, PRIO_POWERTRAIN);
    ecu_serve(&e, decide_power, POWERTRAIN_DEADLINE_US);
    return 0;
}
