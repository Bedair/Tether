/* SPDX-License-Identifier: Apache-2.0 */
/* Codelab step 3: deferred replies, a deadline per request, and client unblocks (docs/CODELAB.md).
 *
 * Step 2, but a read no longer runs on the receive thread. fwd_read() hands the request to a reader
 * thread and returns _RESMGR_NOREPLY, so the receive loop keeps serving other clients. The reader
 * arms TimerTimeout() for the deadline, so a read that the real file never answers comes back with
 * ETIMEDOUT. If the client gives up first (a signal or its own TimerTimeout()), the kernel sends us an
 * unblock pulse and fwd_unblock() answers EINTR at once.
 * Build: qcc -Vgcc_ntox86_64 -std=gnu17 -Wall -Wextra -Werror -o step3_deadline step3_deadline.c
 * Run:   sudo on -u qnxuser -A nonroot,allow,pathspace ./step3_deadline /fwd /tmp/codelab 2000 &
 */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>

/* Our own open control block (OCB) type. The macros tell the resource-manager headers to use it in
 * every handler signature, so they must come before those headers. */
struct fwd_ocb;
#define IOFUNC_OCB_T struct fwd_ocb
#define RESMGR_OCB_T struct fwd_ocb
#include <sys/iofunc.h> /* before dispatch.h: it sets RESMGR_HANDLE_T to iofunc_attr_t */
#include <sys/dispatch.h>
#include <sys/neutrino.h>

struct fwd_ocb {
    iofunc_ocb_t hdr; /* first: the iofunc defaults treat our OCB as an iofunc_ocb_t */
    int          fd;  /* the real file, opened in fwd_open() */
};

#define FWD_MAX_IO   65536
#define FWD_MAX_JOBS 16 /* reads waiting at the same time; one more gets EAGAIN */

/* One deferred read. The client is identified by its receive id (rcvid); exactly one reply per rcvid. */
struct job {
    int     used;
    int     replied; /* the client has its answer (from the reader or from fwd_unblock()) */
    rcvid_t rcvid;
    int     fd;      /* our own dup() of the client's file: a close cannot pull it away from the reader */
    size_t  nbytes;
};

static struct job      jobs[FWD_MAX_JOBS];
static pthread_mutex_t jobs_lock = PTHREAD_MUTEX_INITIALIZER;
static uint64_t        deadline_ms = 2000;

static resmgr_connect_funcs_t connect_funcs;
static resmgr_io_funcs_t      io_funcs;
static iofunc_attr_t          attr;
static const char            *target = "/tmp/codelab";
static char                   iobuf[FWD_MAX_IO]; /* writes: one receive thread, one buffer */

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

/* Reader thread: the blocking read, bounded by the deadline, then the one reply. */
static void *reader_main(void *arg)
{
    struct job *j = arg;
    char *buf = malloc(j->nbytes > 0 ? j->nbytes : 1);
    ssize_t n = -1;
    int e = ENOMEM;
    if (buf != NULL) {
        struct timespec t0, t1;
        (void)clock_gettime(CLOCK_MONOTONIC, &t0);
        /* The kernel bounds this thread's next blocking call: the message to the file's server. */
        uint64_t ns = deadline_ms * 1000000u;
        (void)TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, NULL, &ns, NULL);
        n = read(j->fd, buf, j->nbytes);
        e = errno;
        (void)clock_gettime(CLOCK_MONOTONIC, &t1);
        int64_t took_ms = (int64_t)(t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000;
        /* A server that asked for unblock pulses (most do) decides how a timed-out call ends: the pipe
         * manager answers EINTR. We know our deadline passed, so the client gets ETIMEDOUT. */
        if (n == -1 && e == EINTR && took_ms >= (int64_t)deadline_ms) {
            e = ETIMEDOUT;
        }
    }
    (void)pthread_mutex_lock(&jobs_lock);
    if (!j->replied) {
        j->replied = 1;
        if (n >= 0) {
            (void)MsgReply(j->rcvid, n, buf, (size_t)n);
        } else {
            (void)MsgError(j->rcvid, e);
        }
    }
    (void)close(j->fd);
    j->used = 0;
    (void)pthread_mutex_unlock(&jobs_lock);
    free(buf);
    return NULL;
}

static int fwd_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb)
{
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) {
        return ENOSYS;
    }
    (void)pthread_mutex_lock(&jobs_lock);
    struct job *j = NULL;
    for (int i = 0; i < FWD_MAX_JOBS && j == NULL; i++) {
        if (!jobs[i].used) {
            j = &jobs[i];
        }
    }
    if (j == NULL) {
        (void)pthread_mutex_unlock(&jobs_lock);
        return EAGAIN; /* bounded: never an unlimited number of threads */
    }
    int fd = dup(ocb->fd);
    if (fd == -1) {
        int e = errno;
        (void)pthread_mutex_unlock(&jobs_lock);
        return e;
    }
    *j = (struct job){ 1, 0, ctp->rcvid, fd, msg->i.nbytes < FWD_MAX_IO ? msg->i.nbytes : FWD_MAX_IO };
    pthread_attr_t at;
    pthread_t tid;
    (void)pthread_attr_init(&at);
    (void)pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    int r = pthread_create(&tid, &at, reader_main, j);
    (void)pthread_attr_destroy(&at);
    if (r != 0) {
        (void)close(fd);
        j->used = 0;
        (void)pthread_mutex_unlock(&jobs_lock);
        return r;
    }
    (void)pthread_mutex_unlock(&jobs_lock);
    return _RESMGR_NOREPLY; /* the reader thread replies later */
}

/* The client wants to stop waiting (a signal, or its own TimerTimeout()). */
static int fwd_unblock(resmgr_context_t *ctp, io_pulse_t *msg, RESMGR_OCB_T *ocb)
{
    /* The default handles requests that are not ours (for example a blocked lock). */
    int st = iofunc_unblock_default(ctp, msg, &ocb->hdr);
    if (st != _RESMGR_DEFAULT) {
        return st;
    }
    (void)pthread_mutex_lock(&jobs_lock);
    for (int i = 0; i < FWD_MAX_JOBS; i++) {
        struct job *j = &jobs[i];
        if (!j->used || j->replied || j->rcvid != ctp->rcvid) {
            continue;
        }
        /* The documented race check: is the unblock request still pending for this client? */
        struct _msg_info info;
        if (MsgInfo(ctp->rcvid, &info) != -1 && (info.flags & _NTO_MI_UNBLOCK_REQ) != 0) {
            j->replied = 1; /* the reader's late result is dropped */
            (void)MsgError(ctp->rcvid, EINTR);
        }
        break;
    }
    (void)pthread_mutex_unlock(&jobs_lock);
    return _RESMGR_NOREPLY;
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
    if (argc > 3) {
        deadline_ms = strtoull(argv[3], NULL, 10);
        if (deadline_ms == 0 || deadline_ms > 60000) {
            fprintf(stderr, "step3_deadline: deadline '%s' ms is out of range. fix: give 1 to 60000\n", argv[3]);
            return 1;
        }
    }
    dispatch_t *dpp = dispatch_create();
    if (dpp == NULL) {
        fprintf(stderr, "step3_deadline: dispatch_create: %s\n", strerror(errno));
        return 1;
    }
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_funcs, _RESMGR_IO_NFUNCS, &io_funcs);
    connect_funcs.open = fwd_open;
    io_funcs.read = fwd_read;
    io_funcs.write = fwd_write;
    io_funcs.lseek = fwd_lseek;
    io_funcs.stat = fwd_stat;
    io_funcs.close_ocb = fwd_close;
    io_funcs.unblock = fwd_unblock;
    iofunc_attr_init(&attr, S_IFDIR | 0555, NULL, NULL);

    if (resmgr_attach(dpp, NULL, mount, _FTYPE_ANY, _RESMGR_FLAG_DIR, &connect_funcs, &io_funcs, &attr) == -1) {
        fprintf(stderr, "step3_deadline: resmgr_attach(%s): %s. fix: run as root, or add the path-space "
                        "ability: sudo on -u qnxuser -A nonroot,allow,pathspace ./step3_deadline\n",
                mount, strerror(errno));
        return 1;
    }
    printf("step3_deadline: %s -> %s, deadline %llu ms\n", mount, target, (unsigned long long)deadline_ms);
    (void)fflush(stdout);

    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    if (ctp == NULL) {
        fprintf(stderr, "step3_deadline: dispatch_context_alloc: %s\n", strerror(errno));
        return 1;
    }
    for (;;) {
        if (dispatch_block(ctp) == NULL) {
            if (errno == EINTR) {
                continue;
            }
            fprintf(stderr, "step3_deadline: dispatch_block: %s\n", strerror(errno));
            return 1;
        }
        (void)dispatch_handler(ctp);
    }
}
