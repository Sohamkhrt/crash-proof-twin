/*
 * brake_ecu - highest-priority ECU.  Receives requests on the named channel
 * "brake" and replies with a brake force.  Hard 10 ms deadline: any request
 * whose stamp->reply latency exceeds it is logged by the generic serve loop.
 * SPDX-License-Identifier: Apache-2.0
 */
#include <math.h>
#include "vehicle.h"

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

/* Automatic emergency braking + driver pedal + limp-mode speed cap. */
static float decide_brake(const ecu_req_t *r, uint32_t mode)
{
    float need = 0.0f;
    const float margin = 3.0f;               /* stop this far from obstacle */

    if (r->speed > 0.5f) {
        float room = r->obstacle_dist - margin;
        if (room < 0.1f) room = 0.1f;
        need = (r->speed * r->speed) / (2.0f * room) / DECEL_MAX_MPS2;
    }
    if (mode == MODE_LIMP && r->speed > LIMP_SPEED_MPS) {
        float over = clampf((r->speed - LIMP_SPEED_MPS) / LIMP_SPEED_MPS, 0, 1);
        need = fmaxf(need, 0.6f * over);
    }
    return clampf(fmaxf(need, r->brake_pedal), 0.0f, 1.0f);
}

int main(void)
{
    ecu_t e;
    ecu_start(&e, ECU_BRAKE, PRIO_BRAKE);
    ecu_serve(&e, decide_brake, BRAKE_DEADLINE_US);
    return 0;
}
