/*
 * vehicle_rm - the /dev/vehicle resource manager (runs as a thread of the
 * supervisor, shares its mutex-protected state).
 *
 *   cat  /dev/vehicle/status      live mode, per-ECU state and latency stats
 *   cat  /dev/vehicle/mode        current mode (+ whether it is forced)
 *   echo limp   > /dev/vehicle/mode   force safe state (limp mode)
 *   echo normal > /dev/vehicle/mode   release the force (back to automatic)
 *
 * Uses resmgr_attach() + iofunc: only io_read and io_write are overridden,
 * everything else (open, stat, chmod/chown, ...) comes from the iofunc layer,
 * so file permissions and secpol can be applied to it like any other device.
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/iofunc.h>
#include <sys/resmgr.h>
#include "vehicle.h"

static vstate_t *g_vs;
static int g_sup_coid;

static resmgr_connect_funcs_t g_connect;
static resmgr_io_funcs_t      g_io;
static iofunc_attr_t          g_attr_status, g_attr_mode;

static const char *const state_name[] = { "DOWN", "STARTING", "UP" };

/* ---- Content generation --------------------------------------------------- */

static int render_status(char *buf, size_t n)
{
    pthread_mutex_lock(&g_vs->mu);
    int off = snprintf(buf, n,
        "mode: %s%s\n"
        "uptime_ms: %llu\n"
        "last_limp_cmd_us: %u   (crash detected -> safe state commanded)\n"
        "last_recovery_us: %u   (crash detected -> ECU healthy again)\n"
        "\n%-16s %-9s %-7s %8s %8s %8s %7s %s\n",
        mode_name(g_vs->mode), g_vs->forced ? " (FORCED)" : "",
        (unsigned long long)((now_ns() - g_vs->t_start_ns) / 1000000ULL),
        g_vs->last_limp_cmd_us, g_vs->last_recovery_us,
        "ECU", "STATE", "PID", "LAST_us", "AVG_us", "MAX_us", "MISSES", "RESTARTS");
    for (int i = 0; i < ECU_COUNT && off < (int)n; i++)
        off += snprintf(buf + off, n - off, "%-16s %-9s %-7d %8u %8u %8u %7u %u\n",
            ecu_proc_name[i], state_name[g_vs->ecu[i].state], g_vs->ecu[i].pid,
            g_vs->ecu[i].lat.last_us, g_vs->ecu[i].lat.avg_us, g_vs->ecu[i].lat.max_us,
            g_vs->ecu[i].lat.misses, g_vs->ecu[i].restarts);
    pthread_mutex_unlock(&g_vs->mu);
    return off < (int)n ? off : (int)n - 1;
}

static int render_mode(char *buf, size_t n)
{
    pthread_mutex_lock(&g_vs->mu);
    int off = snprintf(buf, n, "%s%s\n", mode_name(g_vs->mode), g_vs->forced ? " forced" : "");
    pthread_mutex_unlock(&g_vs->mu);
    return off;
}

/* ---- io_read: serve text, honouring the file offset (cat stops at EOF) ------ */

static int io_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb)
{
    int status = iofunc_read_verify(ctp, msg, ocb, NULL);
    if (status != EOK) return status;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) return ENOSYS;

    char text[1024];
    int len = (ocb->attr == &g_attr_status) ? render_status(text, sizeof text)
                                            : render_mode(text, sizeof text);

    int off = (int)ocb->offset;
    int nbytes = 0;
    if (off < len) {
        nbytes = len - off;
        if (nbytes > (int)msg->i.nbytes) nbytes = (int)msg->i.nbytes;
    }
    if (nbytes > 0) {
        SETIOV(ctp->iov, text + off, nbytes);
        _IO_SET_READ_NBYTES(ctp, nbytes);
        ocb->offset += nbytes;
        MsgReplyv(ctp->rcvid, nbytes, ctp->iov, 1);   /* text[] is on our stack */
        return _RESMGR_NOREPLY;
    }
    _IO_SET_READ_NBYTES(ctp, 0);                       /* EOF */
    return _RESMGR_NPARTS(0);
}

/* ---- io_write on /dev/vehicle/mode: "limp" forces safe mode ------------------ */

static int io_write(resmgr_context_t *ctp, io_write_t *msg, RESMGR_OCB_T *ocb)
{
    int status = iofunc_write_verify(ctp, msg, ocb, NULL);
    if (status != EOK) return status;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) return ENOSYS;
    if (ocb->attr != &g_attr_mode) return EBADF;

    char cmd[32];
    size_t n = msg->i.nbytes < sizeof cmd - 1 ? msg->i.nbytes : sizeof cmd - 1;
    if (resmgr_msgread(ctp, cmd, n, sizeof msg->i) != (int)n) return EFAULT;
    cmd[n] = 0;
    while (n > 0 && (cmd[n - 1] == '\n' || cmd[n - 1] == '\r' || cmd[n - 1] == ' ')) cmd[--n] = 0;

    int forced;
    if (!strcmp(cmd, "limp"))                               forced = 1;
    else if (!strcmp(cmd, "normal") || !strcmp(cmd, "auto")) forced = 0;
    else return EINVAL;

    pthread_mutex_lock(&g_vs->mu);
    g_vs->forced = forced;
    pthread_mutex_unlock(&g_vs->mu);
    vlog("vehicle_rm", "write '%s' -> forced=%d", cmd, forced);
    MsgSendPulse(g_sup_coid, PRIO_SUPERVISOR, PULSE_RECOMPUTE, 0); /* supervisor applies it */

    _IO_SET_WRITE_NBYTES(ctp, msg->i.nbytes);
    return _RESMGR_NPARTS(0);
}

/* ---- Thread ------------------------------------------------------------------ */

static void *rm_thread(void *arg)
{
    dispatch_t *dpp = arg;
    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    for (;;) {
        if ((ctp = dispatch_block(ctp)) == NULL) { vlog("vehicle_rm", "dispatch_block failed"); break; }
        dispatch_handler(ctp);
    }
    return NULL;
}

int vrm_start(vstate_t *vs, int sup_self_coid)
{
    g_vs = vs;
    g_sup_coid = sup_self_coid;

    dispatch_t *dpp = dispatch_create();
    if (!dpp) { vlog("vehicle_rm", "dispatch_create: %s", strerror(errno)); return -1; }

    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &g_connect, _RESMGR_IO_NFUNCS, &g_io);
    g_io.read  = io_read;
    g_io.write = io_write;

    iofunc_attr_init(&g_attr_status, S_IFREG | 0444, NULL, NULL);
    iofunc_attr_init(&g_attr_mode,   S_IFREG | 0666, NULL, NULL);

    if (resmgr_attach(dpp, NULL, "/dev/vehicle/status", _FTYPE_ANY, 0,
                      &g_connect, &g_io, &g_attr_status) == -1 ||
        resmgr_attach(dpp, NULL, "/dev/vehicle/mode", _FTYPE_ANY, 0,
                      &g_connect, &g_io, &g_attr_mode) == -1) {
        vlog("vehicle_rm", "resmgr_attach: %s", strerror(errno));
        return -1;
    }

    pthread_t th;
    if (pthread_create(&th, NULL, rm_thread, dpp) != 0) return -1;
    vlog("vehicle_rm", "serving /dev/vehicle/{status,mode}");
    return 0;
}
