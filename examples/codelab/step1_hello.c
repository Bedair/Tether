/* SPDX-License-Identifier: Apache-2.0 */
/* Codelab step 1: the smallest useful resource manager (docs/CODELAB.md).
 *
 * Attaches one name in the path space (default /dev/codelab_hello). Every open, stat and close is
 * handled by the iofunc defaults; only read is ours: it returns a fixed line of text.
 * Build: qcc -Vgcc_ntox86_64 -std=gnu17 -Wall -Wextra -Werror -o step1_hello step1_hello.c
 * Run:   sudo on -u qnxuser -A nonroot,allow,pathspace ./step1_hello &
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>
/* iofunc.h first: it sets the handler types (RESMGR_OCB_T, RESMGR_HANDLE_T) that dispatch.h uses. */
#include <sys/iofunc.h>
#include <sys/dispatch.h>

static char text[] = "hello from a QNX resource manager\n";

static resmgr_connect_funcs_t connect_funcs;
static resmgr_io_funcs_t      io_funcs;
static iofunc_attr_t          attr;

static int hello_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb)
{
    /* Checks that the client opened for reading. */
    int status = iofunc_read_verify(ctp, msg, ocb, NULL);
    if (status != EOK) {
        return status;
    }
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) {
        return ENOSYS; /* pread() and other special reads are not supported */
    }
    size_t len = sizeof(text) - 1;
    size_t pos = (size_t)ocb->offset < len ? (size_t)ocb->offset : len;
    size_t n = len - pos;
    if (n > msg->i.nbytes) {
        n = msg->i.nbytes;
    }
    ocb->offset += (off_t)n;
    /* The reply: status = byte count, data = one part pointing at our text. */
    _IO_SET_READ_NBYTES(ctp, n);
    SETIOV(ctp->iov, text + pos, n);
    return _RESMGR_NPARTS(n > 0 ? 1 : 0);
}

int main(int argc, char **argv)
{
    const char *name = argc > 1 ? argv[1] : "/dev/codelab_hello";
    dispatch_t *dpp = dispatch_create();
    if (dpp == NULL) {
        fprintf(stderr, "step1_hello: dispatch_create: %s\n", strerror(errno));
        return 1;
    }
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_funcs, _RESMGR_IO_NFUNCS, &io_funcs);
    io_funcs.read = hello_read;
    iofunc_attr_init(&attr, S_IFREG | 0444, NULL, NULL);
    attr.nbytes = sizeof(text) - 1; /* what stat() and ls -l report as the size */

    if (resmgr_attach(dpp, NULL, name, _FTYPE_ANY, 0, &connect_funcs, &io_funcs, &attr) == -1) {
        fprintf(stderr, "step1_hello: resmgr_attach(%s): %s. fix: run as root, or add the path-space "
                        "ability: sudo on -u qnxuser -A nonroot,allow,pathspace ./step1_hello\n",
                name, strerror(errno));
        return 1;
    }
    printf("step1_hello: serving %s\n", name);
    (void)fflush(stdout);

    /* Single-threaded receive loop: block for a message, then run the matching handler. */
    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    if (ctp == NULL) {
        fprintf(stderr, "step1_hello: dispatch_context_alloc: %s\n", strerror(errno));
        return 1;
    }
    for (;;) {
        if (dispatch_block(ctp) == NULL) {
            if (errno == EINTR) {
                continue;
            }
            fprintf(stderr, "step1_hello: dispatch_block: %s\n", strerror(errno));
            return 1;
        }
        (void)dispatch_handler(ctp);
    }
}
