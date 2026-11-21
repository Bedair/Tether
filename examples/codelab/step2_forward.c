/* SPDX-License-Identifier: Apache-2.0 */
/* Codelab step 2: a forwarding resource manager (docs/CODELAB.md).
 *
 * Attaches a folder in the path space (default /fwd) with _RESMGR_FLAG_DIR, so every path below it
 * arrives here. Each open is forwarded to the same name below a target folder (default /tmp/codelab),
 * and read, write, lseek, fstat and close on that handle go to the real file. Synchronous: one slow
 * file stalls every client (step 3 fixes that).
 * Build: qcc -Vgcc_ntox86_64 -std=gnu17 -Wall -Wextra -Werror -o step2_forward step2_forward.c
 * Run:   sudo on -u qnxuser -A nonroot,allow,pathspace ./step2_forward /fwd /tmp/codelab &
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

/* Our own open control block (OCB) type. The macros tell the resource-manager headers to use it in
 * every handler signature, so they must come before those headers. */
struct fwd_ocb;
#define IOFUNC_OCB_T struct fwd_ocb
#define RESMGR_OCB_T struct fwd_ocb
#include <sys/iofunc.h> /* before dispatch.h: it sets RESMGR_HANDLE_T to iofunc_attr_t */
#include <sys/dispatch.h>

struct fwd_ocb {
    iofunc_ocb_t hdr; /* first: the iofunc defaults treat our OCB as an iofunc_ocb_t */
    int          fd;  /* the real file, opened in fwd_open() */
};

#define FWD_MAX_IO 65536

static resmgr_connect_funcs_t connect_funcs;
static resmgr_io_funcs_t      io_funcs;
static iofunc_attr_t          attr;
static const char            *target = "/tmp/codelab";
static char                   iobuf[FWD_MAX_IO]; /* one receive thread, so one buffer is enough */

/* The remainder of the path ("" for the folder itself) below the target folder. Refuses "..". */
static int target_path(const char *rest, char *out, size_t cap)
{
    const char *p = rest;
    while (*p != '\0') {
        size_t len = strcspn(p, "/"); /* one path component */
        if (len == 2 && p[0] == '.' && p[1] == '.') {
            return EACCES;
        }
        p += len;
        if (*p == '/') {
            p++;
        }
    }
    int n = snprintf(out, cap, "%s/%s", target, rest);
    return (n < 0 || (size_t)n >= cap) ? ENAMETOOLONG : EOK;
}

static int fwd_open(resmgr_context_t *ctp, io_open_t *msg, iofunc_attr_t *handle, void *extra)
{
    (void)extra;
    uint16_t st = msg->connect.subtype;
    if (st != _IO_CONNECT_OPEN && st != _IO_CONNECT_COMBINE && st != _IO_CONNECT_COMBINE_CLOSE) {
        return ENOSYS;
    }
    char path[PATH_MAX];
    int e = target_path(msg->connect.path, path, sizeof(path));
    if (e != EOK) {
        return e;
    }
    /* ioflag is the client's open flags with the access mode plus one (_IO_FLAG_RD, _IO_FLAG_WR). */
    uint32_t ioflag = msg->connect.ioflag;
    int oflag;
    switch (ioflag & (_IO_FLAG_RD | _IO_FLAG_WR)) {
    case _IO_FLAG_WR: oflag = O_WRONLY; break;
    case _IO_FLAG_RD | _IO_FLAG_WR: oflag = O_RDWR; break;
    default: oflag = O_RDONLY; break;
    }
    oflag |= (int)(ioflag & (O_APPEND | O_CREAT | O_TRUNC | O_EXCL | O_NONBLOCK));
    int fd = open(path, oflag, (mode_t)(msg->connect.mode & 0777));
    if (fd == -1) {
        return errno;
    }
    struct fwd_ocb *ocb = calloc(1, sizeof(*ocb));
    if (ocb == NULL) {
        (void)close(fd);
        return ENOMEM;
    }
    ocb->hdr.attr = handle;
    ocb->hdr.ioflag = ioflag;
    ocb->fd = fd;
    /* Bind the OCB to the client's new file descriptor; later messages on it bring this OCB along. */
    if (resmgr_open_bind(ctp, ocb, &io_funcs) == -1) {
        e = errno;
        (void)close(fd);
        free(ocb);
        return e;
    }
    return EOK;
}

static int fwd_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb)
{
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) {
        return ENOSYS;
    }
    size_t want = msg->i.nbytes < FWD_MAX_IO ? msg->i.nbytes : FWD_MAX_IO;
    ssize_t n = read(ocb->fd, iobuf, want);
    if (n == -1) {
        return errno;
    }
    (void)MsgReply(ctp->rcvid, n, iobuf, (size_t)n);
    return _RESMGR_NOREPLY; /* we replied ourselves */
}

static int fwd_write(resmgr_context_t *ctp, io_write_t *msg, RESMGR_OCB_T *ocb)
{
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) {
        return ENOSYS;
    }
    /* Trust the real message size, not the length the client wrote in the header. */
    ssize_t avail = ctp->info.srcmsglen - (ssize_t)ctp->offset - (ssize_t)sizeof(msg->i);
    if (avail < 0) {
        return EBADMSG;
    }
    size_t n = msg->i.nbytes;
    if (n > (size_t)avail) {
        n = (size_t)avail;
    }
    if (n > FWD_MAX_IO) {
        n = FWD_MAX_IO; /* a short write: the client's libc sends the rest */
    }
    if (resmgr_msgget(ctp, iobuf, n, sizeof(msg->i)) != (ssize_t)n) {
        return EFAULT;
    }
    ssize_t w = write(ocb->fd, iobuf, n);
    if (w == -1) {
        return errno;
    }
    _IO_SET_WRITE_NBYTES(ctp, w);
    return EOK;
}

static int fwd_lseek(resmgr_context_t *ctp, io_lseek_t *msg, RESMGR_OCB_T *ocb)
{
    off_t r = lseek(ocb->fd, (off_t)msg->i.offset, msg->i.whence);
    if (r == -1) {
        return errno;
    }
    msg->o = (uint64_t)r;
    return _RESMGR_PTR(ctp, &msg->o, sizeof(msg->o));
}

static int fwd_stat(resmgr_context_t *ctp, io_stat_t *msg, RESMGR_OCB_T *ocb)
{
    struct stat st;
    if (fstat(ocb->fd, &st) == -1) {
        return errno;
    }
    /* QNX 8.0: the reply status of _IO_STAT names the stat layout. With 0 libc assumes an old layout. */
    (void)MsgReply(ctp->rcvid, _STAT_FORM_T64_2008, &st, sizeof(st));
    (void)msg;
    return _RESMGR_NOREPLY;
}

static int fwd_close(resmgr_context_t *ctp, void *reserved, RESMGR_OCB_T *ocb)
{
    (void)ctp;
    (void)reserved;
    (void)close(ocb->fd);
    free(ocb);
    return EOK;
}

int main(int argc, char **argv)
{
    const char *mount = argc > 1 ? argv[1] : "/fwd";
    if (argc > 2) {
        target = argv[2];
    }
    dispatch_t *dpp = dispatch_create();
    if (dpp == NULL) {
        fprintf(stderr, "step2_forward: dispatch_create: %s\n", strerror(errno));
        return 1;
    }
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_funcs, _RESMGR_IO_NFUNCS, &io_funcs);
    connect_funcs.open = fwd_open;
    io_funcs.read = fwd_read;
    io_funcs.write = fwd_write;
    io_funcs.lseek = fwd_lseek;
    io_funcs.stat = fwd_stat;
    io_funcs.close_ocb = fwd_close;
    iofunc_attr_init(&attr, S_IFDIR | 0555, NULL, NULL);

    if (resmgr_attach(dpp, NULL, mount, _FTYPE_ANY, _RESMGR_FLAG_DIR, &connect_funcs, &io_funcs, &attr) == -1) {
        fprintf(stderr, "step2_forward: resmgr_attach(%s): %s. fix: run as root, or add the path-space "
                        "ability: sudo on -u qnxuser -A nonroot,allow,pathspace ./step2_forward\n",
                mount, strerror(errno));
        return 1;
    }
    printf("step2_forward: %s -> %s\n", mount, target);
    (void)fflush(stdout);

    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    if (ctp == NULL) {
        fprintf(stderr, "step2_forward: dispatch_context_alloc: %s\n", strerror(errno));
        return 1;
    }
    for (;;) {
        if (dispatch_block(ctp) == NULL) {
            if (errno == EINTR) {
                continue;
            }
            fprintf(stderr, "step2_forward: dispatch_block: %s\n", strerror(errno));
            return 1;
        }
        (void)dispatch_handler(ctp);
    }
}
