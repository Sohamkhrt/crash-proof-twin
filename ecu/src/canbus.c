/* CAN-style bus hub: every frame sent by one node is delivered to all others (broadcast medium).
 * SPDX-License-Identifier: Apache-2.0 */
#include <arpa/inet.h>
#include <sched.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>
#include "ecu.h"

int main(void)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0), one = 1, n;
    struct sockaddr_in a, src, dst;
    struct sched_param sp = { .sched_priority = 63 };
    struct can_frame f;
    socklen_t sl;
    uint64_t count = 0;

    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(BUS_HUB_PORT);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(fd, (struct sockaddr *)&a, sizeof a) < 0) { perror("hub bind"); return 1; }
    if (sched_setscheduler(0, SCHED_FIFO, &sp) != 0) vlog("canbus", "warning: no SCHED_FIFO");
    vlog("canbus", "bus hub up on udp/%d, prio 63", BUS_HUB_PORT);
    for (;;) {
        sl = sizeof src;
        if (recvfrom(fd, &f, sizeof f, 0, (struct sockaddr *)&src, &sl) != (ssize_t)sizeof f) continue;
        count++;
        dst = src;
        for (n = 0; n < NODE_COUNT; n++) {
            if (BUS_NODE_BASE + n == ntohs(src.sin_port)) continue;
            dst.sin_port = htons((uint16_t)(BUS_NODE_BASE + n));
            sendto(fd, &f, sizeof f, 0, (struct sockaddr *)&dst, sizeof dst);
        }
    }
}
