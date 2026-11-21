/* SPDX-License-Identifier: Apache-2.0 */
/*
 * M0 spike: forwarding resource manager (the "proxy" role of tetherd).
 *
 * Attaches a directory-style path (default /net/local) with _RESMGR_FLAG_DIR. Every open below it
 * is forwarded to a backend:
 *   -L            local backend: the same path on this node (M0.2, M0.3)
 *   -R host:port  TCP backend: an exporter on another node (M0.5)
 *
 * Replies are deferred: a handler queues a job, returns _RESMGR_NOREPLY, and a worker thread
 * replies with MsgReply()/MsgError() when the backend answers. Every job has a deadline; a reaper
 * thread replies ETIMEDOUT when it passes. Client unblocks (signals, TimerTimeout) are answered
 * with EINTR from the unblock handlers after the documented _NTO_MI_UNBLOCK_REQ check.
 * Combined messages (open + io in one MsgSend) are served synchronously from the handler thread,
 * because the resource manager library processes the io part after the open handler returns.
 *
 * SPIKE ONLY: kept small. See spike/SPIKE.md and docs/M0_RESULT.md.
 */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

struct pocb;
#define IOFUNC_OCB_T        struct pocb
#define RESMGR_OCB_T        struct pocb
#define THREAD_POOL_PARAM_T dispatch_context_t
#include <sys/iofunc.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>

#include "wire.h"

#define MAX_JOBS     64
#define NWORKERS     16

struct pocb {
    iofunc_ocb_t hdr;     /* must be first: the iofunc defaults (dup, close_dup) use it */
    uint32_t     handle;  /* backend handle */
    int          refs;    /* OCB reference + one per queued job; guarded by g.lock */
};

enum jmode { J_DEFERRED, J_SYNC };
enum jkind { K_OPEN, K_READ, K_READDIR, K_WRITE, K_LSEEK, K_FSTAT, K_STAT, K_DEVCTL };

struct job {
    int            used;
    int            queued;
    enum jmode     mode;
    enum jkind     kind;
    rcvid_t        rcvid;
    int            replied;      /* client has been answered (by worker, reaper or unblock) */
    int            done;         /* backend call finished (sync mode) */
    int            cancel_errno; /* why it was answered early: ETIMEDOUT or EINTR */
    uint64_t       deadline;     /* monotonic ms */
    struct pocb   *ocb;          /* io jobs: holds one reference */
    /* open binding: saved context so the worker can call resmgr_open_bind() */
    int            ctp_id;
    struct _msg_info info;
    int            ioflag;
    /* request and reply */
    struct sp_req  req;
    struct sp_rep  rep;
    void          *inbuf;
    void          *outbuf;
    pthread_cond_t cv;
};

static struct {
    pthread_mutex_t lock;
    pthread_cond_t  qcv;
    struct job      jobs[MAX_JOBS];
    int             queue[MAX_JOBS];
    int             qhead, qlen;
    struct backend  be;
    struct local_session *local;
    struct tcp_link *tcp;
    dispatch_t     *dpp;
    resmgr_io_funcs_t io_funcs;
    resmgr_connect_funcs_t connect_funcs;
    iofunc_attr_t   attr;
    uint32_t        deadline_ms;
    const char     *mount;
    atomic_uint     next_id;
    /* counters, guarded by lock */
    long live_ocbs, total_jobs, by_worker, by_reaper, by_unblock, late_results, busy_rejects;
    int  verbose;
} g;

static void logmsg(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    (void)fprintf(stderr, "[proxy %llu] ", (unsigned long long)sp_now_ms());
    (void)vfprintf(stderr, fmt, ap);
    (void)fputc('\n', stderr);
    va_end(ap);
}

/* ---------- OCB references ---------- */

static void ocb_unref_locked(struct pocb *o, uint32_t *close_handle)
{
    *close_handle = 0;
    if (--o->refs == 0) {
        *close_handle = o->handle;
        free(o);
        g.live_ocbs--;
    }
}

static void backend_close(uint32_t handle)
{
    if (handle == 0) {
        return;
    }
    struct sp_req req;
    struct sp_rep rep;
    memset(&req, 0, sizeof(req));
    memset(&rep, 0, sizeof(rep));
    req.h.magic = SP_MAGIC;
    req.h.type = SP_CLOSE;
    req.h.id = atomic_fetch_add(&g.next_id, 1u);
    req.h.handle = handle;
    req.h.deadline_ms = g.deadline_ms;
    int r = g.be.call(g.be.ctx, &req, &rep);
    if (r != 0 || rep.h.status != 0) {
        logmsg("close of remote handle %u failed: %s", handle,
               strerror(r != 0 ? -r : -rep.h.status));
    }
}

static void ocb_unref(struct pocb *o)
{
    uint32_t h;
    (void)pthread_mutex_lock(&g.lock);
    ocb_unref_locked(o, &h);
    (void)pthread_mutex_unlock(&g.lock);
    backend_close(h);
}

/* ---------- jobs ---------- */

/* Allocate a job slot. Caller holds g.lock. */
static struct job *job_alloc_locked(void)
{
    for (int i = 0; i < MAX_JOBS; i++) {
        struct job *j = &g.jobs[i];
        if (!j->used) {
            pthread_cond_t cv = j->cv;
            memset(j, 0, sizeof(*j));
            j->cv = cv;
            j->used = 1;
            return j;
        }
    }
    g.busy_rejects++;
    return NULL;
}

static void job_free_locked(struct job *j)
{
    free(j->inbuf);
    free(j->outbuf);
    j->inbuf = NULL;
    j->outbuf = NULL;
    j->used = 0;
}

/* Create a job for request type t. in/inlen is copied; outcap bytes of reply space. */
static struct job *job_new(enum jmode mode, enum jkind kind, uint16_t t, struct pocb *ocb,
                           const void *in, size_t inlen, size_t outcap, int *err)
{
    void *inbuf = NULL, *outbuf = NULL;
    if (inlen > 0) {
        inbuf = malloc(inlen);
        if (inbuf == NULL) {
            *err = ENOMEM;
            return NULL;
        }
        memcpy(inbuf, in, inlen);
    }
    if (outcap > 0) {
        outbuf = malloc(outcap);
        if (outbuf == NULL) {
            free(inbuf);
            *err = ENOMEM;
            return NULL;
        }
    }
    (void)pthread_mutex_lock(&g.lock);
    struct job *j = job_alloc_locked();
    if (j == NULL) {
        (void)pthread_mutex_unlock(&g.lock);
        free(inbuf);
        free(outbuf);
        *err = EAGAIN;
        return NULL;
    }
    j->mode = mode;
    j->kind = kind;
    j->inbuf = inbuf;
    j->outbuf = outbuf;
    j->deadline = sp_now_ms() + g.deadline_ms;
    j->req.h.magic = SP_MAGIC;
    j->req.h.type = t;
    j->req.h.id = atomic_fetch_add(&g.next_id, 1u);
    j->req.h.len = (uint32_t)inlen;
    j->req.h.deadline_ms = g.deadline_ms;
    j->req.in = inbuf;
    j->rep.out = outbuf;
    j->rep.outcap = outcap;
    if (ocb != NULL) {
        j->ocb = ocb;
        j->req.h.handle = ocb->handle;
        ocb->refs++;
    }
    g.total_jobs++;
    (void)pthread_mutex_unlock(&g.lock);
    if (g.verbose) {
        logmsg("request %u: type %u handle %u len %zu", j->req.h.id, t, j->req.h.handle, inlen);
    }
    return j;
}

static void job_submit(struct job *j, rcvid_t rcvid)
{
    (void)pthread_mutex_lock(&g.lock);
    j->rcvid = rcvid;
    j->queued = 1;
    int idx = (int)(j - g.jobs);
    g.queue[(g.qhead + g.qlen) % MAX_JOBS] = idx;
    g.qlen++;
    (void)pthread_cond_signal(&g.qcv);
    (void)pthread_mutex_unlock(&g.lock);
}

/* Send the reply for a finished deferred job. Caller holds g.lock and has set j->replied. */
static void reply_deferred_locked(struct job *j)
{
    rcvid_t r = j->rcvid;
    int st = j->rep.h.status;
    if (st < 0) {
        (void)MsgError(r, -st);
        return;
    }
    switch (j->kind) {
    case K_OPEN: {
        struct pocb *o = calloc(1, sizeof(*o));
        if (o == NULL) {
            (void)MsgError(r, ENOMEM);
            j->ocb = NULL;
            break;
        }
        o->hdr.attr = &g.attr;
        o->hdr.ioflag = (uint32_t)j->ioflag;
        o->handle = (uint32_t)st;
        o->refs = 1;
        /* Bind from the worker: resmgr_open_bind() uses only ctp->id and ctp->info. */
        resmgr_context_t ctx;
        memset(&ctx, 0, sizeof(ctx));
        ctx.rcvid = r;
        ctx.info = j->info;
        ctx.id = j->ctp_id;
        ctx.dpp = g.dpp;
        if (resmgr_open_bind(&ctx, o, &g.io_funcs) == -1) {
            int e = errno;
            free(o);
            logmsg("resmgr_open_bind from worker failed: %s", strerror(e));
            (void)MsgError(r, e);
            j->cancel_errno = e; /* the worker closes the remote handle */
            break;
        }
        g.live_ocbs++;
        (void)MsgReply(r, EOK, NULL, 0);
        break;
    }
    case K_READ:
    case K_READDIR:
        (void)MsgReply(r, st, j->outbuf, j->rep.h.len);
        break;
    case K_WRITE:
        (void)MsgReply(r, st, NULL, 0);
        break;
    case K_LSEEK: {
        uint64_t off = (uint64_t)j->rep.h.off;
        (void)MsgReply(r, EOK, &off, sizeof(off));
        break;
    }
    case K_FSTAT:
    case K_STAT:
        /* QNX 8.0: the reply status of _IO_STAT is the stat form, not EOK. Status 0 means
         * _STAT_FORM_UNSET and libc then converts from a legacy layout (times come out wrong). */
        (void)MsgReply(r, _STAT_FORM_T64_2008, j->outbuf, j->rep.h.len);
        break;
    case K_DEVCTL: {
        struct _io_devctl_reply o;
        memset(&o, 0, sizeof(o));
        o.ret_val = (int32_t)j->rep.h.a;
        o.nbytes = j->rep.h.len;
        iov_t iov[2];
        SETIOV(&iov[0], &o, sizeof(o));
        SETIOV(&iov[1], j->outbuf, j->rep.h.len);
        (void)MsgReplyv(r, EOK, iov, 2);
        break;
    }
    }
}

static void *worker_main(void *arg)
{
    (void)arg;
    for (;;) {
        (void)pthread_mutex_lock(&g.lock);
        while (g.qlen == 0) {
            (void)pthread_cond_wait(&g.qcv, &g.lock);
        }
        struct job *j = &g.jobs[g.queue[g.qhead]];
        g.qhead = (g.qhead + 1) % MAX_JOBS;
        g.qlen--;
        j->queued = 0;
        (void)pthread_mutex_unlock(&g.lock);

        int r = g.be.call(g.be.ctx, &j->req, &j->rep);
        if (r != 0) {
            j->rep.h.status = r; /* transport failure: ENOTCONN, EHOSTDOWN, ETIMEDOUT */
        }

        uint32_t close_h = 0, unref_h = 0;
        (void)pthread_mutex_lock(&g.lock);
        if (j->mode == J_SYNC) {
            j->done = 1;
            (void)pthread_cond_signal(&j->cv);
            (void)pthread_mutex_unlock(&g.lock);
            continue; /* the waiting handler thread replies and frees the job */
        }
        if (!j->replied) {
            j->replied = 1;
            g.by_worker++;
            reply_deferred_locked(j);
        } else {
            g.late_results++;
        }
        /* A successful open whose client was already answered (timeout, unblock, bind failure)
         * leaves a remote handle nobody owns: close it. */
        if (j->kind == K_OPEN && j->rep.h.status > 0 && j->cancel_errno != 0) {
            close_h = (uint32_t)j->rep.h.status;
        }
        if (j->ocb != NULL) {
            ocb_unref_locked(j->ocb, &unref_h);
        }
        job_free_locked(j);
        (void)pthread_mutex_unlock(&g.lock);
        backend_close(close_h);
        backend_close(unref_h);
    }
    return NULL;
}

/* Answer deferred jobs whose deadline has passed. */
static void *reaper_main(void *arg)
{
    (void)arg;
    for (;;) {
        (void)usleep(10 * 1000);
        uint64_t now = sp_now_ms();
        (void)pthread_mutex_lock(&g.lock);
        for (int i = 0; i < MAX_JOBS; i++) {
            struct job *j = &g.jobs[i];
            if (j->used && j->mode == J_DEFERRED && !j->replied && j->rcvid != 0 && now >= j->deadline) {
                j->replied = 1;
                j->cancel_errno = ETIMEDOUT;
                g.by_reaper++;
                (void)MsgError(j->rcvid, ETIMEDOUT);
                if (g.verbose) {
                    logmsg("deadline: request %u answered ETIMEDOUT", j->req.h.id);
                }
            } else if (j->used && j->mode == J_SYNC && !j->done && now >= j->deadline) {
                (void)pthread_cond_signal(&j->cv);
            }
        }
        (void)pthread_mutex_unlock(&g.lock);
    }
    return NULL;
}

/* Wait in the handler thread for a sync job. Returns 0 or an errno; the caller frees the job. */
static int job_wait_sync(struct job *j, rcvid_t rcvid)
{
    job_submit(j, rcvid);
    (void)pthread_mutex_lock(&g.lock);
    while (!j->done && j->cancel_errno == 0 && sp_now_ms() < j->deadline) {
        (void)pthread_cond_wait(&j->cv, &g.lock);
    }
    int e = 0;
    if (!j->done) { /* if the backend finished, its result wins over a late unblock */
        e = (j->cancel_errno != 0) ? j->cancel_errno : ETIMEDOUT;
        /* Hand the job over to the worker: it is now deferred and already answered. */
        j->mode = J_DEFERRED;
        j->replied = 1;
        j->cancel_errno = e;
        g.by_reaper += (e == ETIMEDOUT);
    }
    (void)pthread_mutex_unlock(&g.lock);
    return e;
}

static void job_release_sync(struct job *j)
{
    uint32_t h = 0;
    (void)pthread_mutex_lock(&g.lock);
    if (j->ocb != NULL) {
        ocb_unref_locked(j->ocb, &h);
    }
    job_free_locked(j);
    (void)pthread_mutex_unlock(&g.lock);
    backend_close(h);
}

/* ---------- unblock ---------- */

static int handle_unblock(resmgr_context_t *ctp)
{
    struct _msg_info info;
    (void)pthread_mutex_lock(&g.lock);
    for (int i = 0; i < MAX_JOBS; i++) {
        struct job *j = &g.jobs[i];
        if (!j->used || j->rcvid != ctp->rcvid || j->replied || j->cancel_errno != 0) {
            continue;
        }
        /* Documented race check: is the unblock request still pending for this rcvid? */
        if (MsgInfo(ctp->rcvid, &info) == -1 || (info.flags & _NTO_MI_UNBLOCK_REQ) == 0) {
            break;
        }
        j->cancel_errno = EINTR;
        g.by_unblock++;
        if (j->mode == J_DEFERRED) {
            j->replied = 1;
            (void)MsgError(ctp->rcvid, EINTR);
        } else {
            (void)pthread_cond_signal(&j->cv); /* the waiting handler answers */
        }
        if (g.verbose) {
            logmsg("unblock: request %u answered EINTR", j->req.h.id);
        }
        break;
    }
    (void)pthread_mutex_unlock(&g.lock);
    return _RESMGR_NOREPLY;
}

static int io_unblock(resmgr_context_t *ctp, io_pulse_t *msg, struct pocb *ocb)
{
    int st = iofunc_unblock_default(ctp, msg, &ocb->hdr);
    if (st != _RESMGR_DEFAULT) {
        return st;
    }
    return handle_unblock(ctp);
}

static int connect_unblock(resmgr_context_t *ctp, io_pulse_t *msg, iofunc_attr_t *handle, void *reserved)
{
    (void)msg;
    (void)handle;
    (void)reserved;
    return handle_unblock(ctp);
}

/* ---------- connect handlers ---------- */

static int build_path(const char *rel, char *out, size_t cap)
{
    int n = snprintf(out, cap, "/%s", rel);
    if (n < 0 || (size_t)n >= cap) {
        return ENAMETOOLONG;
    }
    return 0;
}

static int connect_open(resmgr_context_t *ctp, io_open_t *msg, iofunc_attr_t *handle, void *extra)
{
    (void)handle;
    (void)extra;
    char path[SP_MAX_PATH];
    uint16_t st = msg->connect.subtype;
    if (st != _IO_CONNECT_OPEN && st != _IO_CONNECT_COMBINE && st != _IO_CONNECT_COMBINE_CLOSE) {
        logmsg("unsupported connect subtype %u on '%s': ENOSYS", st, msg->connect.path);
        return ENOSYS;
    }
    if (msg->connect.extra_type != _IO_CONNECT_EXTRA_NONE) {
        return ENOSYS;
    }
    int e = build_path(msg->connect.path, path, sizeof(path));
    if (e != 0) {
        return e;
    }
    uint32_t ioflag = msg->connect.ioflag;
    uint32_t acc = ioflag & (_IO_FLAG_RD | _IO_FLAG_WR);
    int oflag;
    uint16_t flags = 0;
    switch (acc) {
    case _IO_FLAG_RD: oflag = O_RDONLY; break;
    case _IO_FLAG_WR: oflag = O_WRONLY; break;
    case _IO_FLAG_RD | _IO_FLAG_WR: oflag = O_RDWR; break;
    default: oflag = O_RDONLY; flags = SP_F_PATHONLY; break;
    }
    oflag |= (int)(ioflag & (O_APPEND | O_NONBLOCK | O_CREAT | O_TRUNC | O_EXCL | O_NOCTTY |
                             O_DSYNC | O_SYNC | O_RSYNC | O_DIRECTORY));

    enum jmode mode = (st == _IO_CONNECT_OPEN) ? J_DEFERRED : J_SYNC;
    struct job *j = job_new(mode, K_OPEN, SP_OPEN, NULL, path, strlen(path), 0, &e);
    if (j == NULL) {
        return e;
    }
    j->req.h.a = (uint32_t)oflag;
    j->req.h.b = msg->connect.mode & 07777;
    j->req.h.flags = flags;
    j->ioflag = (int)ioflag;
    j->ctp_id = ctp->id;
    j->info = ctp->info;

    if (mode == J_DEFERRED) {
        job_submit(j, ctp->rcvid);
        return _RESMGR_NOREPLY;
    }

    /* Combined message: the library handles the io part after we return, so bind here. */
    e = job_wait_sync(j, ctp->rcvid);
    if (e != 0) {
        return e; /* the worker closes a late remote handle (job is now deferred+replied) */
    }
    int r = j->rep.h.status;
    job_release_sync(j);
    if (r < 0) {
        return -r;
    }
    struct pocb *o = calloc(1, sizeof(*o));
    if (o == NULL) {
        backend_close((uint32_t)r);
        return ENOMEM;
    }
    o->hdr.attr = &g.attr;
    o->hdr.ioflag = ioflag;
    o->handle = (uint32_t)r;
    o->refs = 1;
    if (resmgr_open_bind(ctp, o, &g.io_funcs) == -1) {
        e = errno;
        free(o);
        backend_close((uint32_t)r);
        return e;
    }
    (void)pthread_mutex_lock(&g.lock);
    g.live_ocbs++;
    (void)pthread_mutex_unlock(&g.lock);
    return EOK;
}

/* stat(path) and friends arrive here without an OCB (QNX 8.0 combo callout). */
static int connect_combo(resmgr_context_t *ctp, io_open_t *msg1, iofunc_attr_t *handle,
                         _resmgr_combomsgs_t *msg2)
{
    (void)handle;
    if (msg2 == NULL) {
        return EOK; /* path resolution only (realpath and similar) */
    }
    if (msg2->type != _IO_STAT) {
        return ENOSYS;
    }
    if (g.verbose) {
        logmsg("combo stat '%s' format=%u", msg1->connect.path, msg2->stat.i.format);
    }
    char path[SP_MAX_PATH];
    int e = build_path(msg1->connect.path, path, sizeof(path));
    if (e != 0) {
        return e;
    }
    struct job *j = job_new(J_DEFERRED, K_STAT, SP_STAT, NULL, path, strlen(path), sizeof(struct stat), &e);
    if (j == NULL) {
        return e;
    }
    job_submit(j, ctp->rcvid);
    return _RESMGR_NOREPLY;
}

/* ---------- io handlers ---------- */

static int is_combined(uint16_t combine_len)
{
    return (combine_len & _IO_COMBINE_FLAG) != 0;
}

/* Submit an io job: deferred normally, synchronous inside a combined message. */
static int run_io(resmgr_context_t *ctp, struct job *j, int combined, void *sync_reply, size_t *sync_len)
{
    if (!combined) {
        job_submit(j, ctp->rcvid);
        return _RESMGR_NOREPLY;
    }
    j->mode = J_SYNC;
    int e = job_wait_sync(j, ctp->rcvid);
    if (e != 0) {
        return e;
    }
    int st = j->rep.h.status;
    if (st >= 0 && sync_reply != NULL) {
        memcpy(sync_reply, j->outbuf, j->rep.h.len);
        *sync_len = j->rep.h.len;
    }
    job_release_sync(j);
    return (st < 0) ? -st : EOK;
}

static int io_read(resmgr_context_t *ctp, io_read_t *msg, struct pocb *ocb)
{
    uint32_t xt = msg->i.xtype & _IO_XTYPE_MASK;
    if (xt != _IO_XTYPE_NONE && xt != _IO_XTYPE_READDIR) {
        return ENOSYS; /* pread and other extended reads are not forwarded in the spike */
    }
    size_t want = msg->i.nbytes;
    if (want > SP_MAX_DATA) {
        want = SP_MAX_DATA;
    }
    if (ctp->info.dstmsglen >= 0 && want > (size_t)ctp->info.dstmsglen) {
        want = (size_t)ctp->info.dstmsglen;
    }
    if (is_combined(msg->i.combine_len)) {
        return ENOSYS; /* combined reads are not used by the tools under test */
    }
    int e;
    int dir = (xt == _IO_XTYPE_READDIR);
    struct job *j = job_new(J_DEFERRED, dir ? K_READDIR : K_READ, dir ? SP_READDIR : SP_READ, ocb, NULL, 0,
                            want > 0 ? want : 1, &e);
    if (j == NULL) {
        return e;
    }
    j->req.h.a = (uint32_t)want;
    j->req.h.b = msg->i.xtype;
    return run_io(ctp, j, 0, NULL, NULL);
}

static int io_write(resmgr_context_t *ctp, io_write_t *msg, struct pocb *ocb)
{
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE || is_combined(msg->i.combine_len)) {
        return ENOSYS;
    }
    /* The real length is what the client sent, not what the header claims. */
    ssize_t avail = ctp->info.srcmsglen - (ssize_t)ctp->offset - (ssize_t)sizeof(msg->i);
    size_t n = msg->i.nbytes;
    if (avail < 0) {
        return EBADMSG;
    }
    if (n > (size_t)avail) {
        n = (size_t)avail;
    }
    if (n > SP_MAX_DATA) {
        n = SP_MAX_DATA;
    }
    void *buf = malloc(n > 0 ? n : 1);
    if (buf == NULL) {
        return ENOMEM;
    }
    ssize_t got = resmgr_msgget(ctp, buf, n, sizeof(msg->i));
    if (got < 0 || (size_t)got != n) {
        free(buf);
        return EFAULT;
    }
    int e;
    struct job *j = job_new(J_DEFERRED, K_WRITE, SP_WRITE, ocb, buf, n, 0, &e);
    free(buf);
    if (j == NULL) {
        return e;
    }
    return run_io(ctp, j, 0, NULL, NULL);
}

static int io_lseek(resmgr_context_t *ctp, io_lseek_t *msg, struct pocb *ocb)
{
    int e;
    struct job *j = job_new(J_DEFERRED, K_LSEEK, SP_LSEEK, ocb, NULL, 0, 0, &e);
    if (j == NULL) {
        return e;
    }
    j->req.h.off = (int64_t)msg->i.offset;
    j->req.h.a = (uint32_t)msg->i.whence;
    if (!is_combined(msg->i.combine_len)) {
        return run_io(ctp, j, 0, NULL, NULL);
    }
    j->mode = J_SYNC;
    e = job_wait_sync(j, ctp->rcvid);
    if (e != 0) {
        return e;
    }
    int st = j->rep.h.status;
    msg->o = (uint64_t)j->rep.h.off;
    job_release_sync(j);
    if (st < 0) {
        return -st;
    }
    return _RESMGR_PTR(ctp, &msg->o, sizeof(msg->o));
}

static int io_stat(resmgr_context_t *ctp, io_stat_t *msg, struct pocb *ocb)
{
    int e;
    struct job *j = job_new(J_DEFERRED, K_FSTAT, SP_FSTAT, ocb, NULL, 0, sizeof(struct stat), &e);
    if (j == NULL) {
        return e;
    }
    if (!is_combined(msg->i.combine_len)) {
        return run_io(ctp, j, 0, NULL, NULL);
    }
    size_t len = 0;
    e = run_io(ctp, j, 1, &msg->o, &len);
    if (e != EOK) {
        return e;
    }
    _RESMGR_STATUS(ctp, _STAT_FORM_T64_2008); /* see reply_deferred_locked() */
    return _RESMGR_PTR(ctp, &msg->o, sizeof(msg->o));
}

static int io_devctl(resmgr_context_t *ctp, io_devctl_t *msg, struct pocb *ocb)
{
    if (g.verbose) {
        logmsg("devctl dcmd=0x%x src=%zd dst=%zd", (unsigned)msg->i.dcmd, (ssize_t)ctp->info.srcmsglen,
               (ssize_t)ctp->info.dstmsglen);
    }
    if (is_combined(msg->i.combine_len)) {
        return ENOSYS;
    }
    /* Lengths come from the real message sizes, never from msg->i.nbytes. */
    ssize_t in = ctp->info.srcmsglen - (ssize_t)ctp->offset - (ssize_t)sizeof(msg->i);
    ssize_t out = ctp->info.dstmsglen - (ssize_t)sizeof(msg->o);
    if (in < 0) {
        in = 0;
    }
    if (out < 0) {
        out = 0;
    }
    if (in > (ssize_t)SP_MAX_DEVCTL || out > (ssize_t)SP_MAX_DEVCTL) {
        logmsg("devctl 0x%x refused: payload in=%zd out=%zd exceeds %u bytes", (unsigned)msg->i.dcmd,
               in, out, SP_MAX_DEVCTL);
        return E2BIG;
    }
    void *buf = malloc(in > 0 ? (size_t)in : 1);
    if (buf == NULL) {
        return ENOMEM;
    }
    if (in > 0) {
        ssize_t got = resmgr_msgget(ctp, buf, (size_t)in, sizeof(msg->i));
        if (got != in) {
            free(buf);
            return EFAULT;
        }
    }
    int e;
    struct job *j = job_new(J_DEFERRED, K_DEVCTL, SP_DEVCTL, ocb, buf, (size_t)in, out > 0 ? (size_t)out : 1, &e);
    free(buf);
    if (j == NULL) {
        return e;
    }
    j->req.h.a = (uint32_t)msg->i.dcmd;
    j->req.h.b = (uint32_t)out;
    return run_io(ctp, j, 0, NULL, NULL);
}

static int io_close_ocb(resmgr_context_t *ctp, void *reserved, struct pocb *ocb)
{
    (void)ctp;
    (void)reserved;
    ocb_unref(ocb); /* queued jobs keep their own reference */
    return EOK;
}

static int io_enosys(resmgr_context_t *ctp, void *msg, struct pocb *ocb)
{
    (void)ctp;
    (void)msg;
    (void)ocb;
    return ENOSYS;
}

/* ---------- stats on SIGUSR1 ---------- */

static void *stats_main(void *arg)
{
    sigset_t *set = arg;
    for (;;) {
        int sig = 0;
        if (sigwait(set, &sig) != 0) {
            continue;
        }
        (void)pthread_mutex_lock(&g.lock);
        int used = 0;
        for (int i = 0; i < MAX_JOBS; i++) {
            used += g.jobs[i].used;
        }
        logmsg("stats: live_ocbs=%ld jobs_in_use=%d total_jobs=%ld replied_by_worker=%ld "
               "by_deadline=%ld by_unblock=%ld late_results=%ld busy_rejects=%ld",
               g.live_ocbs, used, g.total_jobs, g.by_worker, g.by_reaper, g.by_unblock,
               g.late_results, g.busy_rejects);
        (void)pthread_mutex_unlock(&g.lock);
        if (g.local != NULL) {
            logmsg("stats: local backend open handles=%d", local_session_open_count(g.local));
        }
        if (g.tcp != NULL) {
            char buf[256];
            tcp_link_stats(g.tcp, buf, sizeof(buf));
            logmsg("stats: %s", buf);
        }
    }
    return NULL;
}

/* ---------- main ---------- */

static void usage(void)
{
    (void)fprintf(stderr,
        "usage: proxy [-m mount] (-L | -R host:port) [-d deadline_ms] [-u uid] [-v]\n"
        "  -m mount   path to attach (default /net/local)\n"
        "  -L         forward to the same path on this node\n"
        "  -R h:p     forward to an exporter over TCP\n"
        "  -d ms      per-request deadline (default 2000)\n"
        "  -u uid     drop to this uid/gid after attaching (needs to start as root)\n");
}

int main(int argc, char **argv)
{
    int opt, uid = -1, local = 0;
    char *remote = NULL;
    g.mount = "/net/local";
    g.deadline_ms = 2000;
    atomic_init(&g.next_id, 1u);
    while ((opt = getopt(argc, argv, "m:LR:d:u:v")) != -1) {
        switch (opt) {
        case 'm': g.mount = optarg; break;
        case 'L': local = 1; break;
        case 'R': remote = optarg; break;
        case 'd': g.deadline_ms = (uint32_t)strtoul(optarg, NULL, 10); break;
        case 'u': uid = atoi(optarg); break;
        case 'v': g.verbose = 1; break;
        default: usage(); return 2;
        }
    }
    if (local == (remote != NULL) || g.deadline_ms == 0) {
        usage();
        return 2;
    }
    if (local) {
        g.local = local_session_new();
        if (g.local == NULL) {
            logmsg("out of memory");
            return 1;
        }
        g.be = (struct backend){ "local", local_call, g.local };
    } else {
        char *colon = strrchr(remote, ':');
        if (colon == NULL) {
            usage();
            return 2;
        }
        *colon = '\0';
        g.tcp = tcp_link_new(remote, atoi(colon + 1));
        if (g.tcp == NULL) {
            logmsg("cannot create TCP link to %s", remote);
            return 1;
        }
        g.be = (struct backend){ "tcp", tcp_call, g.tcp };
    }

    if (pthread_mutex_init(&g.lock, NULL) != 0 || pthread_cond_init(&g.qcv, NULL) != 0) {
        return 1;
    }
    for (int i = 0; i < MAX_JOBS; i++) {
        if (pthread_cond_init(&g.jobs[i].cv, NULL) != 0) {
            return 1;
        }
    }

    static sigset_t set;
    (void)sigemptyset(&set);
    (void)sigaddset(&set, SIGUSR1);
    if (pthread_sigmask(SIG_BLOCK, &set, NULL) != 0) {
        return 1;
    }

    g.dpp = dispatch_create();
    if (g.dpp == NULL) {
        logmsg("dispatch_create failed: %s", strerror(errno));
        return 1;
    }
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &g.connect_funcs, _RESMGR_IO_NFUNCS, &g.io_funcs);
    /* Connect side: only what the spike forwards. NULL makes the library answer ENOSYS. */
    g.connect_funcs.open = connect_open;
    g.connect_funcs.combo = connect_combo;
    g.connect_funcs.unblock = connect_unblock;
    g.connect_funcs.unlink = NULL;
    g.connect_funcs.rename = NULL;
    g.connect_funcs.mknod = NULL;
    g.connect_funcs.readlink = NULL;
    g.connect_funcs.link = NULL;
    g.connect_funcs.mount = NULL;
    /* IO side. No attribute locking: handlers never touch shared attributes. */
    g.io_funcs.read = io_read;
    g.io_funcs.write = io_write;
    g.io_funcs.lseek = io_lseek;
    g.io_funcs.stat = io_stat;
    g.io_funcs.devctl = io_devctl;
    g.io_funcs.close_ocb = io_close_ocb;
    g.io_funcs.unblock = io_unblock;
    g.io_funcs.lock_ocb = NULL;
    g.io_funcs.unlock_ocb = NULL;
    g.io_funcs.chmod = (void *)io_enosys;
    g.io_funcs.chown = (void *)io_enosys;
    g.io_funcs.utime = (void *)io_enosys;
    g.io_funcs.space = (void *)io_enosys;
    g.io_funcs.mmap = (void *)io_enosys;
    g.io_funcs.notify = (void *)io_enosys;
    g.io_funcs.openfd = (void *)io_enosys;
    g.io_funcs.lock = (void *)io_enosys;
    iofunc_attr_init(&g.attr, S_IFDIR | 0555, NULL, NULL);

    resmgr_attr_t rattr;
    memset(&rattr, 0, sizeof(rattr));
    rattr.nparts_max = 2;
    rattr.msg_max_size = 4096;
    int id = resmgr_attach(g.dpp, &rattr, g.mount, _FTYPE_ANY, _RESMGR_FLAG_DIR,
                           &g.connect_funcs, &g.io_funcs, &g.attr);
    if (id == -1) {
        logmsg("resmgr_attach(%s) failed: %s. Run as root or with the pathspace ability "
               "(on -A nonroot,allow,pathspace ...).", g.mount, strerror(errno));
        return 1;
    }
    if (uid >= 0) {
        if (setgid((gid_t)uid) != 0 || setuid((uid_t)uid) != 0) {
            logmsg("cannot drop to uid %d: %s", uid, strerror(errno));
            return 1;
        }
    }
    logmsg("attached %s (backend %s, deadline %u ms, uid %d)", g.mount, g.be.name, g.deadline_ms,
           (int)getuid());

    pthread_t t;
    for (int i = 0; i < NWORKERS; i++) {
        if (pthread_create(&t, NULL, worker_main, NULL) != 0) {
            return 1;
        }
    }
    if (pthread_create(&t, NULL, reaper_main, NULL) != 0 || pthread_create(&t, NULL, stats_main, &set) != 0) {
        return 1;
    }

    thread_pool_attr_t pa;
    memset(&pa, 0, sizeof(pa));
    pa.handle = g.dpp;
    pa.context_alloc = dispatch_context_alloc;
    pa.block_func = dispatch_block;
    pa.unblock_func = dispatch_unblock;
    pa.handler_func = dispatch_handler;
    pa.context_free = dispatch_context_free;
    pa.lo_water = 2;
    pa.hi_water = 8;
    pa.increment = 2;
    pa.maximum = 32;
    thread_pool_t *tp = thread_pool_create(&pa, POOL_FLAG_EXIT_SELF);
    if (tp == NULL) {
        logmsg("thread_pool_create failed: %s", strerror(errno));
        return 1;
    }
    (void)thread_pool_start(tp);
    return 0;
}
