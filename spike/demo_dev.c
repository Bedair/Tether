/* SPDX-License-Identifier: Apache-2.0 */
/*
 * M0 spike: demo device. Serves /dev/<name>: each open reads one line with a simulated reading,
 * devctl sets the rate, returns statistics, or echoes text upper-cased.
 * Options: -n name (default spike_demo), -d delay_ms per read (a slow device), -m octal mode,
 * -o uid (owner and group of the device node, default root).
 */
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/iofunc.h>
#include <sys/dispatch.h>

#include "demo.h"

static struct demo_stats st = { .rate_hz = 10 };
static unsigned delay_ms;

static int demo_read(resmgr_context_t *ctp, io_read_t *msg, iofunc_ocb_t *ocb)
{
    int e = iofunc_read_verify(ctp, msg, ocb, NULL);
    if (e != EOK) {
        return e;
    }
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) {
        return ENOSYS;
    }
    if (ocb->offset > 0) {
        _IO_SET_READ_NBYTES(ctp, 0); /* one line per open, then end of file (so cat ends) */
        return _RESMGR_NPARTS(0);
    }
    if (delay_ms > 0) {
        (void)usleep(delay_ms * 1000u);
    }
    st.reads++;
    st.last_value = 2000u + (st.reads * 37u) % 500u; /* simulated temperature, centi-degrees */
    char line[64];
    int n = snprintf(line, sizeof(line), "reading=%u.%02u rate_hz=%u seq=%u\n", st.last_value / 100u,
                     st.last_value % 100u, st.rate_hz, st.reads);
    if (n < 0) {
        return EIO;
    }
    size_t len = (size_t)n;
    if (len > msg->i.nbytes) {
        len = msg->i.nbytes;
    }
    ocb->offset += (off_t)len;
    _IO_SET_READ_NBYTES(ctp, len);
    return _RESMGR_PTR(ctp, line, len);
}

static int demo_devctl(resmgr_context_t *ctp, io_devctl_t *msg, iofunc_ocb_t *ocb)
{
    int e = iofunc_devctl_default(ctp, msg, ocb);
    if (e != _RESMGR_DEFAULT) {
        return e;
    }
    void *data = _DEVCTL_DATA(msg->i);
    size_t in = (size_t)ctp->info.srcmsglen - sizeof(msg->i);
    int ret = 0;
    size_t out = 0;
    st.devctls++;
    switch ((unsigned)msg->i.dcmd) {
    case DCMD_DEMO_SET_RATE: {
        uint32_t r;
        if (in < sizeof(r)) {
            return EINVAL;
        }
        memcpy(&r, data, sizeof(r));
        if (r == 0 || r > 1000) {
            return EINVAL;
        }
        st.rate_hz = r;
        break;
    }
    case DCMD_DEMO_GET_STATS:
        memcpy(data, &st, sizeof(st));
        out = sizeof(st);
        break;
    case DCMD_DEMO_ECHO: {
        struct demo_echo ec;
        if (in < sizeof(ec)) {
            return EINVAL;
        }
        memcpy(&ec, data, sizeof(ec));
        ec.text[sizeof(ec.text) - 1] = '\0';
        for (size_t i = 0; ec.text[i] != '\0'; i++) {
            ec.text[i] = (char)toupper((unsigned char)ec.text[i]);
        }
        ret = (int)strlen(ec.text);
        memcpy(data, &ec, sizeof(ec));
        out = sizeof(ec);
        break;
    }
    default:
        return ENOTTY;
    }
    memset(&msg->o, 0, sizeof(msg->o));
    msg->o.ret_val = ret;
    msg->o.nbytes = (uint32_t)out;
    return _RESMGR_PTR(ctp, &msg->o, sizeof(msg->o) + out);
}

int main(int argc, char **argv)
{
    const char *name = "spike_demo";
    unsigned mode = 0666;
    int owner = 0;
    int opt;
    while ((opt = getopt(argc, argv, "n:d:m:o:")) != -1) {
        switch (opt) {
        case 'n': name = optarg; break;
        case 'd': delay_ms = (unsigned)strtoul(optarg, NULL, 10); break;
        case 'm': mode = (unsigned)strtoul(optarg, NULL, 8); break;
        case 'o': owner = atoi(optarg); break;
        default:
            (void)fprintf(stderr, "usage: demo_dev [-n name] [-d delay_ms] [-m mode] [-o uid]\n");
            return 2;
        }
    }
    char path[128];
    (void)snprintf(path, sizeof(path), "/dev/%s", name);
    dispatch_t *dpp = dispatch_create();
    if (dpp == NULL) {
        perror("dispatch_create");
        return 1;
    }
    static resmgr_connect_funcs_t cf;
    static resmgr_io_funcs_t iof;
    static iofunc_attr_t attr;
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &cf, _RESMGR_IO_NFUNCS, &iof);
    iof.read = demo_read;
    iof.devctl = demo_devctl;
    iofunc_attr_init(&attr, S_IFCHR | mode, NULL, NULL);
    attr.uid = (uid_t)owner;
    attr.gid = (gid_t)owner;
    resmgr_attr_t ra;
    memset(&ra, 0, sizeof(ra));
    ra.nparts_max = 1;
    ra.msg_max_size = 2048;
    if (resmgr_attach(dpp, &ra, path, _FTYPE_ANY, 0, &cf, &iof, &attr) == -1) {
        (void)fprintf(stderr, "demo_dev: cannot attach %s: %s (needs root or the pathspace ability)\n",
                      path, strerror(errno));
        return 1;
    }
    (void)fprintf(stderr, "demo_dev: serving %s mode %03o owner %d delay %u ms\n", path, mode, owner, delay_ms);
    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    if (ctp == NULL) {
        perror("dispatch_context_alloc");
        return 1;
    }
    for (;;) {
        if (dispatch_block(ctp) == NULL) {
            if (errno == EINTR) {
                continue;
            }
            perror("dispatch_block");
            return 1;
        }
        (void)dispatch_handler(ctp);
    }
}
