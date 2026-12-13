/*
 * hog - CPU stress generator.  One busy thread per CPU at a chosen SCHED_RR
 * priority.  At the default priority (10, like any ordinary application) it
 * saturates every core yet cannot delay brake_ecu (priority 60).  Run it with
 * -p 70 to put it ABOVE brake_ecu and watch the deadline misses appear.
 *   usage: hog [-p prio] [-t threads] [-d seconds]
 * Above brake priority it also starves sshd (prio 10), so always pass -d.
 * SPDX-License-Identifier: Apache-2.0
 */
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int g_prio = 10;
static volatile unsigned long g_sink;

static void *burn(void *arg)
{
    (void)arg;
    struct sched_param sp;
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = g_prio;
    int rc = pthread_setschedparam(pthread_self(), SCHED_RR, &sp);
    if (rc) fprintf(stderr, "hog: cannot set SCHED_RR %d: %s\n", g_prio, strerror(rc));
    for (;;) g_sink++;
    return NULL;
}

int main(int argc, char **argv)
{
    long nthreads = sysconf(_SC_NPROCESSORS_ONLN);
    for (int i = 1; i + 1 < argc; i += 2) {
        if (!strcmp(argv[i], "-p")) g_prio = atoi(argv[i + 1]);
        else if (!strcmp(argv[i], "-t")) nthreads = atol(argv[i + 1]);
        else if (!strcmp(argv[i], "-d")) alarm((unsigned)atoi(argv[i + 1])); /* self-terminate */
    }
    if (nthreads < 1) nthreads = 1;
    printf("hog: %ld threads at SCHED_RR %d\n", nthreads, g_prio);
    fflush(stdout);
    for (long i = 1; i < nthreads; i++) {
        pthread_t t;
        pthread_create(&t, NULL, burn, NULL);
    }
    burn(NULL);
    return 0;
}
