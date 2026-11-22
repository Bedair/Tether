/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Exporter (server role of tetherd).
 *
 * The listener accepts TCP connections and forks one worker process per connection (the listener is
 * forked from tetherd before any thread exists, so fork() is safe). It bounds the workers: at most
 * EXP_MAX_PENDING connections may be in the TLS handshake at once (more are closed at once and logged),
 * and each peer may have one authenticated session (a second one is refused with an ERROR frame), so a
 * peer cannot multiply its limits by opening more connections. The worker:
 *   1. completes the TLS 1.3 handshake within 5 s; the peer is the node whose pinned certificate it
 *      presented (never a name or user id it claims) and must have a map_user;
 *   2. drops to the mapped user (setgroups, setgid, setuid) and checks that setuid(0) now fails, so the
 *      normal permission checks of the exported devices apply and root is never forwarded;
 *   3. answers HELLO, then serves requests until the link goes down.
 * Every request is checked against the policy (export path, operation, devctl allowlist) and the
 * per-peer limits (open handles, requests in flight, rate) in the I/O thread before it touches anything.
 * Allowed requests run on their own thread at the client's priority clamped to the export's range. At
 * the deadline the client gets ETIMEDOUT and the blocked call is interrupted with SIGUSR2 (TimerTimeout()
 * bounds only the first kernel call of open(): M0 lesson 5). A handle that opens after its deadline is
 * closed at once. Ancestor folders of exports (/, /dev, ...) are synthetic: they list only the next
 * component of each export this peer may use.
 */
#include "exporter.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <poll.h>
#include <pthread.h>
#include <pwd.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#ifdef __QNX__
#include <devctl.h>
#include <sys/neutrino.h>
#endif

#include "link.h"
#include "log.h"
#include "proto.h"

#define EXP_MAX_HANDLES 1024
#define EXP_MAX_JOBS    256
#define EXP_SYN_MAX     POL_MAX_EXPORTS
#define EXP_MAX_PENDING 8                                 /* connections in the TLS handshake at once */
#define EXP_MAX_KIDS    (EXP_MAX_PENDING + POL_MAX_PEERS) /* plus one session per peer */

struct ehandle {
    int    used;
    int    busy;                /* jobs using this handle; CLOSE waits for them (release deferred) */
    int    closing;
    int    fd;                  /* -1 for synthetic or directory-only handles */
    DIR   *dir;                 /* opened at the first READDIR of a real folder */
    int    synthetic;           /* ancestor folder of exports */
    int    regular;             /* fd is a regular file: PREAD (read-ahead) allowed, M9.2 */
    const struct pol_export *ex;
    char   path[TP_MAX_PATH + 1];
    char  *syn_names[EXP_SYN_MAX];
    int    syn_n, syn_pos;
    char   pend_name[256];      /* entry that did not fit in the last READDIR reply */
    uint64_t pend_ino;
    int    has_pend;
};

struct job {
    int            used;
    struct esess  *s;
    uint32_t       id;
    struct tp_hdr  h;
    struct tp_msg  m;
    uint8_t       *payload;     /* copy; m points into it */
    uint64_t       start_us, deadline_ms;
    pthread_t      thread;
    int            started;
    int            replied;     /* answered (by the thread, the deadline or a cancel) */
    int            cancelled;
    const struct pol_export *ex;
    char           path[TP_MAX_PATH + 1];
    const char    *opname;
    uint32_t       hid;         /* handle this job uses (0 = none); holds a busy count */
};

struct esess {
    const struct tether_policy *pol;
    int              peer;
    const char      *peer_name;
    struct tlink    *link;
    pthread_mutex_t  lock;
    pthread_cond_t   cv;
    struct ehandle   h[EXP_MAX_HANDLES];
    int              nopen;         /* open handles plus released ones whose close() has not returned yet */
    /* close() and closedir() are messages to the device's server and can block as long as the server
     * does (a slow or hung device). They run on the closer thread, never on the I/O thread or under the
     * lock, so heartbeats and other requests keep flowing. A handle counts toward max_open_per_peer until
     * its close returns, so at most max_open_per_peer (<= EXP_MAX_HANDLES) closes are ever queued. */
    struct { int fd; DIR *dir; } closeq[EXP_MAX_HANDLES];
    int              cq_n;
    int              closer_busy;   /* the closer thread is inside close() or closedir() */
    int              closer_stop;
    int              closer_alive;
    pthread_t        closer;
    struct job       jobs[EXP_MAX_JOBS];
    int              inflight;      /* admitted requests not yet answered: the max_inflight_per_peer limit */
    int              running;       /* job threads not yet finished (reply and audit included): teardown waits */
    double           tokens;
    uint64_t         refill_ms;
    int              down;
    int              hello_done;
    long             denied, timeouts, rate_limited, busy;
};

static uint64_t ms_now(void)
{
    return tlink_now_us() / 1000u;
}

static void on_sigusr2(int sig)
{
    (void)sig; /* only interrupts a blocked call (no SA_RESTART) */
}

/* ---------- replies ---------- */

static void send_io_reply(struct esess *s, const struct tp_hdr *req, uint8_t op, const struct tp_reply *r)
{
    size_t cap = (size_t)r->data_len + TP_STAT_LEN + 64u;
    uint8_t *buf = malloc(cap);
    if (buf == NULL) {
        tlog(LOG_ERR, "out of memory replying to id %u", req->id);
        return;
    }
    int n = tp_enc_reply(req->type, op, r, buf, cap);
    if (n < 0) {
        tlog(LOG_ERR, "cannot encode reply to id %u: %s", req->id, tp_err_name(n));
        free(buf);
        return;
    }
    struct tp_hdr h = { TP_VERSION, TP_REPLY, 0, 0, req->id, 0, (uint32_t)n };
    int e = tlink_send(s->link, &h, buf);
    free(buf);
    if (e != 0 && e != -ENOTCONN) {
        tlog(LOG_WARN, "reply to id %u dropped: %s", req->id, strerror(-e));
    }
}

static void send_reply(struct esess *s, const struct tp_hdr *req, const struct tp_reply *r)
{
    send_io_reply(s, req, 0, r);
}

static void reply_err(struct esess *s, const struct tp_hdr *req, uint8_t op, int err)
{
    struct tp_reply r;
    memset(&r, 0, sizeof(r));
    r.status = -tp_errno_to_wire(err);
    send_io_reply(s, req, op, &r);
}

/* ---------- handles ---------- */

static int handle_new(struct esess *s, int fd, const struct pol_export *ex, const char *path, int synthetic, int regular)
{
    int r = -EMFILE;
    (void)pthread_mutex_lock(&s->lock);
    if ((uint32_t)s->nopen < s->pol->limits.max_open_per_peer) {
        for (int i = 0; i < EXP_MAX_HANDLES; i++) {
            if (!s->h[i].used) {
                struct ehandle *h = &s->h[i];
                memset(h, 0, sizeof(*h));
                h->used = 1;
                h->fd = fd;
                h->ex = ex;
                h->synthetic = synthetic;
                h->regular = regular;
                (void)snprintf(h->path, sizeof(h->path), "%s", path);
                s->nopen++;
                r = i + 1;
                break;
            }
        }
    }
    (void)pthread_mutex_unlock(&s->lock);
    return r;
}

/* Release a handle slot. Caller holds s->lock. The fd and folder are handed to the closer thread, which
 * decrements nopen when they are closed; a handle with nothing to close is counted off at once. */
static void handle_release(struct esess *s, struct ehandle *h)
{
    if (h->fd >= 0 || h->dir != NULL) {
        s->closeq[s->cq_n].fd = h->fd;
        s->closeq[s->cq_n].dir = h->dir;
        s->cq_n++;
        (void)pthread_cond_broadcast(&s->cv);
    } else {
        s->nopen--;
    }
    for (int i = 0; i < h->syn_n; i++) {
        free(h->syn_names[i]);
    }
    memset(h, 0, sizeof(*h));
    h->fd = -1;
}

/* Look up a handle; returns NULL if it does not exist. Caller must not hold the lock. */
static struct ehandle *handle_get(struct esess *s, uint32_t id)
{
    if (id == 0 || id > EXP_MAX_HANDLES) {
        return NULL;
    }
    (void)pthread_mutex_lock(&s->lock);
    struct ehandle *h = (s->h[id - 1].used && !s->h[id - 1].closing) ? &s->h[id - 1] : NULL;
    (void)pthread_mutex_unlock(&s->lock);
    return h;
}

/* ---------- synthetic folders ---------- */

/* 1 if dir (clean path) is "/" or a proper ancestor of an export visible to the peer. */
static int is_ancestor(const struct esess *s, const char *dir, size_t dl)
{
    for (int i = 0; i < s->pol->nexports; i++) {
        const struct pol_export *e = &s->pol->exports[i];
        if ((e->peer_mask & (1u << s->peer)) == 0) {
            continue;
        }
        if (dl == 1 && dir[0] == '/') {
            return 1;
        }
        if (e->path_len > dl && memcmp(e->path, dir, dl) == 0 && e->path[dl] == '/') {
            return 1;
        }
    }
    return 0;
}

static void syn_fill(const struct esess *s, struct ehandle *h)
{
    size_t dl = strlen(h->path);
    size_t base = (dl == 1) ? 1 : dl + 1;
    for (int i = 0; i < s->pol->nexports && h->syn_n < EXP_SYN_MAX; i++) {
        const struct pol_export *e = &s->pol->exports[i];
        if ((e->peer_mask & (1u << s->peer)) == 0) {
            continue;
        }
        if (!(dl == 1 || (e->path_len > dl && memcmp(e->path, h->path, dl) == 0 && e->path[dl] == '/'))) {
            continue;
        }
        const char *c = e->path + base;
        size_t cl = strcspn(c, "/");
        int dup = 0;
        for (int k = 0; k < h->syn_n; k++) {
            dup |= (strlen(h->syn_names[k]) == cl && memcmp(h->syn_names[k], c, cl) == 0);
        }
        if (!dup) {
            char *n = malloc(cl + 1);
            if (n == NULL) {
                return;
            }
            memcpy(n, c, cl);
            n[cl] = '\0';
            h->syn_names[h->syn_n++] = n;
        }
    }
}

static void syn_stat(struct tp_stat *st)
{
    memset(st, 0, sizeof(*st));
    st->mode = 0040555u;
    st->nlink = 2;
    st->blksize = 512;
    st->mtime_s = st->atime_s = st->ctime_s = (int64_t)time(NULL);
}

static void stat_to_wire(const struct stat *in, struct tp_stat *st)
{
    memset(st, 0, sizeof(*st));
    st->mode = tp_mode_to_wire((unsigned)in->st_mode);
    st->uid = (uint32_t)in->st_uid;
    st->gid = (uint32_t)in->st_gid;
    st->nlink = (uint32_t)in->st_nlink;
    st->size = (uint64_t)in->st_size;
    st->ino = (uint64_t)in->st_ino;
    st->dev = (uint64_t)in->st_dev;
    st->rdev = (uint64_t)in->st_rdev;
    st->blocks = (uint64_t)in->st_blocks;
    st->blksize = (uint32_t)in->st_blksize;
    st->atime_s = (int64_t)in->st_atime;
    st->mtime_s = (int64_t)in->st_mtime;
    st->ctime_s = (int64_t)in->st_ctime;
}

/* ---------- bounded calls ---------- */

#ifdef __QNX__
/* TimerTimeout() bounds this thread's next blocking kernel call (read/write/devctl: the MsgSend to the
 * device's server). The deadline signal is the backstop for everything else, open() included. */
static void arm_timeout(uint64_t ms_left)
{
    uint64_t ns = (ms_left > 0 ? ms_left : 1) * 1000000u;
    (void)TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, NULL, &ns, NULL);
}
#else
static void arm_timeout(uint64_t ms_left)
{
    (void)ms_left;
}
#endif

static uint64_t left_ms(const struct job *j)
{
    uint64_t now = ms_now();
    return now < j->deadline_ms ? j->deadline_ms - now : 0;
}

/* ---------- request execution (job thread) ---------- */

static int exec_open(struct job *j, struct tp_reply *r)
{
    struct esess *s = j->s;
    const struct tp_open *o = &j->m.u.open;
    if (j->ex == NULL) {
        /* Synthetic ancestor folder (checked in admit()). */
        int hid = handle_new(s, -1, NULL, j->path, 1, 0);
        if (hid < 0) {
            return -hid;
        }
        syn_fill(s, &s->h[hid - 1]);
        r->handle = (uint32_t)hid;
        return 0;
    }
    int flags = tp_oflag_from_wire(o->oflag & ~TP_O_PATHONLY);
    if ((o->oflag & TP_O_PATHONLY) != 0) {
        flags = O_RDONLY;
    }
    int fd = -1;
    struct stat st;
    if ((o->oflag & TP_O_PATHONLY) != 0 || ((flags & O_ACCMODE) == O_RDONLY && stat(j->path, &st) == 0 && S_ISDIR(st.st_mode))) {
        /* Path-only or folder handles do not keep a descriptor; readdir opens the folder itself. */
        if (stat(j->path, &st) != 0) {
            return errno;
        }
        if (access(j->path, R_OK) != 0 && (o->oflag & TP_O_PATHONLY) == 0) {
            return errno;
        }
    } else {
        arm_timeout(left_ms(j));
        fd = open(j->path, flags, (mode_t)o->mode);
        if (fd < 0) {
            return errno;
        }
    }
    (void)pthread_mutex_lock(&s->lock);
    int late = j->replied;
    (void)pthread_mutex_unlock(&s->lock);
    if (late) {
        /* The client was already answered (deadline or cancel): nobody owns this handle. */
        if (fd >= 0) {
            (void)close(fd);
        }
        tlog(LOG_INFO, "late open of %s for %s closed (client already answered)", j->path, s->peer_name);
        return ETIMEDOUT;
    }
    /* Only a regular file may be read ahead: a device, FIFO or other server would lose the data a
     * read-ahead takes, so the proxy is told, and PREAD is refused on anything else (M9.2). */
    struct stat fst;
    int regular = (fd >= 0 && fstat(fd, &fst) == 0 && S_ISREG(fst.st_mode));
    int hid = handle_new(s, fd, j->ex, j->path, 0, regular);
    if (hid < 0) {
        if (fd >= 0) {
            (void)close(fd);
        }
        return -hid;
    }
    r->handle = (uint32_t)hid;
    /* Tells the proxy whether the handle may be reopened and whether it may read ahead. */
    r->status = (int32_t)((j->ex->reopen_stateless ? TP_OPEN_STATELESS : 0u) | (regular ? TP_OPEN_REGULAR : 0u));
    return 0;
}

static int exec_readdir(struct job *j, struct ehandle *h, uint8_t *out, size_t cap, struct tp_reply *r)
{
    size_t used = 0;
    int n = 0;
    if (cap > j->m.u.io.count) {
        cap = j->m.u.io.count;
    }
    if (h->has_pend) {
        int k = tp_dirent_put(out, cap, used, h->pend_ino, h->pend_name, strlen(h->pend_name));
        if (k < 0) {
            return EOVERFLOW; /* the reply buffer cannot hold even one entry */
        }
        used = (size_t)k;
        n++;
        h->has_pend = 0;
    }
    if (h->synthetic) {
        while (h->syn_pos < h->syn_n) {
            const char *nm = h->syn_names[h->syn_pos];
            int k = tp_dirent_put(out, cap, used, (uint64_t)(h->syn_pos + 2), nm, strlen(nm));
            if (k < 0) {
                break;
            }
            used = (size_t)k;
            n++;
            h->syn_pos++;
        }
    } else {
        if (h->dir == NULL) {
            h->dir = opendir(h->path);
            if (h->dir == NULL) {
                return errno;
            }
        }
        for (;;) {
            errno = 0;
            struct dirent *d = readdir(h->dir);
            if (d == NULL) {
                if (errno != 0 && n == 0) {
                    return errno;
                }
                break;
            }
            size_t nl = strlen(d->d_name);
            int k = tp_dirent_put(out, cap, used, (uint64_t)d->d_ino, d->d_name, nl);
            if (k == TP_ERR_FIELD) {
                continue;
            }
            if (k < 0) {
                if (n == 0) {
                    return EOVERFLOW;
                }
                (void)snprintf(h->pend_name, sizeof(h->pend_name), "%s", d->d_name);
                h->pend_ino = (uint64_t)d->d_ino;
                h->has_pend = 1;
                break;
            }
            used = (size_t)k;
            n++;
        }
    }
    r->status = n;
    r->data = out;
    r->data_len = (uint32_t)used;
    return 0;
}

/* POLL (M7.3): wait with poll() on the real descriptor until a wanted condition is met, at most until
 * shortly before the deadline, so that "nothing yet" (status 0) reaches the proxy before it gives up; the
 * proxy then asks again while a client is still armed. A cancel interrupts poll() with SIGUSR2. */
static int exec_poll(struct job *j, struct ehandle *h, struct tp_reply *r)
{
    uint32_t want = j->m.u.io.count;
    if (h->fd < 0) {
        r->status = (int32_t)(want & (TP_POLL_IN | TP_POLL_OUT)); /* folders: always ready, like files */
        return 0;
    }
    uint64_t left = left_ms(j);
    uint64_t margin = left / 10u < 100u ? left / 10u : 100u;
    struct pollfd pf = { h->fd, 0, 0 };
    pf.events = (short)(((want & TP_POLL_IN) ? (POLLIN | POLLRDNORM) : 0) |
                        ((want & TP_POLL_PRI) ? (POLLPRI | POLLRDBAND) : 0) | ((want & TP_POLL_OUT) ? POLLOUT : 0));
    int n = poll(&pf, 1, (int)(left - margin));
    if (n < 0) {
        return errno;
    }
    uint32_t met = 0;
    if (n > 0) {
        met |= (pf.revents & (POLLIN | POLLRDNORM)) ? TP_POLL_IN : 0u;
        met |= (pf.revents & (POLLPRI | POLLRDBAND)) ? TP_POLL_PRI : 0u;
        met |= (pf.revents & POLLOUT) ? TP_POLL_OUT : 0u;
        met |= (pf.revents & (POLLERR | POLLNVAL)) ? TP_POLL_ERR : 0u;
        met |= (pf.revents & POLLHUP) ? TP_POLL_HUP : 0u;
        met &= want | TP_POLL_ERR | TP_POLL_HUP;
    }
    r->status = (int32_t)met;
    return 0;
}

static int exec_io(struct job *j, struct tp_reply *r, uint8_t *out, size_t cap)
{
    const struct tp_io *io = &j->m.u.io;
    if (io->op == TP_IO_STATPATH) {
        if (j->ex == NULL) {
            syn_stat(&r->st);
            return 0;
        }
        struct stat st;
        if (stat(j->path, &st) != 0) {
            return errno;
        }
        stat_to_wire(&st, &r->st);
        return 0;
    }
    struct ehandle *h = handle_get(j->s, io->handle);
    if (h == NULL) {
        return EBADF;
    }
    switch (io->op) {
    case TP_IO_READ: {
        if (h->fd < 0) {
            return (h->synthetic || h->dir != NULL) ? EISDIR : EBADF;
        }
        size_t want = io->count < cap ? io->count : cap;
        arm_timeout(left_ms(j));
        ssize_t n = read(h->fd, out, want);
        if (n < 0) {
            return errno;
        }
        r->status = (int32_t)n;
        r->data = out;
        r->data_len = (uint32_t)n;
        return 0;
    }
    case TP_IO_PREAD: {
        if (h->fd < 0) {
            return (h->synthetic || h->dir != NULL) ? EISDIR : EBADF;
        }
        if (!h->regular) {
            return ESPIPE; /* never read ahead on a device, FIFO or server: it would consume data */
        }
        size_t want = io->count < cap ? io->count : cap;
        arm_timeout(left_ms(j));
        ssize_t n = pread(h->fd, out, want, (off_t)io->offset);
        if (n < 0) {
            return errno;
        }
        r->status = (int32_t)n;
        r->data = out;
        r->data_len = (uint32_t)n;
        return 0;
    }
    case TP_IO_WRITE: {
        if (h->fd < 0) {
            return EISDIR;
        }
        arm_timeout(left_ms(j));
        ssize_t n = write(h->fd, io->data, io->data_len);
        if (n < 0) {
            return errno;
        }
        r->status = (int32_t)n;
        return 0;
    }
    case TP_IO_LSEEK: {
        if (h->fd < 0) {
            return ESPIPE;
        }
        static const int wh[3] = { SEEK_SET, SEEK_CUR, SEEK_END };
        off_t o = lseek(h->fd, (off_t)io->offset, wh[io->whence]);
        if (o < 0) {
            return errno;
        }
        r->offset = (int64_t)o;
        return 0;
    }
    case TP_IO_FSTAT: {
        if (h->synthetic) {
            syn_stat(&r->st);
            return 0;
        }
        struct stat st;
        int rc = (h->fd >= 0) ? fstat(h->fd, &st) : stat(h->path, &st);
        if (rc != 0) {
            return errno;
        }
        stat_to_wire(&st, &r->st);
        return 0;
    }
    case TP_IO_READDIR:
        return exec_readdir(j, h, out, cap, r);
    case TP_IO_POLL:
        return exec_poll(j, h, r);
    default:
        return ENOSYS;
    }
}

static int exec_devctl(struct job *j, struct tp_reply *r, uint8_t *out, size_t cap)
{
#ifdef __QNX__
    const struct tp_devctl *d = &j->m.u.devctl;
    struct ehandle *h = handle_get(j->s, d->handle);
    if (h == NULL) {
        return EBADF;
    }
    if (h->fd < 0) {
        return ENOTTY;
    }
    size_t n = d->data_len > d->out_max ? d->data_len : d->out_max;
    if (n > cap) {
        return E2BIG;
    }
    memcpy(out, d->data, d->data_len);
    if (n > d->data_len) {
        memset(out + d->data_len, 0, n - d->data_len);
    }
    int ret = 0;
    arm_timeout(left_ms(j));
    int e = devctl(h->fd, (int)d->dcmd, out, n, &ret);
    if (e != EOK) {
        return e;
    }
    r->ret_val = ret;
    r->data = out;
    r->data_len = d->out_max;
    return 0;
#else
    (void)j;
    (void)r;
    (void)out;
    (void)cap;
    return ENOSYS;
#endif
}

static void job_finish(struct job *j, int err, struct tp_reply *r)
{
    struct esess *s = j->s;
    uint64_t dur = tlink_now_us() - j->start_us;
    uint8_t op = (j->h.type == TP_IO) ? j->m.u.io.op : 0;
    /* Release the job's slot BEFORE the reply goes out: the client frees its window slot when the reply
     * arrives and may send the next request at once, so B must not still count this one (with a client
     * window equal to max_inflight_per_peer that race produced spurious EAGAIN; found by M5.2). The reply
     * is built from copies, because the slot can be reused as soon as it is released. */
    struct tp_hdr h = j->h;
    const char *opname = j->opname;
    char path[TP_MAX_PATH + 1];
    (void)snprintf(path, sizeof(path), "%s", j->path);
    uint8_t *payload = j->payload;
    (void)pthread_mutex_lock(&s->lock);
    int send = !j->replied;
    j->replied = 1;
    /* The bounded call ran into its TimerTimeout() at the deadline: a server that honours the unblock
     * (QNX convention, iofunc_unblock_default(), measured in M0.3) answers EINTR. That is Tether's own
     * deadline, so the client gets ETIMEDOUT (spec 4); EINTR is only for a client's own unblock. The
     * timer can fire up to 1 ms before deadline_ms (ms rounding), and the reaper runs every 10 ms, so
     * an EINTR within 10 ms of the deadline counts as the deadline. Found by AUDIT.4 (M7.3 §7c). */
    if (send && err == EINTR && ms_now() + 10u >= j->deadline_ms) {
        err = ETIMEDOUT;
        s->timeouts++;
    }
    if (j->hid != 0) {
        struct ehandle *eh = &s->h[j->hid - 1];
        if (--eh->busy == 0 && eh->closing) {
            handle_release(s, eh);
        }
    }
    j->payload = NULL;
    j->used = 0;
    s->inflight--;
    (void)pthread_cond_broadcast(&s->cv);
    (void)pthread_mutex_unlock(&s->lock);
    if (send) {
        if (err != 0) {
            reply_err(s, &h, op, err);
        } else {
            send_io_reply(s, &h, op, r);
        }
    }
    audit(s->peer_name, opname, path, err, 0, dur, send ? NULL : "late (client already answered)");
    free(payload);
    (void)pthread_mutex_lock(&s->lock);
    s->running--;
    (void)pthread_cond_broadcast(&s->cv);
    (void)pthread_mutex_unlock(&s->lock);
}

static void *job_main(void *arg)
{
    struct job *j = arg;
    /* Created from the I/O thread, which blocks every signal: let the deadline signal in. */
    sigset_t us;
    (void)sigemptyset(&us);
    (void)sigaddset(&us, SIGUSR2);
    (void)pthread_sigmask(SIG_UNBLOCK, &us, NULL);
    uint8_t *out = malloc(TP_MAX_DATA);
    struct tp_reply r;
    memset(&r, 0, sizeof(r));
    int err;
    if (out == NULL) {
        err = ENOMEM;
    } else if (j->h.type == TP_OPEN) {
        err = exec_open(j, &r);
    } else if (j->h.type == TP_IO) {
        err = exec_io(j, &r, out, TP_MAX_DATA);
    } else {
        err = exec_devctl(j, &r, out, TP_MAX_DEVCTL);
    }
#ifdef __QNX__
    (void)TimerTimeout(CLOCK_MONOTONIC, 0, NULL, NULL, NULL);
#endif
    job_finish(j, err, &r);
    free(out);
    return NULL;
}

/* ---------- admission (I/O thread): policy and limits ---------- */

static void deny(struct esess *s, const struct tp_hdr *h, uint8_t op, const char *opname, const char *path, int err,
                 const char *why)
{
    (void)pthread_mutex_lock(&s->lock);
    s->denied++;
    (void)pthread_mutex_unlock(&s->lock);
    audit(s->peer_name, opname, path, err, 1, 0, why);
    reply_err(s, h, op, err);
}

static const char *io_opname(uint8_t op)
{
    static const char *const n[] = { "?", "read", "write", "lseek", "fstat", "readdir", "stat", "poll", "pread" };
    return op <= TP_IO_PREAD ? n[op] : "?";
}

static int rate_ok(struct esess *s)
{
    uint64_t now = ms_now();
    double rate = (double)s->pol->limits.rate_per_s;
    s->tokens += (double)(now - s->refill_ms) * rate / 1000.0;
    if (s->tokens > rate) {
        s->tokens = rate;
    }
    s->refill_ms = now;
    if (s->tokens < 1.0) {
        return 0;
    }
    s->tokens -= 1.0;
    return 1;
}

static void close_handle(struct esess *s, const struct tp_hdr *h, uint32_t id)
{
    struct tp_reply r;
    memset(&r, 0, sizeof(r));
    char path[TP_MAX_PATH + 1] = "";
    int err = 0;
    (void)pthread_mutex_lock(&s->lock);
    if (id == 0 || id > EXP_MAX_HANDLES || !s->h[id - 1].used) {
        err = EBADF;
    } else {
        /* A handle in use by a running job is released when the last such job ends. */
        struct ehandle *eh = &s->h[id - 1];
        (void)snprintf(path, sizeof(path), "%s", eh->path);
        if (eh->closing) {
            err = EBADF;
        } else if (eh->busy > 0) {
            eh->closing = 1;
        } else {
            handle_release(s, eh);
        }
    }
    (void)pthread_mutex_unlock(&s->lock);
    if (err != 0) {
        reply_err(s, h, 0, err);
    } else {
        send_reply(s, h, &r);
    }
    audit(s->peer_name, "close", path, err, 0, 0, NULL);
}

static void cancel_job(struct esess *s, uint32_t id, int err)
{
    (void)pthread_mutex_lock(&s->lock);
    for (int i = 0; i < EXP_MAX_JOBS; i++) {
        struct job *j = &s->jobs[i];
        if (j->used && j->id == id && !j->replied) {
            j->cancelled = 1;
            j->replied = 1;
            if (err == ETIMEDOUT) {
                s->timeouts++;
            }
            struct tp_hdr h = j->h;
            uint8_t op = (h.type == TP_IO) ? j->m.u.io.op : 0;
            (void)pthread_mutex_unlock(&s->lock);
            if (err != 0) {
                reply_err(s, &h, op, err);
            }
            (void)pthread_mutex_lock(&s->lock);
            if (j->used && j->started) {
                (void)pthread_kill(j->thread, SIGUSR2);
            }
            break;
        }
    }
    (void)pthread_mutex_unlock(&s->lock);
}

static void admit(struct esess *s, const struct tp_hdr *h, const uint8_t *p)
{
    struct tp_msg m;
    memset(&m, 0, sizeof(m));
    m.h = *h;
    int d = tp_dec_payload(&m, p, h->len);
    if (d != TP_OK) {
        tlog(LOG_WARN, "%s sent a malformed %s (%s): closing the connection", s->peer_name, tp_type_name(h->type),
             tp_err_name(d));
        audit(s->peer_name, tp_type_name(h->type), NULL, EPROTO, 1, 0, tp_err_name(d));
        tlink_close(s->link, EPROTO, "malformed request");
        return;
    }
    if (h->type == TP_HELLO) {
        if (s->hello_done) {
            tlink_close(s->link, EPROTO, "second HELLO");
            return;
        }
        s->hello_done = 1;
        struct tp_reply r;
        memset(&r, 0, sizeof(r));
        r.status = TP_VERSION;
        r.data = (const uint8_t *)s->pol->node;
        r.data_len = (uint32_t)strlen(s->pol->node);
        send_reply(s, h, &r);
        tlog(LOG_INFO, "peer %s: HELLO (claims name '%.*s'), protocol %u", s->peer_name, (int)m.u.hello.name_len,
             m.u.hello.name, TP_VERSION);
        return;
    }
    if (!s->hello_done) {
        tlink_close(s->link, EPROTO, "request before HELLO");
        return;
    }
    if (h->type == TP_CANCEL) {
        /* Every request gets exactly one reply, so the proxy can free its slot (and the OCB it holds). */
        cancel_job(s, m.u.cancel_id, ECANCELED);
        return;
    }
    if (h->type == TP_ERROR) {
        tlog(LOG_WARN, "peer %s reports error %d: %.*s", s->peer_name, m.u.error.err, (int)m.u.error.text_len,
             m.u.error.text);
        return;
    }
    if (h->type != TP_OPEN && h->type != TP_IO && h->type != TP_DEVCTL && h->type != TP_CLOSE) {
        tlink_close(s->link, EPROTO, "unexpected message type");
        return;
    }
    uint8_t op = (h->type == TP_IO) ? m.u.io.op : 0;
    const char *opname = h->type == TP_OPEN ? "open" : h->type == TP_DEVCTL ? "devctl" : h->type == TP_CLOSE ? "close" : io_opname(op);
    if (!rate_ok(s)) {
        (void)pthread_mutex_lock(&s->lock);
        s->rate_limited++;
        long n = s->rate_limited;
        (void)pthread_mutex_unlock(&s->lock);
        if (n == 1 || n % 1000 == 0) {
            audit(s->peer_name, opname, NULL, EAGAIN, 1, 0, "rate limit");
        }
        reply_err(s, h, op, EAGAIN);
        return;
    }
    if (h->type == TP_CLOSE) {
        close_handle(s, h, m.u.close_handle);
        return;
    }

    /* Policy. */
    char path[TP_MAX_PATH + 1] = "";
    const struct pol_export *ex = NULL;
    int synthetic = 0;
    if (h->type == TP_OPEN || (h->type == TP_IO && op == TP_IO_STATPATH)) {
        const char *pp = (h->type == TP_OPEN) ? m.u.open.path : (const char *)m.u.io.data;
        size_t pl = (h->type == TP_OPEN) ? m.u.open.path_len : m.u.io.data_len;
        memcpy(path, pp, pl);
        path[pl] = '\0';
        ex = pol_match(s->pol, path, pl);
        if (ex != NULL && (ex->peer_mask & (1u << s->peer)) == 0) {
            ex = NULL;
        }
        if (ex == NULL) {
            synthetic = is_ancestor(s, path, pl);
            uint32_t acc = (h->type == TP_OPEN) ? (m.u.open.oflag & TP_O_ACCMODE) : 0;
            uint32_t wflags = TP_O_CREAT | TP_O_TRUNC | TP_O_APPEND;
            if (!synthetic || acc != 0 || (h->type == TP_OPEN && (m.u.open.oflag & wflags) != 0)) {
                deny(s, h, op, opname, path, EACCES, "not exported to this peer");
                return;
            }
        } else if (h->type == TP_OPEN) {
            uint32_t acc = m.u.open.oflag & TP_O_ACCMODE;
            int wants_write = acc != 0 || (m.u.open.oflag & (TP_O_CREAT | TP_O_TRUNC | TP_O_APPEND)) != 0;
            if (!pol_allows(ex, s->peer, POL_OP_OPEN)) {
                deny(s, h, op, opname, path, EACCES, "open not allowed");
                return;
            }
            if (wants_write && !pol_allows(ex, s->peer, POL_OP_WRITE)) {
                deny(s, h, op, opname, path, EACCES, "write access not allowed");
                return;
            }
        } else if (!pol_allows(ex, s->peer, POL_OP_STAT)) {
            deny(s, h, op, opname, path, EACCES, "stat not allowed");
            return;
        }
    } else {
        uint32_t hid = (h->type == TP_IO) ? m.u.io.handle : m.u.devctl.handle;
        struct ehandle *eh = handle_get(s, hid);
        if (eh == NULL) {
            reply_err(s, h, op, EBADF);
            return;
        }
        ex = eh->ex;
        synthetic = eh->synthetic;
        (void)snprintf(path, sizeof(path), "%s", eh->path);
        uint32_t need = 0;
        if (h->type == TP_DEVCTL) {
            need = POL_OP_DEVCTL;
        } else {
            switch (op) {
            case TP_IO_READ: need = POL_OP_READ; break;
            case TP_IO_PREAD: need = POL_OP_READ; break;
            case TP_IO_WRITE: need = POL_OP_WRITE; break;
            case TP_IO_LSEEK: need = POL_OP_LSEEK; break;
            case TP_IO_FSTAT: need = POL_OP_STAT; break;
            case TP_IO_READDIR: need = POL_OP_READDIR; break;
            case TP_IO_POLL: /* readiness reveals as much as the operation it waits for */
                need = ((m.u.io.count & (TP_POLL_IN | TP_POLL_PRI)) ? POL_OP_READ : 0u) |
                       ((m.u.io.count & TP_POLL_OUT) ? POL_OP_WRITE : 0u);
                break;
            default: need = 0; break;
            }
        }
        if (synthetic) {
            if (need != POL_OP_READDIR && need != POL_OP_STAT) {
                deny(s, h, op, opname, path, EACCES, "folder of exports: only list and stat");
                return;
            }
        } else if (!pol_allows(ex, s->peer, need)) {
            deny(s, h, op, opname, path, EACCES, "operation not allowed");
            return;
        } else if (h->type == TP_DEVCTL && !pol_devctl_allowed(ex, m.u.devctl.dcmd)) {
            char det[48];
            (void)snprintf(det, sizeof(det), "devctl 0x%08x not in devctl_allow", m.u.devctl.dcmd);
            deny(s, h, op, opname, path, EACCES, det);
            return;
        }
    }

    /* Limits and dispatch. */
    (void)pthread_mutex_lock(&s->lock);
    struct job *j = NULL;
    if ((uint32_t)s->inflight < s->pol->limits.max_inflight_per_peer) {
        for (int i = 0; i < EXP_MAX_JOBS; i++) {
            if (!s->jobs[i].used) {
                j = &s->jobs[i];
                break;
            }
        }
    }
    if (j == NULL) {
        s->busy++;
        (void)pthread_mutex_unlock(&s->lock);
        deny(s, h, op, opname, path, EAGAIN, "too many requests in flight");
        return;
    }
    memset(j, 0, sizeof(*j));
    j->used = 1;
    /* Not overdue until it is fully set up below: the reaper scans used slots every 10 ms, and with the
     * zeroed deadline it answered a job ETIMEDOUT before its id and header were even filled in (M5.2). */
    j->deadline_ms = UINT64_MAX;
    j->replied = 1; /* nothing to cancel yet; cleared together with the real deadline */
    s->inflight++;
    s->running++;
    if (h->type == TP_DEVCTL || (h->type == TP_IO && op != TP_IO_STATPATH)) {
        uint32_t hid = (h->type == TP_IO) ? m.u.io.handle : m.u.devctl.handle;
        if (!s->h[hid - 1].used || s->h[hid - 1].closing) {
            j->used = 0;
            s->inflight--;
            s->running--;
            (void)pthread_mutex_unlock(&s->lock);
            reply_err(s, h, op, EBADF);
            return;
        }
        s->h[hid - 1].busy++;
        j->hid = hid;
    }
    (void)pthread_mutex_unlock(&s->lock);
    j->s = s;
    j->id = h->id;
    j->h = *h;
    j->ex = synthetic ? NULL : ex;
    j->opname = opname;
    (void)snprintf(j->path, sizeof(j->path), "%s", path);
    j->payload = malloc(h->len > 0 ? h->len : 1);
    if (j->payload == NULL) {
        (void)pthread_mutex_lock(&s->lock);
        j->replied = 0; /* so that job_finish() answers the client */
        (void)pthread_mutex_unlock(&s->lock);
        job_finish(j, ENOMEM, NULL);
        return;
    }
    memcpy(j->payload, p, h->len);
    j->m.h = *h;
    (void)tp_dec_payload(&j->m, j->payload, h->len); /* re-point into the copy (already validated) */
    uint32_t budget = (ex != NULL) ? ex->timeout_ms : 2000u;
    if (h->deadline_ms != 0 && h->deadline_ms < budget) {
        budget = h->deadline_ms;
    }
    j->start_us = tlink_now_us();
    (void)pthread_mutex_lock(&s->lock);
    j->deadline_ms = ms_now() + budget;
    j->replied = 0;
    (void)pthread_mutex_unlock(&s->lock);

    pthread_attr_t at;
    (void)pthread_attr_init(&at);
    (void)pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    if (ex != NULL) {
        struct sched_param sp;
        int policy;
        if (pthread_getschedparam(pthread_self(), &policy, &sp) == 0) {
            sp.sched_priority = pol_clamp_prio(ex, h->prio);
            (void)pthread_attr_setinheritsched(&at, PTHREAD_EXPLICIT_SCHED);
            (void)pthread_attr_setschedpolicy(&at, policy);
            (void)pthread_attr_setschedparam(&at, &sp);
        }
    }
    (void)pthread_mutex_lock(&s->lock);
    int r = pthread_create(&j->thread, &at, job_main, j);
    if (r != 0 && ex != NULL) {
        /* Priority not permitted for this user: run at the inherited priority instead. */
        (void)pthread_attr_setinheritsched(&at, PTHREAD_INHERIT_SCHED);
        r = pthread_create(&j->thread, &at, job_main, j);
    }
    j->started = (r == 0);
    (void)pthread_mutex_unlock(&s->lock);
    (void)pthread_attr_destroy(&at);
    if (r != 0) {
        tlog(LOG_ERR, "cannot start a request thread: %s", strerror(r));
        job_finish(j, EAGAIN, NULL);
    }
}

static void on_frame(void *arg, const struct tp_hdr *h, const uint8_t *p)
{
    admit(arg, h, p);
}

static void on_down(void *arg, int err, const char *why)
{
    struct esess *s = arg;
    (void)pthread_mutex_lock(&s->lock);
    s->down = 1;
    (void)pthread_cond_broadcast(&s->cv);
    (void)pthread_mutex_unlock(&s->lock);
    tlog(LOG_INFO, "peer %s: link down: %s (%s)", s->peer_name, why, strerror(err));
}

/* Serve one authenticated connection until it goes down (worker process, already the mapped user). */
/* Closer thread: closes released handles outside the lock (see struct esess). Waits are bounded (100 ms
 * at a time) and it ends when the session asks it to and the queue is empty. */
static void *closer_main(void *arg)
{
    struct esess *s = arg;
    (void)pthread_mutex_lock(&s->lock);
    while (!(s->closer_stop && s->cq_n == 0)) {
        if (s->cq_n == 0) {
            struct timespec ts;
            (void)clock_gettime(CLOCK_MONOTONIC, &ts);
            ts.tv_nsec += 100 * 1000000L;
            if (ts.tv_nsec >= 1000000000L) {
                ts.tv_sec++;
                ts.tv_nsec -= 1000000000L;
            }
            (void)pthread_cond_timedwait(&s->cv, &s->lock, &ts);
            continue;
        }
        s->cq_n--;
        int fd = s->closeq[s->cq_n].fd;
        DIR *dir = s->closeq[s->cq_n].dir;
        s->closer_busy = 1;
        (void)pthread_mutex_unlock(&s->lock);
        if (fd >= 0) {
            (void)close(fd);
        }
        if (dir != NULL) {
            (void)closedir(dir);
        }
        (void)pthread_mutex_lock(&s->lock);
        s->closer_busy = 0;
        s->nopen--;
        (void)pthread_cond_broadcast(&s->cv);
    }
    s->closer_alive = 0;
    (void)pthread_cond_broadcast(&s->cv);
    (void)pthread_mutex_unlock(&s->lock);
    return NULL;
}

static void serve(const struct tether_policy *pol, int peer, SSL *ssl, int fd)
{
    struct esess *s = calloc(1, sizeof(*s));
    if (s == NULL) {
        return;
    }
    s->pol = pol;
    s->peer = peer;
    s->peer_name = pol->peers[peer].name;
    s->tokens = (double)pol->limits.rate_per_s;
    s->refill_ms = ms_now();
    for (int i = 0; i < EXP_MAX_HANDLES; i++) {
        s->h[i].fd = -1;
    }
    (void)pthread_mutex_init(&s->lock, NULL);
    pthread_condattr_t ca;
    (void)pthread_condattr_init(&ca);
    (void)pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
    (void)pthread_cond_init(&s->cv, &ca);
    /* The I/O thread reads and dispatches every request, so it runs at the highest priority this peer's
     * requests may be served at: otherwise local load between the export ranges would delay a
     * high-priority request before it reaches its own thread (M5.3). */
    int io_prio = 0;
    for (int i = 0; i < pol->nexports; i++) {
        if ((pol->exports[i].peer_mask & (1u << peer)) != 0 && pol->exports[i].prio_max > io_prio) {
            io_prio = pol->exports[i].prio_max;
        }
    }
    /* The closer starts before the link, so no request can release a handle without it. Signals stay
     * blocked in it: the deadline signal is only for job threads. */
    sigset_t all, old;
    (void)sigfillset(&all);
    (void)pthread_sigmask(SIG_BLOCK, &all, &old);
    int cr = pthread_create(&s->closer, NULL, closer_main, s);
    (void)pthread_sigmask(SIG_SETMASK, &old, NULL);
    if (cr != 0) {
        tlog(LOG_ERR, "peer %s: cannot start the closer thread: %s", pol->peers[peer].name, strerror(cr));
        SSL_free(ssl);
        (void)close(fd);
        free(s);
        return;
    }
    s->closer_alive = 1;
    struct tlink_cfg cfg = { pol->heartbeat_ms, pol->heartbeat_misses, pol->limits.max_msg_bytes, 4u << 20, io_prio };
    struct tlink_cb cb = { on_frame, on_down, s };
    char err[256];
    /* The link starts with the lock held so no frame is admitted before s->link is set. */
    (void)pthread_mutex_lock(&s->lock);
    s->link = tlink_start(ssl, fd, &cfg, &cb, err, sizeof(err));
    (void)pthread_mutex_unlock(&s->lock);
    if (s->link == NULL) {
        tlog(LOG_ERR, "peer %s: %s", s->peer_name, err);
        (void)pthread_mutex_lock(&s->lock);
        s->closer_stop = 1; /* nothing was queued: it ends within one 100 ms wait */
        (void)pthread_cond_broadcast(&s->cv);
        (void)pthread_mutex_unlock(&s->lock);
        (void)pthread_join(s->closer, NULL);
        SSL_free(ssl);
        (void)close(fd);
        free(s);
        return;
    }
    /* This thread becomes the deadline reaper: same priority, so a deadline is kept under load too. */
    if (io_prio > 0 && pthread_setschedprio(pthread_self(), io_prio) != 0) {
        tlog(LOG_WARN, "peer %s: cannot raise the reaper thread to priority %d; deadlines may be late under load",
             s->peer_name, io_prio);
    }
    tlog(LOG_INFO, "peer %s: link I/O thread at priority %d (wanted %d)", s->peer_name, tlink_io_priority(s->link), io_prio);
    /* Deadline reaper: answer overdue jobs with ETIMEDOUT and interrupt their blocked call. */
    (void)pthread_mutex_lock(&s->lock);
    while (!s->down) {
        struct timespec ts;
        (void)clock_gettime(CLOCK_MONOTONIC, &ts);
        ts.tv_nsec += 10 * 1000000L;
        if (ts.tv_nsec >= 1000000000L) {
            ts.tv_sec++;
            ts.tv_nsec -= 1000000000L;
        }
        (void)pthread_cond_timedwait(&s->cv, &s->lock, &ts);
        uint64_t now = ms_now();
        for (int i = 0; i < EXP_MAX_JOBS; i++) {
            struct job *j = &s->jobs[i];
            if (!j->used || now < j->deadline_ms) {
                continue;
            }
            if (!j->replied) {
                uint32_t id = j->id;
                (void)pthread_mutex_unlock(&s->lock);
                cancel_job(s, id, ETIMEDOUT);
                (void)pthread_mutex_lock(&s->lock);
            } else if (j->started) {
                (void)pthread_kill(j->thread, SIGUSR2); /* repeat until the call lets go */
            }
        }
    }
    /* Link down: interrupt running jobs, wait for them, release every handle. */
    uint64_t give_up = ms_now() + 5000;
    while (s->running > 0 && ms_now() < give_up) {
        for (int i = 0; i < EXP_MAX_JOBS; i++) {
            if (s->jobs[i].used && s->jobs[i].started) {
                s->jobs[i].replied = 1;
                (void)pthread_kill(s->jobs[i].thread, SIGUSR2);
            }
        }
        struct timespec ts;
        (void)clock_gettime(CLOCK_MONOTONIC, &ts);
        ts.tv_nsec += 20 * 1000000L;
        if (ts.tv_nsec >= 1000000000L) {
            ts.tv_sec++;
            ts.tv_nsec -= 1000000000L;
        }
        (void)pthread_cond_timedwait(&s->cv, &s->lock, &ts);
    }
    int released = 0;
    for (int i = 0; i < EXP_MAX_HANDLES; i++) {
        if (s->h[i].used) {
            handle_release(s, &s->h[i]);
            released++;
        }
    }
    /* Let the closer finish the queued closes, bounded like the jobs above. */
    s->closer_stop = 1;
    (void)pthread_cond_broadcast(&s->cv);
    give_up = ms_now() + 5000;
    while (s->closer_alive && ms_now() < give_up) {
        struct timespec ts;
        (void)clock_gettime(CLOCK_MONOTONIC, &ts);
        ts.tv_nsec += 20 * 1000000L;
        if (ts.tv_nsec >= 1000000000L) {
            ts.tv_sec++;
            ts.tv_nsec -= 1000000000L;
        }
        (void)pthread_cond_timedwait(&s->cv, &s->lock, &ts);
    }
    int stuck = s->running;
    int closing = s->closer_alive ? s->cq_n + s->closer_busy : 0;
    (void)pthread_mutex_unlock(&s->lock);
    tlog(LOG_INFO, "peer %s: session ended: %d handle(s) released, %ld denied, %ld timed out, %ld rate-limited, %ld busy%s",
         s->peer_name, released, s->denied, s->timeouts, s->rate_limited, s->busy,
         stuck > 0 || closing > 0 ? " (some requests or closes still blocked in a device; the process exits anyway)" : "");
    if (stuck == 0 && closing == 0) {
        (void)pthread_join(s->closer, NULL);
        tlink_free(s->link);
        free(s);
    }
}

/* Switch to the mapped user. Returns 0, or -1 (logged). */
static int drop_to(const char *user, const char *peer)
{
    struct passwd *pw = getpwnam(user);
    if (pw == NULL) {
        tlog(LOG_ERR, "peer %s: map_user '%s' does not exist on this node. fix: create the user (scripts/node_setup.sh) or correct the policy",
             peer, user);
        return -1;
    }
    if (pw->pw_uid == 0 || pw->pw_gid == 0) {
        tlog(LOG_ERR, "peer %s: map_user '%s' has uid or gid 0: refusing (root is never forwarded)", peer, user);
        return -1;
    }
    /* Replace the supplementary groups with only the mapped user's own group. (An empty list is checked
     * against gid 0 on QNX 8.0, so a non-root listener would need the setgid ability for gid 0; a list
     * with the mapped gid needs only that gid. Measured in M3.2.) */
    const char *step = "setgroups";
    gid_t only = pw->pw_gid;
    int r = setgroups(1, &only);
    if (r == 0) {
        step = "setgid";
        r = setgid(pw->pw_gid);
    }
    if (r == 0) {
        step = "setuid";
        r = setuid(pw->pw_uid);
    }
    if (r != 0) {
        int e = errno;
        char ty[64];
        if (sec_type_name(ty, sizeof(ty))) {
            tlog(LOG_ERR, "peer %s: cannot switch to user %s (uid %d): %s failed: %s. tetherd runs with security type "
                          "%s, whose policy does not allow this user. fix: map the peer to a user the policy allows, or "
                          "add setuid:%d and setgid:%d to `allow %s self:ability` and push the policy (docs/SECPOL.md)",
                 peer, user, (int)pw->pw_uid, step, strerror(e), ty, (int)pw->pw_uid, (int)pw->pw_gid, ty);
        } else {
            tlog(LOG_ERR, "peer %s: cannot switch to user %s (uid %d): %s failed: %s. fix: start tetherd as root, or with "
                          "on -A nonroot,allow,setuid:<uid>-<uid> -A nonroot,allow,setgid:<gid>-<gid> (docs/SECPOL.md)",
                 peer, user, (int)pw->pw_uid, step, strerror(e));
        }
        return -1;
    }
    gid_t gl[4];
    int ng = getgroups(4, gl);
    if (setuid(0) == 0 || setgid(0) == 0 || getuid() == 0 || geteuid() == 0 || getgid() == 0 || ng != 1 || gl[0] != only) {
        tlog(LOG_ERR, "peer %s: still able to regain root after dropping to %s: refusing", peer, user);
        return -1;
    }
    tlog(LOG_INFO, "peer %s: serving as user %s (uid %d gid %d)", peer, user, (int)getuid(), (int)getgid());
    return 0;
}

/* Ask the listener over the control socket whether this peer may start a session. 0 = admitted. */
static int admit_session(int ctl, int peer)
{
    int32_t msg = peer;
    if (write(ctl, &msg, sizeof(msg)) != (ssize_t)sizeof(msg)) {
        return -1;
    }
    struct pollfd pf = { ctl, POLLIN, 0 };
    uint8_t verdict = 0;
    if (poll(&pf, 1, 2000) != 1 || read(ctl, &verdict, 1) != 1) {
        return -1;
    }
    return verdict == 1 ? 0 : -1;
}

/* Tell a refused peer why (one ERROR frame), then close TLS. Best effort: the socket is non-blocking.
 * The peer's HELLO is still unread: closing now would send a TCP reset that discards the ERROR frame, so
 * half-close and drain the socket for at most 500 ms first (lingering close). */
static void refuse_session(SSL *ssl, int fd, const char *why)
{
    uint8_t pl[256], hb[TP_HDR_LEN];
    struct tp_error e = { TP_EBUSY, (uint16_t)strlen(why), why };
    int n = tp_enc_error(&e, pl, sizeof(pl));
    struct tp_hdr h = { TP_VERSION, TP_ERROR, 0, 0, 0, 0, (uint32_t)(n > 0 ? n : 0) };
    if (n > 0 && tp_hdr_encode(&h, hb) == (int)TP_HDR_LEN) {
        uint8_t frame[TP_HDR_LEN + sizeof(pl)];
        memcpy(frame, hb, TP_HDR_LEN);
        memcpy(frame + TP_HDR_LEN, pl, (size_t)n);
        (void)SSL_write(ssl, frame, (int)(TP_HDR_LEN + (size_t)n));
    }
    (void)SSL_shutdown(ssl);
    (void)shutdown(fd, SHUT_WR);
    uint64_t until = tlink_now_us() + 500000u;
    for (;;) {
        uint64_t now = tlink_now_us();
        if (now >= until) {
            break;
        }
        struct pollfd pf = { fd, POLLIN, 0 };
        if (poll(&pf, 1, (int)((until - now) / 1000u) + 1) != 1) {
            break;
        }
        uint8_t junk[512];
        if (read(fd, junk, sizeof(junk)) <= 0) {
            break; /* end of file: the peer has closed too */
        }
    }
}

static void worker(const struct tether_policy *pol, SSL_CTX *ctx, int fd, int ctl, const char *addr)
{
    uint8_t fp[32];
    char err[256];
    SSL *ssl = tls_handshake(ctx, fd, 1, 5000, fp, err, sizeof(err));
    if (ssl == NULL) {
        tlog(LOG_WARN, "connection from %s refused: %s", addr, err);
        audit(addr, "connect", NULL, EACCES, 1, 0, err);
        (void)close(fd);
        return;
    }
    int peer = pol_peer_by_fingerprint(pol, fp);
    if (peer < 0 || !pol->peers[peer].has_map_user) {
        char f[72];
        pol_format_fingerprint(fp, f);
        tlog(LOG_WARN, "connection from %s refused: certificate %s is not a peer allowed to use this node", addr, f);
        audit(addr, "connect", NULL, EACCES, 1, 0, "certificate not allowed");
        SSL_free(ssl);
        (void)close(fd);
        return;
    }
    char tag[96];
    (void)snprintf(tag, sizeof(tag), "tetherd-exporter[%s]", pol->peers[peer].name);
    log_set_tag(tag);
    tlog(LOG_INFO, "peer %s authenticated from %s", pol->peers[peer].name, addr);
    if (admit_session(ctl, peer) != 0) {
        tlog(LOG_WARN, "connection from %s refused: peer %s already has a session (one per peer)", addr,
             pol->peers[peer].name);
        audit(pol->peers[peer].name, "connect", NULL, EBUSY, 1, 0, "peer already has a session");
        refuse_session(ssl, fd, "this peer already has a session on this node (one per peer); retry after it ends");
        SSL_free(ssl);
        (void)close(fd);
        return;
    }
    if (drop_to(pol->peers[peer].map_user, pol->peers[peer].name) != 0) {
        SSL_free(ssl);
        (void)close(fd);
        return;
    }
    audit(pol->peers[peer].name, "connect", NULL, 0, 0, 0, addr);
    serve(pol, peer, ssl, fd);
}

/* A worker as the listener sees it: control socket, and the peer it serves once admitted (-1 before). */
struct kid {
    pid_t pid;
    int   ctl;
    int   peer;
};

int exporter_run(const struct tether_policy *pol, SSL_CTX *ctx)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_sigusr2; /* no SA_RESTART: interrupts blocked calls */
    (void)sigemptyset(&sa.sa_mask);
    (void)sigaction(SIGUSR2, &sa, NULL);
    (void)signal(SIGPIPE, SIG_IGN);
    (void)signal(SIGCHLD, SIG_IGN); /* reap workers automatically */

    int ls = socket(AF_INET, SOCK_STREAM, 0);
    if (ls < 0) {
        tlog(LOG_ERR, "socket: %s", strerror(errno));
        return 1;
    }
    int one = 1;
    (void)setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in sin;
    memset(&sin, 0, sizeof(sin));
    sin.sin_family = AF_INET;
    sin.sin_port = htons(pol->listen_port);
    if (inet_pton(AF_INET, pol->listen_host, &sin.sin_addr) != 1) {
        tlog(LOG_ERR, "listen address %s is not an IPv4 address. fix: use e.g. 0.0.0.0:7755", pol->listen_host);
        return 1;
    }
    if (bind(ls, (struct sockaddr *)&sin, sizeof(sin)) != 0 || listen(ls, 16) != 0) {
        tlog(LOG_ERR, "cannot listen on %s:%u: %s. fix: stop the other process on that port or change listen",
             pol->listen_host, pol->listen_port, strerror(errno));
        return 1;
    }
    tlog(LOG_INFO, "exporter listening on %s:%u, %d export(s), %d peer(s)", pol->listen_host, pol->listen_port,
         pol->nexports, pol->npeers);
    struct kid kids[EXP_MAX_KIDS];
    int nkids = 0;
    long overflow = 0;
    for (;;) {
        struct pollfd pf[1 + EXP_MAX_KIDS];
        pf[0].fd = ls;
        pf[0].events = POLLIN;
        pf[0].revents = 0;
        for (int i = 0; i < nkids; i++) {
            pf[1 + i].fd = kids[i].ctl;
            pf[1 + i].events = POLLIN;
            pf[1 + i].revents = 0;
        }
        int pr = poll(pf, (nfds_t)(1 + nkids), -1);
        if (pr < 0) {
            if (errno == EINTR) {
                continue;
            }
            tlog(LOG_ERR, "poll: %s", strerror(errno));
            return 1;
        }
        /* Control messages from workers: an admission request, or end of file when the worker exits. */
        for (int i = nkids - 1; i >= 0; i--) {
            if (pf[1 + i].revents == 0) {
                continue;
            }
            int32_t peer = -1;
            ssize_t r = read(kids[i].ctl, &peer, sizeof(peer));
            if (r == (ssize_t)sizeof(peer) && kids[i].peer < 0 && peer >= 0 && peer < pol->npeers) {
                int busy = 0;
                for (int k = 0; k < nkids; k++) {
                    busy |= (k != i && kids[k].peer == peer);
                }
                uint8_t verdict = busy ? 0 : 1;
                if (!busy) {
                    kids[i].peer = peer;
                }
                if (write(kids[i].ctl, &verdict, 1) == 1) {
                    continue;
                }
            }
            /* EOF, error or a malformed message: forget the worker (it has exited or will). */
            (void)close(kids[i].ctl);
            kids[i] = kids[--nkids];
        }
        if ((pf[0].revents & POLLIN) == 0) {
            continue;
        }
        struct sockaddr_in pa;
        socklen_t pl = sizeof(pa);
        int fd = accept(ls, (struct sockaddr *)&pa, &pl);
        if (fd < 0) {
            if (errno == EINTR || errno == ECONNABORTED || errno == EAGAIN) {
                continue;
            }
            tlog(LOG_ERR, "accept: %s", strerror(errno));
            return 1;
        }
        char addr[64];
        char ip[INET_ADDRSTRLEN] = "?";
        (void)inet_ntop(AF_INET, &pa.sin_addr, ip, sizeof(ip));
        (void)snprintf(addr, sizeof(addr), "%s:%u", ip, ntohs(pa.sin_port));
        int pending = 0;
        for (int k = 0; k < nkids; k++) {
            pending += (kids[k].peer < 0);
        }
        if (pending >= EXP_MAX_PENDING || nkids >= EXP_MAX_KIDS) {
            (void)close(fd);
            overflow++;
            if (overflow == 1 || overflow % 100 == 0) {
                tlog(LOG_WARN, "connection from %s refused: %d handshakes already pending (limit %d), %ld refused so far",
                     addr, pending, EXP_MAX_PENDING, overflow);
                audit(addr, "connect", NULL, EAGAIN, 1, 0, "too many pending handshakes");
            }
            continue;
        }
        int sv[2];
        if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0) {
            tlog(LOG_ERR, "socketpair: %s", strerror(errno));
            (void)close(fd);
            continue;
        }
        pid_t pid = fork();
        if (pid < 0) {
            tlog(LOG_ERR, "fork: %s", strerror(errno));
            (void)close(fd);
            (void)close(sv[0]);
            (void)close(sv[1]);
            continue;
        }
        if (pid == 0) {
            log_after_fork();
            (void)close(ls);
            (void)close(sv[0]);
            for (int k = 0; k < nkids; k++) {
                (void)close(kids[k].ctl);
            }
            (void)setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
            worker(pol, ctx, fd, sv[1], addr);
            _exit(0);
        }
        (void)close(fd);
        (void)close(sv[1]);
        kids[nkids].pid = pid;
        kids[nkids].ctl = sv[0];
        kids[nkids].peer = -1;
        nkids++;
    }
}
