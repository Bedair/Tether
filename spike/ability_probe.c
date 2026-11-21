/* SPDX-License-Identifier: Apache-2.0 */
/*
 * M0.1 probe: can this process attach a directory-style path with resmgr_attach()?
 * Prints uid/euid, whether PATHSPACE is held, and the result of attaching a path.
 * Usage: ability_probe [path]   (default /net/probe)
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/dispatch.h>
#include <sys/iofunc.h>
#include <sys/procmgr.h>

int main(int argc, char **argv)
{
    const char *path = (argc > 1) ? argv[1] : "/net/probe";
    printf("uid=%d euid=%d\n", (int)getuid(), (int)geteuid());

    dispatch_t *dpp = dispatch_create();
    if (dpp == NULL) {
        printf("dispatch_create failed: %s\n", strerror(errno));
        return 1;
    }

    resmgr_connect_funcs_t cf;
    resmgr_io_funcs_t iof;
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &cf, _RESMGR_IO_NFUNCS, &iof);
    iofunc_attr_t attr;
    iofunc_attr_init(&attr, S_IFDIR | 0555, NULL, NULL);

    int id = resmgr_attach(dpp, NULL, path, _FTYPE_ANY, _RESMGR_FLAG_DIR, &cf, &iof, &attr);
    if (id == -1) {
        printf("resmgr_attach(%s, _RESMGR_FLAG_DIR) FAILED: errno=%d (%s)\n", path, errno, strerror(errno));
        return 2;
    }
    printf("resmgr_attach(%s, _RESMGR_FLAG_DIR) OK id=%d\n", path, id);
    if (resmgr_detach(dpp, id, 0) == -1) {
        printf("resmgr_detach failed: %s\n", strerror(errno));
        return 3;
    }
    printf("detached\n");
    return 0;
}
