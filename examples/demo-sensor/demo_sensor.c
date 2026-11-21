/* SPDX-License-Identifier: Apache-2.0 */
/*
 * demo-sensor: a small QNX resource manager serving /dev/demo_sensor, used to show Tether with a device
 * that exists only on one node. Each open() reads one line with a simulated temperature (a slow sine
 * plus noise), then EOF, so `cat` prints one reading. devctl:
 *   DCMD_DEMO_SET_RATE  (uint32_t, 1..1000 Hz)   DCMD_DEMO_GET_STATS (struct demo_sensor_stats)
 *   DCMD_DEMO_RESET     (no data)                DCMD_DEMO_CALIBRATE (int32_t offset, milli-C)
 * Multi-threaded (thread pool), so one slow client never delays another.
 * Usage: demo-sensor [-n name] [-m octal mode]    (needs the path-space ability, e.g. run as root)
 */
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <devctl.h>
#define THREAD_POOL_PARAM_T dispatch_context_t
#include <sys/iofunc.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>

#include "demo_sensor.h"

/* The portable header writes the codes out; they must equal the QNX encodings. */
_Static_assert(DCMD_DEMO_SET_RATE == (unsigned)__DIOT(_DCMD_MISC, 0x61, uint32_t), "SET_RATE");
_Static_assert(DCMD_DEMO_GET_STATS == (unsigned)__DIOF(_DCMD_MISC, 0x62, struct demo_sensor_stats), "GET_STATS");
_Static_assert(DCMD_DEMO_RESET == (unsigned)__DION(_DCMD_MISC, 0x63), "RESET");
_Static_assert(DCMD_DEMO_CALIBRATE == (unsigned)__DIOT(_DCMD_MISC, 0x64, int32_t), "CALIBRATE");

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static struct demo_sensor_stats stats = { 0, 0, 10, 0 };
static int32_t calib_milli;
static unsigned seq;

static int32_t sample(void)
{
    struct timespec ts;
    (void)clock_gettime(CLOCK_MONOTONIC, &ts);
    double t = (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
    double noise = (double)(rand() % 200 - 100); /* +-0.1 C */
    return (int32_t)(23000.0 + 1500.0 * sin(t / 10.0) + noise) + calib_milli;
}

static int io_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb)
{
    int st = iofunc_read_verify(ctp, msg, ocb, NULL);
    if (st != EOK) {
        return st;
    }
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) {
        return ENOSYS;
    }
    if (ocb->offset > 0) {
        _IO_SET_READ_NBYTES(ctp, 0);
        return _RESMGR_NPARTS(0); /* one reading per open, then EOF */
    }
    char line[96];
    (void)pthread_mutex_lock(&lock);
    int32_t v = sample();
    stats.reads++;
    stats.last_milli_c = v;
    unsigned n = ++seq;
    unsigned rate = stats.rate_hz;
    (void)pthread_mutex_unlock(&lock);
    int len = snprintf(line, sizeof(line), "demo_sensor seq=%u temp_c=%d.%03d rate_hz=%u\n", n, v / 1000,
                       abs(v % 1000), rate);
    size_t k = (size_t)len < msg->i.nbytes ? (size_t)len : msg->i.nbytes;
    ocb->offset += (off_t)k;
    MsgReply(ctp->rcvid, (long)k, line, k);
    return _RESMGR_NOREPLY;
}

static int io_devctl(resmgr_context_t *ctp, io_devctl_t *msg, RESMGR_OCB_T *ocb)
{
    int st = iofunc_devctl_default(ctp, msg, ocb);
    if (st != _RESMGR_DEFAULT) {
        return st;
    }
    void *data = _DEVCTL_DATA(msg->i);
    size_t in = (size_t)(ctp->info.srcmsglen - (ssize_t)sizeof(msg->i));
    int nbytes = 0;
    (void)pthread_mutex_lock(&lock);
    stats.devctls++;
    switch ((unsigned)msg->i.dcmd) {
    case DCMD_DEMO_SET_RATE: {
        uint32_t r;
        if (in < sizeof(r)) {
            st = EINVAL;
            break;
        }
        memcpy(&r, data, sizeof(r));
        if (r < 1 || r > 1000) {
            st = EINVAL;
            break;
        }
        stats.rate_hz = r;
        st = EOK;
        break;
    }
    case DCMD_DEMO_GET_STATS:
        memcpy(data, &stats, sizeof(stats));
        nbytes = (int)sizeof(stats);
        st = EOK;
        break;
    case DCMD_DEMO_RESET:
        stats.reads = stats.devctls = 0;
        st = EOK;
        break;
    case DCMD_DEMO_CALIBRATE: {
        int32_t c;
        if (in < sizeof(c)) {
            st = EINVAL;
            break;
        }
        memcpy(&c, data, sizeof(c));
        calib_milli = c;
        st = EOK;
        break;
    }
    default:
        st = ENOTTY;
        break;
    }
    (void)pthread_mutex_unlock(&lock);
    if (st != EOK) {
        return st;
    }
    memset(&msg->o, 0, sizeof(msg->o));
    msg->o.nbytes = (uint32_t)nbytes;
    return _RESMGR_PTR(ctp, &msg->o, sizeof(msg->o) + (size_t)nbytes);
}

int main(int argc, char **argv)
{
    const char *name = "demo_sensor";
    unsigned mode = 0666;
    int opt;
    while ((opt = getopt(argc, argv, "n:m:")) != -1) {
        switch (opt) {
        case 'n': name = optarg; break;
        case 'm': mode = (unsigned)strtoul(optarg, NULL, 8); break;
        default:
            (void)fprintf(stderr, "usage: demo-sensor [-n name] [-m octal-mode]\n");
            return 2;
        }
    }
    char path[128];
    (void)snprintf(path, sizeof(path), "/dev/%s", name);
    srand((unsigned)time(NULL));
    dispatch_t *dpp = dispatch_create();
    if (dpp == NULL) {
        (void)fprintf(stderr, "demo-sensor: dispatch_create: %s\n", strerror(errno));
        return 1;
    }
    static resmgr_connect_funcs_t cf;
    static resmgr_io_funcs_t iof;
    static iofunc_attr_t attr;
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &cf, _RESMGR_IO_NFUNCS, &iof);
    iof.read = io_read;
    iof.devctl = io_devctl;
    iofunc_attr_init(&attr, S_IFCHR | mode, NULL, NULL);
    if (resmgr_attach(dpp, NULL, path, _FTYPE_ANY, 0, &cf, &iof, &attr) == -1) {
        (void)fprintf(stderr, "demo-sensor: cannot attach %s: %s. fix: run as root or with the pathspace ability\n", path,
                      strerror(errno));
        return 1;
    }
    thread_pool_attr_t pa;
    memset(&pa, 0, sizeof(pa));
    pa.handle = dpp;
    pa.context_alloc = dispatch_context_alloc;
    pa.block_func = dispatch_block;
    pa.unblock_func = dispatch_unblock;
    pa.handler_func = dispatch_handler;
    pa.context_free = dispatch_context_free;
    pa.lo_water = 2;
    pa.hi_water = 4;
    pa.increment = 1;
    pa.maximum = 16;
    thread_pool_t *tp = thread_pool_create(&pa, POOL_FLAG_EXIT_SELF);
    if (tp == NULL) {
        (void)fprintf(stderr, "demo-sensor: thread_pool_create: %s\n", strerror(errno));
        return 1;
    }
    (void)printf("demo-sensor: serving %s\n", path);
    (void)fflush(stdout);
    (void)thread_pool_start(tp);
    return 0;
}
