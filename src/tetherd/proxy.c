/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Proxy (client role of tetherd): a resource manager attached at /net/<peer> for every peer that has an
 * address in the policy. Unchanged programs open /net/<peer>/<path>; each request is forwarded over the
 * peer's authenticated link and answered with a deferred reply (_RESMGR_NOREPLY, then MsgReply/MsgError
 * from the link thread), so one slow remote never blocks other clients.
 *
 * Bounded failure (spec section 4):
 *   - every request has a deadline; the reaper answers ETIMEDOUT and sends CANCEL;
 *   - a client that unblocks itself (TimerTimeout, signal) gets EINTR (checked with _NTO_MI_UNBLOCK_REQ);
 *   - peer unreachable at open -> EHOSTDOWN; link lost -> requests in flight fail, open handles fail with
 *     ENOTCONN until closed (unless the export is `reopen: stateless`: then they are reopened once);
 *   - a non-blocking open while the link is not up -> EAGAIN.
 * The link is kept up with heartbeats; on a down verdict it reconnects at once (back-off 100 ms doubling
 * to 2 s, reset on success), never waiting for TCP retransmission (M0 lesson 6).
 * Combined messages (open + io in one MsgSend) are served synchronously in the handler thread (M0 lesson 3).
 *
 * Read-ahead (M9.2): a regular file opened read-only (the exporter says so in the OPEN reply) is read with
 * positional reads (PREAD at the handle's position, kept here), so several can be in flight at once. After
 * the first read that filled the client's buffer, up to RA_DEPTH chunks of RA_CHUNK bytes ahead are
 * requested and kept; later reads are served from them. Devices, FIFOs and other servers are never read
 * ahead: the exporter refuses PREAD on anything but a regular file, so no data is taken that a client did
 * not ask for. Read-ahead uses at most half of the peer's window and RA_TOTAL bytes in all; `tetherd -R`
 * turns it off.
 * /net/<peer>/.status is served locally: link state, RTT and counters as text.
 *
 * Readiness (select, poll, ionotify; M7.3): an io_notify handler must answer at once (QNX docs: never
 * _RESMGR_NOREPLY), so it answers from the handle's remembered readiness and arms the client's event. While
 * a client is armed, a long-poll (POLL request) runs on the exporter; its result is remembered and triggers
 * the armed events. Readiness is forgotten at the next read, write or devctl on the handle. A lost link
 * triggers every armed event, so the client wakes and its next call returns the error (ENOTCONN).
 */
#include "proxy.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <netdb.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <dirent.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <sys/stat.h>

struct pocb;
#define IOFUNC_OCB_T        struct pocb
#define RESMGR_OCB_T        struct pocb
#define THREAD_POOL_PARAM_T dispatch_context_t
#include <sys/iofunc.h> /* before dispatch.h: makes the connect handle an iofunc_attr_t */
#include <sys/dispatch.h>
#include <sys/neutrino.h>

#include "link.h"
#include "log.h"
#include "proto.h"

#define MAX_JOBS      256
#define RA_DEPTH      4                 /* read-ahead chunks in flight or kept, per handle */
#define RA_CHUNK      TP_MAX_DATA
#define RA_TOTAL      (16u << 20)       /* read-ahead bytes reserved or kept, all handles */
#define STATUS_MAX    2048
#define DIRENT_ALIGN  8u

enum pstate { P_DOWN, P_CONNECTING, P_UP };

struct peer {
    iofunc_attr_t          attr;      /* first: the connect handlers get &attr as their handle */
    int                    idx;
    const struct pol_peer *cfg;
    char                   mount[POL_NAME_MAX + 8];
    enum pstate            state;
    struct tlink          *link;
    struct tlink          *old_link;  /* freed by the connector, never in a callback */
    uint32_t               gen;       /* link generation; handles carry the one they were opened on */
    int                    want_connect;
    uint64_t               backoff_ms, next_try_ms, last_try_ms;
    pthread_cond_t         cv;
    uint32_t               hello_id;
    int                    hello_done;
    char                   remote_name[POL_NAME_MAX + 1];
    char                   last_err[256];
    uint64_t               state_since_ms;
    long connects, connect_failures, link_losses, requests, timeouts, unblocks, stale, reopens, errors_remote;
    long window_waits; /* requests that waited on this node because max_inflight were in flight */
    uint64_t               last_down_ms, last_up_ms;
};

struct pocb {
    iofunc_ocb_t hdr;          /* first: the iofunc defaults use it */
    struct peer *p;
    uint32_t     handle;
    uint32_t     gen;
    int          stateless;
    int          refs;         /* the OCB itself + one per job; guarded by g.lock */
    char        *status;       /* .status snapshot (local OCB, no remote handle) */
    size_t       status_len;
    uint32_t     oflag;        /* for a stateless reopen */
    char         path[TP_MAX_PATH + 1];
    /* readiness (M7.3), guarded by g.lock */
    iofunc_notify_t nop[3];    /* armed client events: input, output, out-of-band */
    uint32_t     ready;        /* TP_POLL_* conditions seen met since the last read/write/devctl */
    uint32_t     want;         /* TP_POLL_* conditions some client is armed for */
    int          polling;      /* a POLL request is in flight */
    int          closed;       /* close_ocb ran: no more polls */
    uint64_t     poll_next_ms; /* earliest time for the next POLL */
    uint8_t      poll_prio;
    struct pocb *armed_next;   /* on g.armed while want != 0 */
    int          on_armed;
    /* positional reads and read-ahead (M9.2), guarded by g.lock */
    int          positional;   /* regular file opened read-only: reads are PREAD at pos */
    uint64_t     pos;          /* the handle's position */
    int          rd_busy;      /* a client read is in flight: reads on one handle are served in turn */
    int          ra_on;        /* a read filled the client's buffer: read ahead */
    uint64_t     ra_next;      /* first byte not yet asked for */
    uint64_t     ra_eof;       /* a short reply showed the end of the file here (UINT64_MAX: not seen) */
    uint32_t     ra_epoch;     /* bumped by lseek and reopen: older results are dropped */
    int          ra_jobs;      /* read-ahead requests in flight */
    uint8_t      rd_prio;      /* priority of the last client read (read-ahead runs at it) */
    struct { uint64_t off; uint32_t len; uint8_t *data; } ra[RA_DEPTH]; /* kept chunks (data NULL: free) */
};

enum jmode { J_DEFERRED, J_SYNC };
enum jkind { K_OPEN, K_REOPEN, K_READ, K_READDIR, K_WRITE, K_LSEEK, K_FSTAT, K_STAT, K_DEVCTL, K_CLOSE, K_POLL, K_PREAD };

struct job {
    int            used;
    enum jmode     mode;
    enum jkind     kind;
    struct peer   *p;
    rcvid_t        rcvid;
    uint32_t       id;
    uint8_t        type, op;
    int            sent;          /* on the link of generation sent_gen */
    uint32_t       sent_gen;
    int            waiting;       /* waiting for the link to come up, or for room in the peer's window */
    int            window_waited; /* counted once in window_waits */
    int            replied;       /* client answered */
    int            done;          /* result present (sync jobs) */
    int            err;           /* local errno result, 0 = ok */
    uint64_t       deadline_ms;
    struct pocb   *ocb;           /* holds one reference */
    /* open binding (deferred opens bind from the link thread with the saved context) */
    int            ctp_id;
    struct _msg_info info;
    uint32_t       ioflag;
    uint32_t       oflag;
    char           path[TP_MAX_PATH + 1];
    /* request */
    struct tp_hdr  h;
    uint8_t       *payload;
    /* result */
    struct tp_reply r;
    uint8_t       *data;          /* copy of reply data */
    size_t         want;          /* READ/READDIR/PREAD: client buffer size */
    /* PREAD (M9.2) */
    uint64_t       off;           /* file offset asked for */
    uint32_t       asked;         /* bytes asked for */
    uint32_t       epoch;         /* the handle's ra_epoch when sent */
    int            ra;            /* read-ahead (no client yet; holds an RA_CHUNK reservation) */
    pthread_cond_t cv;
};

static struct {
    pthread_mutex_t lock;
    struct job      jobs[MAX_JOBS];
    struct peer    *peers;
    int             npeers;
    const struct tether_policy *pol;
    SSL_CTX        *ctx;
    dispatch_t     *dpp;
    resmgr_io_funcs_t io_funcs;
    resmgr_connect_funcs_t connect_funcs;
    atomic_uint     next_id;
    long            live_ocbs;
    struct pocb    *armed;     /* handles with armed readiness events */
    int             no_readahead; /* tetherd -R */
    size_t          ra_bytes;  /* read-ahead bytes reserved or kept */
    pthread_cond_t  rd_cv;     /* a positional handle's client read finished */
} g;

void proxy_set_readahead(int on)
{
    g.no_readahead = !on;
}

static uint64_t ms_now(void)
{
    return tlink_now_us() / 1000u;
}

static void abs_time(struct timespec *ts, uint64_t ms_from_now)
{
    (void)clock_gettime(CLOCK_MONOTONIC, ts);
    ts->tv_sec += (time_t)(ms_from_now / 1000u);
    ts->tv_nsec += (long)((ms_from_now % 1000u) * 1000000u);
    if (ts->tv_nsec >= 1000000000L) {
        ts->tv_sec++;
        ts->tv_nsec -= 1000000000L;
    }
}

static const char *state_name(enum pstate s)
{
    return s == P_UP ? "up" : s == P_CONNECTING ? "connecting" : "down";
}

/* ---------- sending ---------- */

/* Send a frame on the peer's current link. Caller holds g.lock. Returns 0 or -errno. */
static int peer_send_locked(struct peer *p, const struct tp_hdr *h, const void *payload)
{
    if (p->state != P_UP || p->link == NULL) {
        return -ENOTCONN;
    }
    return tlink_send(p->link, h, payload);
}

static void send_cancel_locked(struct job *j)
{
    if (!j->sent || j->sent_gen != j->p->gen) {
        return;
    }
    uint8_t pl[4];
    (void)tp_enc_u32(j->id, pl, sizeof(pl));
    struct tp_hdr h = { TP_VERSION, TP_CANCEL, 0, 0, atomic_fetch_add(&g.next_id, 1u), 0, 4 };
    (void)peer_send_locked(j->p, &h, pl);
}

static void send_close_locked(struct peer *p, uint32_t handle, uint32_t gen)
{
    if (handle == 0 || gen != p->gen) {
        return; /* the remote session (and its handles) is gone with the old link */
    }
    uint8_t pl[4];
    (void)tp_enc_u32(handle, pl, sizeof(pl));
    struct tp_hdr h = { TP_VERSION, TP_CLOSE, 0, 0, atomic_fetch_add(&g.next_id, 1u), p->cfg->timeout_ms, 4 };
    (void)peer_send_locked(p, &h, pl); /* the reply is ignored: no job waits for it */
}

/* ---------- OCB references ---------- */

static void ra_clear_locked(struct pocb *o);

static void ocb_unref_locked(struct pocb *o)
{
    if (--o->refs > 0) {
        return;
    }
    ra_clear_locked(o);
    if (o->status == NULL) {
        send_close_locked(o->p, o->handle, o->gen);
    }
    free(o->status);
    free(o);
    g.live_ocbs--;
}

/* ---------- jobs ---------- */

static void job_free_locked(struct job *j)
{
    if (j->ocb != NULL) {
        ocb_unref_locked(j->ocb);
    }
    free(j->payload);
    free(j->data);
    pthread_cond_t cv = j->cv;
    memset(j, 0, sizeof(*j));
    j->cv = cv;
}

/* Create a job for request type/op with an encoded payload (copied). Caller holds g.lock.
 * Returns NULL with *err set. */
static struct job *job_new_locked(struct peer *p, enum jmode mode, enum jkind kind, uint8_t type, uint8_t op,
                                  struct pocb *ocb, const uint8_t *payload, int plen, uint8_t prio, int *err)
{
    if (plen < 0) {
        *err = EINVAL;
        return NULL;
    }
    uint8_t *copy = malloc(plen > 0 ? (size_t)plen : 1u);
    if (copy == NULL) {
        *err = ENOMEM;
        return NULL;
    }
    memcpy(copy, payload, (size_t)plen);
    struct job *j = NULL;
    for (int i = 0; i < MAX_JOBS; i++) {
        if (!g.jobs[i].used) {
            j = &g.jobs[i];
            break;
        }
    }
    if (j == NULL) {
        free(copy);
        tlog(LOG_WARN, "%s: %d requests in flight, refusing more with EAGAIN", p->mount, MAX_JOBS);
        *err = EAGAIN;
        return NULL;
    }
    j->used = 1;
    j->mode = mode;
    j->kind = kind;
    j->p = p;
    j->id = atomic_fetch_add(&g.next_id, 1u);
    j->type = type;
    j->op = op;
    j->deadline_ms = ms_now() + p->cfg->timeout_ms;
    j->payload = copy;
    j->h = (struct tp_hdr){ TP_VERSION, type, 0, prio, j->id, p->cfg->timeout_ms, (uint32_t)plen };
    if (ocb != NULL) {
        j->ocb = ocb;
        ocb->refs++;
    }
    p->requests++;
    return j;
}

static struct job *job_new(struct peer *p, enum jmode mode, enum jkind kind, uint8_t type, uint8_t op,
                           struct pocb *ocb, const uint8_t *payload, int plen, uint8_t prio, int *err)
{
    (void)pthread_mutex_lock(&g.lock);
    struct job *j = job_new_locked(p, mode, kind, type, op, ocb, payload, plen, prio, err);
    (void)pthread_mutex_unlock(&g.lock);
    return j;
}

/* A request needs the link: try soon (at most one attempt per 100 ms), not after the full back-off. */
static void kick_connector_locked(struct peer *p)
{
    p->want_connect = 1;
    uint64_t soon = p->last_try_ms + 100;
    if (p->next_try_ms > soon) {
        p->next_try_ms = soon;
    }
    (void)pthread_cond_signal(&p->cv);
}

/* Requests sent on the current link and not answered yet: the exporter counts the same ones against
 * max_inflight_per_peer (CLOSE is not a job there). Caller holds g.lock. */
static int peer_inflight_locked(const struct peer *p)
{
    int n = 0;
    for (int i = 0; i < MAX_JOBS; i++) {
        const struct job *j = &g.jobs[i];
        n += (j->used && j->p == p && j->sent && !j->done && j->sent_gen == p->gen && j->h.type != TP_CLOSE);
    }
    return n;
}

/* Send the job now, or park it until the link is up or the peer's window (max_inflight) has room.
 * Caller holds g.lock. Returns 0 or an errno. */
static int job_dispatch_locked(struct job *j)
{
    struct peer *p = j->p;
    if (p->state == P_UP && j->h.type != TP_CLOSE && peer_inflight_locked(p) >= (int)p->cfg->max_inflight) {
        if ((j->h.flags & TP_F_NONBLOCK) != 0) {
            return EAGAIN;
        }
        j->waiting = 1; /* sent by pump_window_locked() when a reply frees a slot, or ETIMEDOUT */
        if (!j->window_waited) {
            j->window_waited = 1;
            p->window_waits++;
        }
        return 0;
    }
    if (p->state == P_UP) {
        uint64_t now = ms_now();
        j->h.deadline_ms = now < j->deadline_ms ? (uint32_t)(j->deadline_ms - now) : 1u;
        int r = peer_send_locked(p, &j->h, j->payload);
        if (r == 0) {
            j->sent = 1;
            j->sent_gen = p->gen;
            return 0;
        }
        if (r != -ENOTCONN) {
            return -r;
        }
    }
    if ((j->h.flags & TP_F_NONBLOCK) != 0) {
        return EAGAIN;
    }
    j->waiting = 1;
    kick_connector_locked(p);
    return 0;
}

static void job_complete_locked(struct job *j);

/* A reply freed a slot: send the oldest parked requests while the window has room. Caller holds g.lock. */
static void pump_window_locked(struct peer *p)
{
    while (p->state == P_UP && peer_inflight_locked(p) < (int)p->cfg->max_inflight) {
        struct job *next = NULL;
        for (int i = 0; i < MAX_JOBS; i++) {
            struct job *j = &g.jobs[i];
            if (j->used && j->p == p && j->waiting && !j->done && (next == NULL || j->id - next->id > 0x80000000u)) {
                next = j; /* smallest id, wrap-safe */
            }
        }
        if (next == NULL) {
            return;
        }
        next->waiting = 0;
        int e = job_dispatch_locked(next);
        if (e != 0) {
            next->err = e;
            job_complete_locked(next);
        } else if (next->waiting) {
            return; /* parked again (cannot send now) */
        }
    }
}

/* ---------- readiness (M7.3) ---------- */

/* Long-polls per peer at the same time: at most a quarter of the window, so armed handles never starve
 * ordinary requests. More armed handles are polled in turn (each poll ends before the deadline). */
static int poll_cap(const struct peer *p)
{
    int cap = (int)p->cfg->max_inflight / 4;
    return cap < 1 ? 1 : cap;
}

static int peer_polls_locked(const struct peer *p)
{
    int n = 0;
    for (int i = 0; i < MAX_JOBS; i++) {
        n += (g.jobs[i].used && g.jobs[i].p == p && g.jobs[i].kind == K_POLL);
    }
    return n;
}

static uint32_t armed_conditions(const struct pocb *o)
{
    return (o->nop[IOFUNC_NOTIFY_INPUT].list != NULL ? TP_POLL_IN : 0u) |
           (o->nop[IOFUNC_NOTIFY_OUTPUT].list != NULL ? TP_POLL_OUT : 0u) |
           (o->nop[IOFUNC_NOTIFY_OBAND].list != NULL ? TP_POLL_PRI : 0u);
}

static int notify_trig(uint32_t c)
{
    return ((c & TP_POLL_IN) ? _NOTIFY_COND_INPUT : 0) | ((c & TP_POLL_OUT) ? _NOTIFY_COND_OUTPUT : 0) |
           ((c & TP_POLL_PRI) ? _NOTIFY_COND_OBAND : 0);
}

static void armed_unlink_locked(struct pocb *o)
{
    for (struct pocb **pp = &g.armed; *pp != NULL; pp = &(*pp)->armed_next) {
        if (*pp == o) {
            *pp = o->armed_next;
            break;
        }
    }
    o->armed_next = NULL;
    o->on_armed = 0;
}

/* Conditions met (or an error, which wakes everyone so the next call reports it): remember them and
 * deliver the armed events. Caller holds g.lock. */
static void notify_met_locked(struct pocb *o, uint32_t met)
{
    if ((met & (TP_POLL_ERR | TP_POLL_HUP)) != 0) {
        met |= TP_POLL_IN | TP_POLL_OUT | TP_POLL_PRI;
    }
    o->ready |= met & (TP_POLL_IN | TP_POLL_OUT | TP_POLL_PRI);
    if (met & TP_POLL_IN) {
        iofunc_notify_trigger(o->nop, 1, IOFUNC_NOTIFY_INPUT);
    }
    if (met & TP_POLL_OUT) {
        iofunc_notify_trigger(o->nop, 1, IOFUNC_NOTIFY_OUTPUT);
    }
    if (met & TP_POLL_PRI) {
        iofunc_notify_trigger(o->nop, 1, IOFUNC_NOTIFY_OBAND);
    }
    o->want = armed_conditions(o);
    if (o->want == 0 && o->on_armed) {
        armed_unlink_locked(o);
    }
}

/* Move an armed handle to the end of g.armed. Called when its POLL starts, so the scans (which go from the
 * head) reach the handles that waited longest first: with more armed handles than poll_cap() they are
 * polled in turn instead of the same ones again (found in AUDIT.4). Caller holds g.lock. */
static void armed_to_tail_locked(struct pocb *o)
{
    armed_unlink_locked(o);
    struct pocb **pp = &g.armed;
    while (*pp != NULL) {
        pp = &(*pp)->armed_next;
    }
    *pp = o;
    o->on_armed = 1;
}

static int job_dispatch_locked(struct job *j);

/* Start a POLL for an armed handle if none runs and the peer has room. Caller holds g.lock. */
static void poll_issue_locked(struct pocb *o, uint64_t now)
{
    struct peer *p = o->p;
    if (o->polling || o->want == 0 || o->closed || now < o->poll_next_ms || o->gen != p->gen ||
        p->state != P_UP || peer_polls_locked(p) >= poll_cap(p)) {
        return;
    }
    uint8_t pl[64];
    struct tp_io io = { o->handle, TP_IO_POLL, 0, o->want, 0, 0, NULL };
    int n = tp_enc_io(&io, pl, sizeof(pl));
    int e = 0;
    struct job *j = job_new_locked(p, J_DEFERRED, K_POLL, TP_IO, TP_IO_POLL, o, pl, n, o->poll_prio, &e);
    if (j == NULL) {
        o->poll_next_ms = now + 100u;
        return;
    }
    j->replied = 1; /* no client waits on this request: the reaper must not answer it */
    o->polling = 1;
    e = job_dispatch_locked(j);
    if (e != 0) {
        o->polling = 0;
        o->poll_next_ms = now + 100u;
        job_free_locked(j);
        return;
    }
    if (o->on_armed) {
        armed_to_tail_locked(o);
    }
}

/* A POLL ended (j->err / j->r.status). Caller holds g.lock; the job is freed by the caller. */
static void poll_done_locked(struct job *j)
{
    struct pocb *o = j->ocb;
    o->polling = 0;
    if (o->closed) {
        return;
    }
    uint64_t now = ms_now();
    if (j->err == 0) {
        o->poll_next_ms = now;
        if (j->r.status > 0) {
            notify_met_locked(o, (uint32_t)j->r.status);
        }
    } else if (j->err == ETIMEDOUT || j->err == EAGAIN || j->err == ECANCELED || j->err == EINTR) {
        o->poll_next_ms = now + 100u; /* nothing learned: ask again a little later */
    } else {
        /* ENOTCONN (link lost), EBADF, EACCES, ...: wake the clients; their next call shows the error. */
        tlog(LOG_INFO, "%s: readiness of %s: %s; waking armed clients", o->p->mount, o->path, strerror(j->err));
        notify_met_locked(o, TP_POLL_ERR);
        o->poll_next_ms = now + 100u;
    }
}

/* ---------- replying to clients ---------- */

static int pack_dirents(const struct tp_reply *r, uint8_t *out, size_t cap, size_t *used)
{
    size_t pos = 0, rp = 0;
    uint64_t ino;
    const char *name;
    uint16_t nl;
    int k;
    while ((k = tp_dirent_next(r->data, r->data_len, &rp, &ino, &name, &nl)) == 1) {
        size_t reclen = offsetof(struct dirent, d_name) + nl + 1;
        reclen = (reclen + DIRENT_ALIGN - 1) & ~(size_t)(DIRENT_ALIGN - 1);
        if (pos + reclen > cap) {
            return EOVERFLOW; /* cannot happen: we ask the exporter for at most cap / 3 bytes */
        }
        struct dirent *d = (struct dirent *)(void *)(out + pos);
        memset(d, 0, reclen);
        d->d_ino = (ino_t)ino;
        d->d_reclen = (int16_t)reclen;
        d->d_namelen = (int16_t)nl;
        memcpy(d->d_name, name, nl);
        pos += reclen;
    }
    *used = pos;
    return k == 0 ? 0 : EBADMSG;
}

static void stat_from_wire(const struct tp_stat *w, struct stat *st)
{
    memset(st, 0, sizeof(*st));
    st->st_mode = (mode_t)tp_mode_from_wire(w->mode);
    st->st_uid = (uid_t)w->uid;
    st->st_gid = (gid_t)w->gid;
    st->st_nlink = (nlink_t)w->nlink;
    st->st_size = (off_t)w->size;
    st->st_ino = (ino_t)w->ino;
    st->st_dev = (dev_t)w->dev;
    st->st_rdev = (dev_t)w->rdev;
    st->st_blocks = (blkcnt_t)w->blocks;
    st->st_blksize = (blksize_t)w->blksize;
    st->st_atime = (time_t)w->atime_s;
    st->st_mtime = (time_t)w->mtime_s;
    st->st_ctime = (time_t)w->ctime_s;
}

static struct pocb *ocb_new(struct peer *p, uint32_t ioflag)
{
    struct pocb *o = calloc(1, sizeof(*o));
    if (o == NULL) {
        return NULL;
    }
    o->hdr.attr = &p->attr;
    o->hdr.ioflag = ioflag;
    o->p = p;
    o->refs = 1;
    IOFUNC_NOTIFY_INIT(o->nop);
    return o;
}

/* Fill a new OCB from its OPEN job: handle flags from the exporter (M9.2: regular file -> positional). */
static void ocb_from_open(struct pocb *o, const struct job *j)
{
    uint32_t fl = (uint32_t)j->r.status;
    o->stateless = (fl & TP_OPEN_STATELESS) != 0;
    o->oflag = j->oflag;
    o->positional = !g.no_readahead && (fl & TP_OPEN_REGULAR) != 0 && (j->oflag & TP_O_ACCMODE) == 0u;
    o->ra_eof = UINT64_MAX;
    (void)snprintf(o->path, sizeof(o->path), "%s", j->path);
}

/* Reply to a deferred job's client with its result. Caller holds g.lock and has set j->replied. */
static void reply_deferred_locked(struct job *j)
{
    rcvid_t rc = j->rcvid;
    if (j->err != 0) {
        (void)MsgError(rc, j->err);
        return;
    }
    switch (j->kind) {
    case K_OPEN: {
        struct pocb *o = ocb_new(j->p, j->ioflag);
        if (o == NULL) {
            (void)MsgError(rc, ENOMEM);
            send_close_locked(j->p, j->r.handle, j->sent_gen);
            break;
        }
        o->handle = j->r.handle;
        o->gen = j->sent_gen;
        ocb_from_open(o, j);
        resmgr_context_t ctx;
        memset(&ctx, 0, sizeof(ctx));
        ctx.rcvid = rc;
        ctx.info = j->info;
        ctx.id = j->ctp_id;
        ctx.dpp = g.dpp;
        /* resmgr_open_bind() uses only ctp->id and ctp->info (M0 lesson 4). */
        if (resmgr_open_bind(&ctx, o, &g.io_funcs) == -1) {
            int e = errno;
            tlog(LOG_WARN, "resmgr_open_bind failed: %s", strerror(e));
            free(o);
            (void)MsgError(rc, e);
            send_close_locked(j->p, j->r.handle, j->sent_gen);
            break;
        }
        g.live_ocbs++;
        (void)MsgReply(rc, EOK, NULL, 0);
        break;
    }
    case K_READ:
        (void)MsgReply(rc, j->r.status, j->data, j->r.data_len);
        break;
    case K_READDIR: {
        size_t cap = j->want;
        uint8_t *buf = malloc(cap > 0 ? cap : 1);
        size_t used = 0;
        int e = (buf == NULL) ? ENOMEM : pack_dirents(&j->r, buf, cap, &used);
        if (e != 0) {
            (void)MsgError(rc, e);
        } else {
            (void)MsgReply(rc, (long)used, buf, used); /* readdir: the status is the byte count */
        }
        free(buf);
        break;
    }
    case K_WRITE:
        (void)MsgReply(rc, j->r.status, NULL, 0);
        break;
    case K_LSEEK: {
        uint64_t off = (uint64_t)j->r.offset;
        (void)MsgReply(rc, EOK, &off, sizeof(off));
        break;
    }
    case K_FSTAT:
    case K_STAT: {
        struct stat st;
        stat_from_wire(&j->r.st, &st);
        /* QNX 8.0: the status of an _IO_STAT reply is the stat form (M0 lesson 2). */
        (void)MsgReply(rc, _STAT_FORM_T64_2008, &st, sizeof(st));
        break;
    }
    case K_DEVCTL: {
        struct _io_devctl_reply o;
        memset(&o, 0, sizeof(o));
        o.ret_val = j->r.ret_val;
        o.nbytes = j->r.data_len;
        iov_t iov[2];
        SETIOV(&iov[0], &o, sizeof(o));
        SETIOV(&iov[1], j->data, j->r.data_len);
        (void)MsgReplyv(rc, EOK, iov, 2);
        break;
    }
    case K_REOPEN:
    case K_CLOSE:
    case K_POLL:  /* never has a client (job_complete_locked) */
    case K_PREAD: /* answered by pread_done_locked() */
        break;
    }
}

/* A job has its result (j->err / j->r). Caller holds g.lock. */
static void pread_done_locked(struct job *j);

static void job_complete_locked(struct job *j)
{
    if (j->kind == K_POLL) {
        poll_done_locked(j);
        job_free_locked(j);
        return;
    }
    if (j->kind == K_PREAD) {
        pread_done_locked(j);
        job_free_locked(j);
        return;
    }
    if (j->mode == J_SYNC) {
        j->done = 1;
        (void)pthread_cond_signal(&j->cv);
        return; /* the waiting handler thread replies and frees */
    }
    if (!j->replied) {
        j->replied = 1;
        reply_deferred_locked(j);
    } else if (j->kind == K_OPEN && j->err == 0) {
        /* The client already got ETIMEDOUT or EINTR: close the late remote handle. */
        send_close_locked(j->p, j->r.handle, j->sent_gen);
    }
    job_free_locked(j);
}

/* ---------- positional reads and read-ahead (M9.2) ---------- */

static int job_wait_sync(struct job *j, rcvid_t rcvid);
static void job_release_sync(struct job *j);

/* A client read on a positional handle ended (answered or given up): the next one may start. */
static void rd_release_locked(struct pocb *o)
{
    o->rd_busy = 0;
    (void)pthread_cond_broadcast(&g.rd_cv);
}

/* Forget every kept chunk; results of requests in flight are dropped when they arrive. */
static void ra_clear_locked(struct pocb *o)
{
    for (int i = 0; i < RA_DEPTH; i++) {
        if (o->ra[i].data != NULL) {
            g.ra_bytes -= o->ra[i].len;
            free(o->ra[i].data);
            o->ra[i].data = NULL;
        }
    }
    o->ra_epoch++;
    o->ra_on = 0;
    o->ra_next = o->pos;
    o->ra_eof = UINT64_MAX;
}

static int ra_kept(const struct pocb *o)
{
    int n = 0;
    for (int i = 0; i < RA_DEPTH; i++) {
        n += (o->ra[i].data != NULL);
    }
    return n;
}

/* The kept chunk that holds byte `at`, or -1. Chunks wholly before `at` are dropped. */
static int ra_find_locked(struct pocb *o, uint64_t at)
{
    int hit = -1;
    for (int i = 0; i < RA_DEPTH; i++) {
        if (o->ra[i].data == NULL) {
            continue;
        }
        if (o->ra[i].off + o->ra[i].len <= at) {
            g.ra_bytes -= o->ra[i].len;
            free(o->ra[i].data);
            o->ra[i].data = NULL;
        } else if (o->ra[i].off <= at) {
            hit = i;
        }
    }
    return hit;
}

/* Keep `len` bytes of file data at `off` (takes `data`, or frees it when there is no room). */
static void ra_keep_locked(struct pocb *o, uint64_t off, uint8_t *data, uint32_t len)
{
    if (len == 0 || o->closed || off + len <= o->pos || g.ra_bytes + len > RA_TOTAL) {
        free(data);
        return;
    }
    for (int i = 0; i < RA_DEPTH; i++) {
        if (o->ra[i].data == NULL) {
            o->ra[i].off = off;
            o->ra[i].len = len;
            o->ra[i].data = data;
            g.ra_bytes += len;
            return;
        }
    }
    free(data);
}

/* Send a PREAD for the handle. ra != 0: read-ahead (no client). Returns the job, or NULL with *err set. */
static struct job *pread_send_locked(struct pocb *o, uint64_t off, uint32_t count, int ra, uint8_t prio, int *err)
{
    uint8_t pl[64];
    struct tp_io io = { o->handle, TP_IO_PREAD, 0, count, (int64_t)off, 0, NULL };
    int n = tp_enc_io(&io, pl, sizeof(pl));
    if (n < 0) {
        *err = EINVAL;
        return NULL;
    }
    struct job *j = job_new_locked(o->p, J_DEFERRED, K_PREAD, TP_IO, TP_IO_PREAD, o, pl, n, prio, err);
    if (j == NULL) {
        return NULL;
    }
    j->off = off;
    j->asked = count;
    j->epoch = o->ra_epoch;
    j->ra = ra;
    if (ra) {
        j->replied = 1; /* no client yet: the reaper treats it like a POLL */
        o->ra_jobs++;
        g.ra_bytes += RA_CHUNK;
    }
    return j;
}

/* Undo the read-ahead reservation of a job (answered, dropped, or taken over by a client). */
static void ra_unreserve_locked(struct job *j)
{
    if (j->ra) {
        j->ra = 0;
        j->ocb->ra_jobs--;
        g.ra_bytes -= RA_CHUNK;
    }
}

/* Ask for the next chunks ahead of the reader while the handle, the peer's window and the global budget
 * have room. Read-ahead never waits for the window: it would delay client requests. */
static void ra_top_up_locked(struct pocb *o)
{
    struct peer *p = o->p;
    if (!o->ra_on || o->closed || o->gen != p->gen || p->state != P_UP) {
        return;
    }
    if (o->ra_next < o->pos) {
        o->ra_next = o->pos;
    }
    while (o->ra_jobs + ra_kept(o) < RA_DEPTH && o->ra_next < o->ra_eof &&
           peer_inflight_locked(p) < (int)p->cfg->max_inflight / 2 && g.ra_bytes + RA_CHUNK <= RA_TOTAL) {
        int e = 0;
        struct job *j = pread_send_locked(o, o->ra_next, RA_CHUNK, 1, o->rd_prio, &e);
        if (j == NULL) {
            return;
        }
        e = job_dispatch_locked(j);
        if (e != 0 || j->waiting) {
            ra_unreserve_locked(j);
            job_free_locked(j);
            return;
        }
        o->ra_next += RA_CHUNK;
    }
}

/* A PREAD ended (j->err, j->r, j->data). Answers its client if it has one, keeps read-ahead data, and asks
 * for more. Caller holds g.lock; the caller frees the job. */
static void pread_done_locked(struct job *j)
{
    struct pocb *o = j->ocb;
    ra_unreserve_locked(j);
    int current = (j->epoch == o->ra_epoch && !o->closed);
    uint32_t n = (j->err == 0) ? j->r.data_len : 0u;
    if (j->err == 0 && current && n < j->asked && j->off + n < o->ra_eof) {
        o->ra_eof = j->off + n; /* a regular file gives a short read only at its end */
    } else if (j->err == 0 && current && n > 0 && j->off + n > o->ra_eof) {
        o->ra_eof = UINT64_MAX; /* the file has grown */
    }
    if (!j->replied && j->rcvid != 0) {
        j->replied = 1;
        if (j->err != 0) {
            (void)MsgError(j->rcvid, j->err);
        } else {
            size_t give = n < j->want ? n : j->want;
            (void)MsgReply(j->rcvid, (long)give, j->data, give);
            if (current) {
                o->pos = j->off + give;
                if (give == j->want && !g.no_readahead) {
                    o->ra_on = 1; /* the client's buffer was filled: it is reading through the file */
                }
                if (n > give) { /* a read-ahead chunk taken over by a smaller read: keep the rest */
                    uint8_t *rest = malloc(n - give);
                    if (rest != NULL) {
                        memcpy(rest, j->data + give, n - give);
                        ra_keep_locked(o, j->off + give, rest, (uint32_t)(n - give));
                    }
                }
            }
        }
        rd_release_locked(o);
    } else if (j->err == 0 && current) {
        ra_keep_locked(o, j->off, j->data, n); /* takes the buffer */
        j->data = NULL;
    }
    if (j->err != 0 && current) {
        o->ra_on = 0; /* the next client read asks directly and gets the error itself */
    }
    if (current) {
        ra_top_up_locked(o);
    }
}

/* io_read for a positional handle. */
static int read_positional(resmgr_context_t *ctp, struct pocb *o, size_t want)
{
    (void)pthread_mutex_lock(&g.lock);
    uint64_t until = ms_now() + o->p->cfg->timeout_ms;
    while (o->rd_busy && ms_now() < until) {
        struct timespec ts;
        abs_time(&ts, until - ms_now());
        (void)pthread_cond_timedwait(&g.rd_cv, &g.lock, &ts);
    }
    if (o->rd_busy) {
        o->p->timeouts++;
        (void)pthread_mutex_unlock(&g.lock);
        return ETIMEDOUT; /* another read on this handle is still held */
    }
    o->rd_prio = (uint8_t)ctp->info.priority;
    /* 1. Kept data at the position, gathered over adjacent chunks. A regular file gives a short read only
     * at its end, so kept data that ends before the request does (and before the end of the file) is not
     * used: the request goes to the exporter instead. */
    size_t need = want < TP_MAX_DATA ? want : TP_MAX_DATA;
    iov_t iov[RA_DEPTH];
    int niov = 0;
    size_t have = 0;
    uint64_t at = o->pos;
    while (have < need && niov < RA_DEPTH) {
        int i = ra_find_locked(o, at);
        if (i < 0) {
            break;
        }
        size_t part = (size_t)(o->ra[i].off + o->ra[i].len - at);
        if (part > need - have) {
            part = need - have;
        }
        SETIOV(&iov[niov], o->ra[i].data + (at - o->ra[i].off), part);
        niov++;
        have += part;
        at += part;
    }
    if (have > 0 && (have == need || at >= o->ra_eof)) {
        (void)MsgReplyv(ctp->rcvid, (long)have, iov, niov);
        o->pos += have;
        (void)ra_find_locked(o, o->pos); /* drops the chunks that are used up */
        ra_top_up_locked(o);
        (void)pthread_mutex_unlock(&g.lock);
        return _RESMGR_NOREPLY;
    }
    /* 2. A read-ahead request for the position is in flight: its reply goes to this client. */
    for (int k = 0; k < MAX_JOBS; k++) {
        struct job *j = &g.jobs[k];
        if (j->used && j->kind == K_PREAD && j->ra && j->ocb == o && j->off == o->pos && j->epoch == o->ra_epoch &&
            !j->done) {
            ra_unreserve_locked(j);
            j->rcvid = ctp->rcvid;
            j->want = want;
            j->replied = 0;
            o->rd_busy = 1;
            ra_top_up_locked(o);
            (void)pthread_mutex_unlock(&g.lock);
            return _RESMGR_NOREPLY;
        }
    }
    /* 3. Ask for it. */
    uint32_t ask = (uint32_t)(want < TP_MAX_DATA ? want : TP_MAX_DATA);
    int e = 0;
    struct job *j = pread_send_locked(o, o->pos, ask, 0, (uint8_t)ctp->info.priority, &e);
    if (j == NULL) {
        (void)pthread_mutex_unlock(&g.lock);
        return e;
    }
    j->want = want;
    j->rcvid = ctp->rcvid;
    e = job_dispatch_locked(j);
    if (e != 0) {
        job_free_locked(j);
        (void)pthread_mutex_unlock(&g.lock);
        return e;
    }
    o->rd_busy = 1;
    if (o->ra_next < o->pos + ask) {
        o->ra_next = o->pos + ask;
    }
    ra_top_up_locked(o);
    (void)pthread_mutex_unlock(&g.lock);
    return _RESMGR_NOREPLY;
}

/* lseek on a positional handle: SET and CUR are local; END asks the exporter for the size. Returns the
 * new position or -errno. */
static int64_t seek_positional(resmgr_context_t *ctp, struct pocb *o, int whence, int64_t off)
{
    int64_t base;
    if (whence == SEEK_END) {
        struct tp_io io = { o->handle, TP_IO_LSEEK, 2, 0, off, 0, NULL };
        uint8_t pl[64];
        int n = tp_enc_io(&io, pl, sizeof(pl));
        int e = 0;
        struct job *j = job_new(o->p, J_SYNC, K_LSEEK, TP_IO, TP_IO_LSEEK, o, pl, n, (uint8_t)ctp->info.priority, &e);
        if (j == NULL) {
            return -e;
        }
        e = job_wait_sync(j, ctp->rcvid);
        if (e != 0) {
            return -e;
        }
        e = j->err;
        base = j->r.offset;
        job_release_sync(j);
        if (e != 0) {
            return -e;
        }
        off = 0;
    } else {
        (void)pthread_mutex_lock(&g.lock);
        base = (whence == SEEK_SET) ? 0 : (int64_t)o->pos;
        (void)pthread_mutex_unlock(&g.lock);
    }
    if ((off > 0 && base > INT64_MAX - off) || base + off < 0) {
        return -EINVAL;
    }
    (void)pthread_mutex_lock(&g.lock);
    o->pos = (uint64_t)(base + off);
    ra_clear_locked(o);
    (void)pthread_mutex_unlock(&g.lock);
    return base + off;
}

/* ---------- link callbacks (link thread) ---------- */

static void on_frame(void *arg, const struct tp_hdr *h, const uint8_t *pl)
{
    struct peer *p = arg;
    (void)pthread_mutex_lock(&g.lock);
    if (h->type == TP_REPLY && h->id == p->hello_id && !p->hello_done) {
        struct tp_reply r;
        if (tp_dec_reply(TP_HELLO, 0, pl, h->len, &r) == TP_OK && r.status == (int32_t)TP_VERSION) {
            size_t n = r.data_len < sizeof(p->remote_name) - 1 ? r.data_len : sizeof(p->remote_name) - 1;
            memcpy(p->remote_name, r.data, n);
            p->remote_name[n] = '\0';
            p->hello_done = 1;
        } else {
            p->hello_done = -1;
        }
        (void)pthread_cond_broadcast(&p->cv);
        (void)pthread_mutex_unlock(&g.lock);
        return;
    }
    if (h->type == TP_ERROR) {
        struct tp_msg m;
        m.h = *h;
        if (tp_dec_payload(&m, pl, h->len) == TP_OK) {
            (void)snprintf(p->last_err, sizeof(p->last_err), "peer error: %.*s", (int)m.u.error.text_len, m.u.error.text);
            tlog(LOG_WARN, "%s: %s", p->mount, p->last_err);
        }
        p->hello_done = (p->hello_done == 0) ? -1 : p->hello_done;
        (void)pthread_cond_broadcast(&p->cv);
        (void)pthread_mutex_unlock(&g.lock);
        return;
    }
    if (h->type != TP_REPLY) {
        (void)pthread_mutex_unlock(&g.lock);
        tlink_close(p->link, EPROTO, "unexpected message from the exporter");
        return;
    }
    struct job *j = NULL;
    for (int i = 0; i < MAX_JOBS; i++) {
        if (g.jobs[i].used && g.jobs[i].id == h->id && g.jobs[i].sent) {
            j = &g.jobs[i];
            break;
        }
    }
    if (j == NULL || j->done) {
        (void)pthread_mutex_unlock(&g.lock); /* cancelled, timed out or a CLOSE reply nobody waits for */
        return;
    }
    struct tp_reply r;
    uint8_t rtype = (j->kind == K_REOPEN) ? TP_OPEN : j->type;
    if (tp_dec_reply(rtype, j->op, pl, h->len, &r) != TP_OK) {
        (void)pthread_mutex_unlock(&g.lock);
        tlink_close(p->link, EPROTO, "malformed reply from the exporter");
        return;
    }
    j->r = r;
    j->r.data = NULL;
    if (r.status < 0) {
        j->err = tp_errno_from_wire(-r.status);
        p->errors_remote++;
    } else if (r.data_len > 0) {
        j->data = malloc(r.data_len);
        if (j->data == NULL) {
            j->err = ENOMEM;
        } else {
            memcpy(j->data, r.data, r.data_len);
            j->r.data = j->data;
        }
    }
    job_complete_locked(j);
    pump_window_locked(p);
    (void)pthread_mutex_unlock(&g.lock);
}

static void on_down(void *arg, int err, const char *why)
{
    struct peer *p = arg;
    (void)pthread_mutex_lock(&g.lock);
    if (p->state == P_UP) {
        p->link_losses++;
    }
    p->state = P_DOWN;
    p->state_since_ms = ms_now();
    p->last_down_ms = p->state_since_ms;
    p->old_link = p->link;
    p->link = NULL;
    uint32_t dead = p->gen;
    p->gen++;
    (void)snprintf(p->last_err, sizeof(p->last_err), "link down: %s", why);
    /* Requests sent on the dead link fail now: opens with EHOSTDOWN, the rest with ENOTCONN. */
    for (int i = 0; i < MAX_JOBS; i++) {
        struct job *j = &g.jobs[i];
        if (j->used && j->p == p && j->sent && j->sent_gen == dead && !j->done) {
            j->err = (j->kind == K_OPEN || j->kind == K_REOPEN) ? EHOSTDOWN : ENOTCONN;
            job_complete_locked(j);
        }
    }
    p->hello_done = 0;
    p->backoff_ms = 0; /* reconnect at once (M0 lesson 6) */
    p->next_try_ms = 0;
    (void)pthread_cond_signal(&p->cv);
    (void)pthread_mutex_unlock(&g.lock);
    tlog(LOG_WARN, "%s: link down (%s, %s); reconnecting", p->mount, why, strerror(err));
}

/* ---------- connector (one thread per peer) ---------- */

static int tcp_connect(const struct peer *p, uint32_t timeout_ms, char *err, size_t cap)
{
    char port[8];
    (void)snprintf(port, sizeof(port), "%u", p->cfg->port);
    struct addrinfo hints, *ai = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(p->cfg->host, port, &hints, &ai) != 0 || ai == NULL) {
        (void)snprintf(err, cap, "cannot resolve %s", p->cfg->host);
        return -1;
    }
    int fd = socket(ai->ai_family, ai->ai_socktype, 0);
    if (fd < 0) {
        (void)snprintf(err, cap, "socket: %s", strerror(errno));
        freeaddrinfo(ai);
        return -1;
    }
    int fl = fcntl(fd, F_GETFL);
    (void)fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    int r = connect(fd, ai->ai_addr, ai->ai_addrlen);
    freeaddrinfo(ai);
    if (r != 0 && errno == EINPROGRESS) {
        struct pollfd pf = { fd, POLLOUT, 0 };
        r = poll(&pf, 1, (int)timeout_ms);
        if (r == 1) {
            int soerr = 0;
            socklen_t sl = sizeof(soerr);
            (void)getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &sl);
            errno = soerr;
            r = (soerr == 0) ? 0 : -1;
        } else {
            errno = ETIMEDOUT;
            r = -1;
        }
    }
    if (r != 0) {
        (void)snprintf(err, cap, "connect to %s:%u: %s", p->cfg->host, p->cfg->port, strerror(errno));
        (void)close(fd);
        return -1;
    }
    int one = 1;
    (void)setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    return fd;
}

/* Fail the jobs that wait for this peer's link. Caller holds g.lock. */
static void fail_waiting_locked(struct peer *p, int err, int only_expired)
{
    uint64_t now = ms_now();
    for (int i = 0; i < MAX_JOBS; i++) {
        struct job *j = &g.jobs[i];
        if (j->used && j->p == p && j->waiting && !j->done && (!only_expired || now >= j->deadline_ms)) {
            j->waiting = 0;
            j->err = err;
            job_complete_locked(j);
        }
    }
}

static int connect_once(struct peer *p)
{
    char err[256];
    uint64_t t0 = ms_now();
    /* A SYN lost during an outage would hold a fixed 1 s attempt (and the first request after the link
     * returns) for too long: an attempt gets a quarter of the peer's deadline, 250..1000 ms (M5.1). */
    uint32_t cto = p->cfg->timeout_ms / 4u;
    cto = cto < 250u ? 250u : (cto > 1000u ? 1000u : cto);
    int fd = tcp_connect(p, cto, err, sizeof(err));
    SSL *ssl = NULL;
    uint8_t fp[32];
    if (fd >= 0) {
        ssl = tls_handshake(g.ctx, fd, 0, 2000, fp, err, sizeof(err));
        if (ssl == NULL) {
            (void)close(fd);
            fd = -1;
        } else if (memcmp(fp, p->cfg->fingerprint, 32) != 0) {
            (void)snprintf(err, sizeof(err), "server certificate is not the pinned one");
            SSL_free(ssl);
            (void)close(fd);
            fd = -1;
        }
    }
    if (fd < 0) {
        (void)pthread_mutex_lock(&g.lock);
        p->connect_failures++;
        (void)snprintf(p->last_err, sizeof(p->last_err), "%s", err);
        (void)pthread_mutex_unlock(&g.lock);
        return -1;
    }
    struct tlink_cfg cfg = { g.pol->heartbeat_ms, g.pol->heartbeat_misses, TP_MAX_PAYLOAD, 8u << 20, 0 };
    struct tlink_cb cb = { on_frame, on_down, p };
    (void)pthread_mutex_lock(&g.lock);
    p->hello_done = 0;
    p->hello_id = atomic_fetch_add(&g.next_id, 1u);
    struct tlink *l = tlink_start(ssl, fd, &cfg, &cb, err, sizeof(err));
    if (l == NULL) {
        SSL_free(ssl);
        (void)close(fd);
        p->connect_failures++;
        (void)snprintf(p->last_err, sizeof(p->last_err), "%s", err);
        (void)pthread_mutex_unlock(&g.lock);
        return -1;
    }
    p->link = l;
    /* A link counts as up only after the authenticated HELLO reply (M0 lesson 7). */
    uint8_t hp[80];
    struct tp_hello hm = { TP_VERSION, TP_VERSION, (uint16_t)strlen(g.pol->node), g.pol->node };
    int n = tp_enc_hello(&hm, hp, sizeof(hp));
    struct tp_hdr hh = { TP_VERSION, TP_HELLO, 0, 0, p->hello_id, 2000, (uint32_t)(n > 0 ? n : 0) };
    int sr = (n > 0) ? tlink_send(l, &hh, hp) : -EINVAL;
    uint64_t until = ms_now() + 2000;
    while (sr == 0 && p->hello_done == 0 && p->link == l && ms_now() < until) {
        struct timespec ts;
        abs_time(&ts, 20);
        (void)pthread_cond_timedwait(&p->cv, &g.lock, &ts);
    }
    if (p->link != l || p->hello_done != 1) {
        p->connect_failures++;
        if (p->hello_done == 0) {
            (void)snprintf(p->last_err, sizeof(p->last_err), "no HELLO reply (is this node a peer in the exporter's policy?)");
        }
        int still = (p->link == l);
        (void)pthread_mutex_unlock(&g.lock);
        if (still) {
            tlink_close(l, ECONNREFUSED, "HELLO failed");
        }
        return -1;
    }
    p->state = P_UP;
    p->state_since_ms = ms_now();
    p->last_up_ms = p->state_since_ms;
    p->connects++;
    p->backoff_ms = 0;
    p->last_err[0] = '\0';
    uint64_t took = ms_now() - t0;
    /* Send everything that waited for the link. */
    for (int i = 0; i < MAX_JOBS; i++) {
        struct job *j = &g.jobs[i];
        if (j->used && j->p == p && j->waiting && !j->done) {
            j->waiting = 0;
            int e = job_dispatch_locked(j);
            if (e != 0) {
                j->err = e;
                job_complete_locked(j);
            }
        }
    }
    (void)pthread_mutex_unlock(&g.lock);
    tlog(LOG_INFO, "%s: link up to %s (%s:%u, TLS 1.3, generation %u) in %llu ms", p->mount, p->remote_name,
         p->cfg->host, p->cfg->port, p->gen, (unsigned long long)took);
    return 0;
}

static void *connector_main(void *arg)
{
    struct peer *p = arg;
    (void)pthread_mutex_lock(&g.lock);
    for (;;) {
        if (p->old_link != NULL) {
            struct tlink *old = p->old_link;
            p->old_link = NULL;
            (void)pthread_mutex_unlock(&g.lock);
            tlink_free(old); /* joins the dead link's thread; never done inside a callback */
            (void)pthread_mutex_lock(&g.lock);
            continue;
        }
        uint64_t now = ms_now();
        if (p->state == P_DOWN && now >= p->next_try_ms) {
            p->state = P_CONNECTING;
            p->want_connect = 0;
            p->last_try_ms = now;
            (void)pthread_mutex_unlock(&g.lock);
            int ok = connect_once(p);
            (void)pthread_mutex_lock(&g.lock);
            if (ok != 0) {
                if (p->state == P_CONNECTING) {
                    p->state = P_DOWN;
                    p->state_since_ms = ms_now();
                }
                /* Requests waiting for this link fail now: the peer is unreachable. */
                fail_waiting_locked(p, EHOSTDOWN, 0);
                p->backoff_ms = (p->backoff_ms == 0) ? 100 : (p->backoff_ms * 2 > 2000 ? 2000 : p->backoff_ms * 2);
                p->next_try_ms = ms_now() + p->backoff_ms;
                tlog(LOG_DEBUG, "%s: connect failed (%s), next try in %llu ms", p->mount, p->last_err,
                     (unsigned long long)p->backoff_ms);
            }
            continue;
        }
        struct timespec ts;
        uint64_t wait = (p->state == P_DOWN && p->next_try_ms > now) ? p->next_try_ms - now : 500;
        abs_time(&ts, wait);
        (void)pthread_cond_timedwait(&p->cv, &g.lock, &ts);
    }
    return NULL;
}

/* ---------- deadlines ---------- */

static void *reaper_main(void *arg)
{
    (void)arg;
    for (;;) {
        struct timespec ts = { 0, 10 * 1000000L };
        (void)nanosleep(&ts, NULL);
        uint64_t now = ms_now();
        (void)pthread_mutex_lock(&g.lock);
        for (int i = 0; i < MAX_JOBS; i++) {
            struct job *j = &g.jobs[i];
            if (!j->used || j->done || now < j->deadline_ms) {
                continue;
            }
            if (j->mode == J_SYNC) {
                (void)pthread_cond_signal(&j->cv);
                continue;
            }
            if (j->kind == K_POLL || (j->kind == K_PREAD && j->ra)) {
                send_cancel_locked(j); /* the exporter's "nothing yet" did not arrive in time */
                j->err = ETIMEDOUT;
                job_complete_locked(j);
                continue;
            }
            if (j->rcvid == 0 || j->replied) {
                continue;
            }
            j->replied = 1;
            j->p->timeouts++;
            (void)MsgError(j->rcvid, ETIMEDOUT);
            if (j->kind == K_PREAD) {
                rd_release_locked(j->ocb);
            }
            send_cancel_locked(j);
            j->waiting = 0;
            if (!j->sent) {
                job_free_locked(j); /* never sent: nothing will answer it */
            }
            /* sent: keep the slot until the reply (late open handles get closed) or the link drops */
        }
        /* Armed handles: wake clients of handles whose link is gone, keep a POLL running for the others. */
        for (struct pocb *o = g.armed, *next; o != NULL; o = next) {
            next = o->armed_next;
            if (o->gen != o->p->gen) {
                notify_met_locked(o, TP_POLL_ERR); /* their next call reports ENOTCONN (or reopens) */
            } else {
                poll_issue_locked(o, now);
            }
        }
        /* Drop sent-and-answered jobs whose reply never came, well after the deadline. */
        for (int i = 0; i < MAX_JOBS; i++) {
            struct job *j = &g.jobs[i];
            if (j->used && j->mode == J_DEFERRED && j->replied && now > j->deadline_ms + 30000u) {
                job_free_locked(j);
            }
        }
        (void)pthread_mutex_unlock(&g.lock);
    }
    return NULL;
}

/* Run a sync job in the handler thread. Returns 0 with the result in j, or an errno; the job is freed
 * by job_release_sync() on success, or handed over (deferred, already answered) on timeout/unblock. */
static int job_wait_sync(struct job *j, rcvid_t rcvid)
{
    (void)pthread_mutex_lock(&g.lock);
    j->rcvid = rcvid;
    int e = job_dispatch_locked(j);
    if (e != 0) {
        job_free_locked(j);
        (void)pthread_mutex_unlock(&g.lock);
        return e;
    }
    while (!j->done && j->err == 0 && ms_now() < j->deadline_ms) {
        struct timespec ts;
        abs_time(&ts, j->deadline_ms - ms_now());
        (void)pthread_cond_timedwait(&j->cv, &g.lock, &ts);
    }
    if (!j->done) {
        e = (j->err != 0) ? j->err : ETIMEDOUT;
        if (e == ETIMEDOUT) {
            j->p->timeouts++;
        }
        send_cancel_locked(j);
        if (j->sent) {
            j->mode = J_DEFERRED; /* the reply, if it comes, is dropped (late handles closed) */
            j->replied = 1;
            j->err = 0;
            j->waiting = 0;
            j->rcvid = 0;
        } else {
            job_free_locked(j);
        }
    }
    (void)pthread_mutex_unlock(&g.lock);
    return e;
}

static void job_release_sync(struct job *j)
{
    (void)pthread_mutex_lock(&g.lock);
    job_free_locked(j);
    (void)pthread_mutex_unlock(&g.lock);
}

/* ---------- unblock ---------- */

static int handle_unblock(resmgr_context_t *ctp)
{
    struct _msg_info info;
    (void)pthread_mutex_lock(&g.lock);
    for (int i = 0; i < MAX_JOBS; i++) {
        struct job *j = &g.jobs[i];
        if (!j->used || j->rcvid != ctp->rcvid || j->replied || j->done) {
            continue;
        }
        /* Documented race check: is the unblock request still pending for this rcvid? */
        if (MsgInfo(ctp->rcvid, &info) == -1 || (info.flags & _NTO_MI_UNBLOCK_REQ) == 0) {
            break;
        }
        j->p->unblocks++;
        if (j->mode == J_DEFERRED) {
            j->replied = 1;
            (void)MsgError(ctp->rcvid, EINTR);
            if (j->kind == K_PREAD) {
                rd_release_locked(j->ocb);
            }
            send_cancel_locked(j);
            j->waiting = 0;
            if (!j->sent) {
                job_free_locked(j);
            }
        } else {
            j->err = EINTR;
            (void)pthread_cond_signal(&j->cv);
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

/* ---------- .status ---------- */

static int status_text(struct peer *p, char *buf, size_t cap)
{
    struct tlink_stats st;
    memset(&st, 0, sizeof(st));
    (void)pthread_mutex_lock(&g.lock);
    if (p->link != NULL && p->state == P_UP) {
        tlink_get_stats(p->link, &st);
    }
    int inflight = 0, waiting_now = 0;
    for (int i = 0; i < MAX_JOBS; i++) {
        inflight += (g.jobs[i].used && g.jobs[i].p == p);
        waiting_now += (g.jobs[i].used && g.jobs[i].p == p && g.jobs[i].waiting && !g.jobs[i].done);
    }
    int sent_now = peer_inflight_locked(p);
    uint64_t now = ms_now();
    /* Last outage: from the down verdict to the next link up (or until now while it lasts). */
    uint64_t outage = 0;
    int outage_open = 0;
    if (p->last_down_ms != 0) {
        outage_open = (p->last_up_ms < p->last_down_ms);
        outage = (outage_open ? now : p->last_up_ms) - p->last_down_ms;
    }
    int n = snprintf(buf, cap,
                     "peer: %s\n"
                     "address: %s:%u\n"
                     "state: %s\n"
                     "state_for_ms: %llu\n"
                     "remote_node: %s\n"
                     "generation: %u\n"
                     "rtt_us: last=%u min=%u avg=%llu max=%u\n"
                     "heartbeat: interval_ms=%u misses=%u pings=%llu pongs=%llu last_rx_ms_ago=%llu\n"
                     "connects: %ld\nconnect_failures: %ld\nlink_losses: %ld\n"
                     "reconnect: backoff_ms=%llu next_try_in_ms=%llu\n"
                     "last_outage_ms: %llu%s\n"
                     "requests: %ld\ntimeouts: %ld\nunblocks: %ld\nremote_errors: %ld\nstale_handles: %ld\nreopens: %ld\n"
                     "in_flight: %d\nopen_handles: %ld\n"
                     "window: max_inflight=%u sent=%d waiting=%d waited_total=%ld\n"
                     "last_error: %s\n",
                     p->cfg->name, p->cfg->host, p->cfg->port, state_name(p->state),
                     (unsigned long long)(now - p->state_since_ms), p->remote_name[0] != '\0' ? p->remote_name : "-",
                     p->gen, st.rtt_last_us, st.rtt_min_us,
                     (unsigned long long)(st.pongs_in > 0 ? st.rtt_sum_us / st.pongs_in : 0), st.rtt_max_us,
                     g.pol->heartbeat_ms, g.pol->heartbeat_misses, (unsigned long long)st.pings_sent,
                     (unsigned long long)st.pongs_in, (unsigned long long)st.last_rx_age_ms, p->connects,
                     p->connect_failures, p->link_losses, (unsigned long long)p->backoff_ms,
                     (unsigned long long)(p->state == P_DOWN && p->next_try_ms > now ? p->next_try_ms - now : 0),
                     (unsigned long long)outage, outage_open ? " (ongoing)" : "", p->requests, p->timeouts, p->unblocks, p->errors_remote,
                     p->stale, p->reopens, inflight, g.live_ocbs, p->cfg->max_inflight, sent_now, waiting_now,
                     p->window_waits, p->last_err[0] != '\0' ? p->last_err : "-");
    (void)pthread_mutex_unlock(&g.lock);
    return (n < 0) ? 0 : ((size_t)n >= cap ? (int)cap - 1 : n);
}

/* ---------- connect handlers ---------- */

static int build_path(const char *rel, char *out, size_t cap)
{
    int n = snprintf(out, cap, "/%s", rel);
    if (n < 0 || (size_t)n >= cap) {
        return ENAMETOOLONG;
    }
    size_t len = (size_t)n;
    while (len > 1 && out[len - 1] == '/') {
        out[--len] = '\0';
    }
    return tp_path_ok(out, len) ? 0 : EINVAL;
}

static uint32_t wire_oflag(uint32_t ioflag)
{
    uint32_t acc = ioflag & (_IO_FLAG_RD | _IO_FLAG_WR);
    int oflag;
    uint32_t extra = 0;
    switch (acc) {
    case _IO_FLAG_RD: oflag = O_RDONLY; break;
    case _IO_FLAG_WR: oflag = O_WRONLY; break;
    case _IO_FLAG_RD | _IO_FLAG_WR: oflag = O_RDWR; break;
    default: oflag = O_RDONLY; extra = TP_O_PATHONLY; break;
    }
    oflag |= (int)(ioflag & (O_APPEND | O_NONBLOCK | O_CREAT | O_TRUNC | O_EXCL | O_NOCTTY | O_DSYNC | O_SYNC));
    return tp_oflag_to_wire(oflag) | extra;
}

static int open_status(resmgr_context_t *ctp, struct peer *p, uint32_t ioflag)
{
    if ((ioflag & _IO_FLAG_WR) != 0) {
        return EACCES;
    }
    struct pocb *o = ocb_new(p, ioflag);
    char *buf = malloc(STATUS_MAX);
    if (o == NULL || buf == NULL) {
        free(o);
        free(buf);
        return ENOMEM;
    }
    o->status = buf;
    o->status_len = (size_t)status_text(p, buf, STATUS_MAX);
    if (resmgr_open_bind(ctp, o, &g.io_funcs) == -1) {
        int e = errno;
        free(buf);
        free(o);
        return e;
    }
    (void)pthread_mutex_lock(&g.lock);
    g.live_ocbs++;
    (void)pthread_mutex_unlock(&g.lock);
    return EOK;
}

static struct pocb *bind_new_ocb(resmgr_context_t *ctp, struct peer *p, struct job *j, int *err)
{
    struct pocb *o = ocb_new(p, j->ioflag);
    if (o == NULL) {
        *err = ENOMEM;
        return NULL;
    }
    o->handle = j->r.handle;
    o->gen = j->sent_gen;
    ocb_from_open(o, j);
    if (resmgr_open_bind(ctp, o, &g.io_funcs) == -1) {
        *err = errno;
        free(o);
        return NULL;
    }
    (void)pthread_mutex_lock(&g.lock);
    g.live_ocbs++;
    (void)pthread_mutex_unlock(&g.lock);
    return o;
}

static int connect_open(resmgr_context_t *ctp, io_open_t *msg, iofunc_attr_t *handle, void *extra)
{
    (void)extra;
    struct peer *p = (struct peer *)(void *)handle;
    uint16_t st = msg->connect.subtype;
    if (st != _IO_CONNECT_OPEN && st != _IO_CONNECT_COMBINE && st != _IO_CONNECT_COMBINE_CLOSE) {
        tlog(LOG_INFO, "%s: connect subtype %u on '%s' is not supported over Tether: ENOSYS", p->mount, st,
             msg->connect.path);
        return ENOSYS;
    }
    if (msg->connect.extra_type != _IO_CONNECT_EXTRA_NONE) {
        return ENOSYS;
    }
    char path[TP_MAX_PATH + 1];
    int e = build_path(msg->connect.path, path, sizeof(path));
    if (e != 0) {
        return e;
    }
    uint32_t ioflag = msg->connect.ioflag;
    if (strcmp(path, "/.status") == 0) {
        return open_status(ctp, p, ioflag);
    }
    uint8_t pl[TP_MAX_PATH + 16];
    uint32_t oflag = wire_oflag(ioflag);
    struct tp_open om = { oflag, msg->connect.mode & 07777u, (uint16_t)strlen(path), path };
    int n = tp_enc_open(&om, pl, sizeof(pl));
    if (n < 0) {
        return EINVAL;
    }
    enum jmode mode = (st == _IO_CONNECT_OPEN) ? J_DEFERRED : J_SYNC;
    struct job *j = job_new(p, mode, K_OPEN, TP_OPEN, 0, NULL, pl, n, (uint8_t)ctp->info.priority, &e);
    if (j == NULL) {
        return e;
    }
    if ((ioflag & O_NONBLOCK) != 0) {
        j->h.flags |= TP_F_NONBLOCK;
    }
    j->ioflag = ioflag;
    j->oflag = oflag;
    (void)snprintf(j->path, sizeof(j->path), "%s", path);
    j->ctp_id = ctp->id;
    j->info = ctp->info;
    if (mode == J_DEFERRED) {
        (void)pthread_mutex_lock(&g.lock);
        j->rcvid = ctp->rcvid;
        e = job_dispatch_locked(j);
        if (e != 0) {
            job_free_locked(j);
            (void)pthread_mutex_unlock(&g.lock);
            return e;
        }
        (void)pthread_mutex_unlock(&g.lock);
        return _RESMGR_NOREPLY;
    }
    /* Combined message: the library processes the io part after we return, so bind here. */
    e = job_wait_sync(j, ctp->rcvid);
    if (e != 0) {
        return e;
    }
    if (j->err != 0) {
        e = j->err;
        job_release_sync(j);
        return e;
    }
    struct pocb *o = bind_new_ocb(ctp, p, j, &e);
    if (o == NULL) {
        (void)pthread_mutex_lock(&g.lock);
        send_close_locked(p, j->r.handle, j->sent_gen);
        (void)pthread_mutex_unlock(&g.lock);
    }
    job_release_sync(j);
    return (o == NULL) ? e : EOK;
}

/* stat(path) and friends arrive without an OCB (QNX 8.0 combo callout). */
static int connect_combo(resmgr_context_t *ctp, io_open_t *msg1, iofunc_attr_t *handle, _resmgr_combomsgs_t *msg2)
{
    struct peer *p = (struct peer *)(void *)handle;
    if (msg2 == NULL) {
        return EOK; /* path resolution only */
    }
    if (msg2->type != _IO_STAT) {
        return ENOSYS;
    }
    char path[TP_MAX_PATH + 1];
    int e = build_path(msg1->connect.path, path, sizeof(path));
    if (e != 0) {
        return e;
    }
    if (strcmp(path, "/.status") == 0 || strcmp(path, "/") == 0) {
        struct stat st;
        memset(&st, 0, sizeof(st));
        st.st_mode = (strcmp(path, "/") == 0) ? (S_IFDIR | 0555) : (S_IFREG | 0444);
        st.st_nlink = 1;
        st.st_mtime = st.st_atime = st.st_ctime = time(NULL);
        (void)MsgReply(ctp->rcvid, _STAT_FORM_T64_2008, &st, sizeof(st));
        return _RESMGR_NOREPLY;
    }
    uint8_t pl[TP_MAX_PATH + 32];
    struct tp_io io = { 0, TP_IO_STATPATH, 0, 0, 0, (uint32_t)strlen(path), (const uint8_t *)path };
    int n = tp_enc_io(&io, pl, sizeof(pl));
    struct job *j = job_new(p, J_DEFERRED, K_STAT, TP_IO, TP_IO_STATPATH, NULL, pl, n, (uint8_t)ctp->info.priority, &e);
    if (j == NULL) {
        return e;
    }
    (void)pthread_mutex_lock(&g.lock);
    j->rcvid = ctp->rcvid;
    e = job_dispatch_locked(j);
    if (e != 0) {
        job_free_locked(j);
    }
    (void)pthread_mutex_unlock(&g.lock);
    return (e != 0) ? e : _RESMGR_NOREPLY;
}

/* ---------- io handlers ---------- */

static int is_combined(uint16_t combine_len)
{
    return (combine_len & _IO_COMBINE_FLAG) != 0;
}

/* Check that a handle still names a file on the current link; reopen stateless handles once. */
static int ocb_valid(resmgr_context_t *ctp, struct pocb *o)
{
    (void)pthread_mutex_lock(&g.lock);
    int ok = (o->gen == o->p->gen && o->p->state == P_UP);
    int stale = (o->gen != o->p->gen);
    if (!ok && stale && !o->stateless) {
        o->p->stale++;
    }
    (void)pthread_mutex_unlock(&g.lock);
    if (ok) {
        return 0;
    }
    if (!stale) {
        return ENOTCONN; /* same generation but the link is down: it will be a new generation */
    }
    if (!o->stateless) {
        return ENOTCONN;
    }
    /* reopen: stateless export -> open the same path again on the new link (synchronously). */
    uint8_t pl[TP_MAX_PATH + 16];
    struct tp_open om = { o->oflag, 0, (uint16_t)strlen(o->path), o->path };
    int n = tp_enc_open(&om, pl, sizeof(pl));
    int e;
    struct job *j = job_new(o->p, J_SYNC, K_REOPEN, TP_OPEN, 0, NULL, pl, n, (uint8_t)ctp->info.priority, &e);
    if (j == NULL) {
        return e;
    }
    e = job_wait_sync(j, ctp->rcvid);
    if (e != 0) {
        return (e == EHOSTDOWN) ? ENOTCONN : e;
    }
    e = j->err;
    if (e == 0) {
        (void)pthread_mutex_lock(&g.lock);
        o->handle = j->r.handle;
        o->gen = j->sent_gen;
        o->p->reopens++;
        ra_clear_locked(o); /* the file may have changed while the link was down */
        (void)pthread_mutex_unlock(&g.lock);
        tlog(LOG_INFO, "%s: reopened %s after reconnect (stateless export)", o->p->mount, o->path);
    }
    job_release_sync(j);
    return (e == EHOSTDOWN) ? ENOTCONN : e;
}

/* A read, write or devctl may change readiness: forget what was seen; an armed client polls again. */
static void forget_ready(struct pocb *o)
{
    (void)pthread_mutex_lock(&g.lock);
    o->ready = 0;
    (void)pthread_mutex_unlock(&g.lock);
}

static int submit_io(resmgr_context_t *ctp, struct pocb *o, enum jkind kind, uint8_t op, const struct tp_io *io,
                     size_t want, struct job **sync_out)
{
    int e = ocb_valid(ctp, o);
    if (e != 0) {
        return e;
    }
    if (kind == K_READ || kind == K_WRITE) {
        forget_ready(o);
    }
    struct tp_io m = *io;
    m.handle = o->handle;
    size_t cap = TP_HDR_LEN + 40 + m.data_len;
    uint8_t *pl = malloc(cap);
    if (pl == NULL) {
        return ENOMEM;
    }
    int n = tp_enc_io(&m, pl, cap);
    struct job *j = job_new(o->p, sync_out != NULL ? J_SYNC : J_DEFERRED, kind, TP_IO, op, o, pl, n,
                            (uint8_t)ctp->info.priority, &e);
    free(pl);
    if (j == NULL) {
        return e;
    }
    j->want = want;
    if (sync_out != NULL) {
        e = job_wait_sync(j, ctp->rcvid);
        if (e == 0) {
            *sync_out = j;
        }
        return e;
    }
    (void)pthread_mutex_lock(&g.lock);
    j->rcvid = ctp->rcvid;
    e = job_dispatch_locked(j);
    if (e != 0) {
        job_free_locked(j);
    }
    (void)pthread_mutex_unlock(&g.lock);
    return (e != 0) ? e : _RESMGR_NOREPLY;
}

static int io_read(resmgr_context_t *ctp, io_read_t *msg, struct pocb *o)
{
    uint32_t xt = msg->i.xtype & _IO_XTYPE_MASK;
    if (xt != _IO_XTYPE_NONE && xt != _IO_XTYPE_READDIR) {
        return ENOSYS;
    }
    if (is_combined(msg->i.combine_len)) {
        return ENOSYS;
    }
    size_t want = msg->i.nbytes;
    if (ctp->info.dstmsglen >= 0 && want > (size_t)ctp->info.dstmsglen) {
        want = (size_t)ctp->info.dstmsglen;
    }
    if (o->status != NULL) {
        if (xt == _IO_XTYPE_READDIR) {
            return ENOTDIR;
        }
        size_t off = (size_t)o->hdr.offset;
        size_t n = (off < o->status_len) ? o->status_len - off : 0;
        if (n > want) {
            n = want;
        }
        o->hdr.offset += (off_t)n;
        (void)MsgReply(ctp->rcvid, (long)n, o->status + off, n);
        return _RESMGR_NOREPLY;
    }
    if (want == 0) {
        (void)MsgReply(ctp->rcvid, 0, NULL, 0);
        return _RESMGR_NOREPLY;
    }
    if (o->positional && xt == _IO_XTYPE_NONE) {
        int e = ocb_valid(ctp, o);
        if (e != 0) {
            return e;
        }
        forget_ready(o);
        return read_positional(ctp, o, want);
    }
    int dir = (xt == _IO_XTYPE_READDIR);
    size_t ask = dir ? want / 3 : want; /* wire entries grow when repacked as struct dirent */
    if (ask > TP_MAX_DATA) {
        ask = TP_MAX_DATA;
    }
    if (ask == 0) {
        return EOVERFLOW;
    }
    struct tp_io io = { 0, dir ? TP_IO_READDIR : TP_IO_READ, 0, (uint32_t)ask, 0, 0, NULL };
    return submit_io(ctp, o, dir ? K_READDIR : K_READ, io.op, &io, want, NULL);
}

static int io_write(resmgr_context_t *ctp, io_write_t *msg, struct pocb *o)
{
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE || is_combined(msg->i.combine_len)) {
        return ENOSYS;
    }
    if (o->status != NULL) {
        return EBADF;
    }
    /* The real length is what the client sent, never what the header claims. */
    ssize_t avail = ctp->info.srcmsglen - (ssize_t)ctp->offset - (ssize_t)sizeof(msg->i);
    if (avail < 0) {
        return EBADMSG;
    }
    size_t n = msg->i.nbytes;
    if (n > (size_t)avail) {
        n = (size_t)avail;
    }
    if (n > TP_MAX_DATA) {
        n = TP_MAX_DATA; /* short write: the client library writes the rest */
    }
    uint8_t *buf = malloc(n > 0 ? n : 1);
    if (buf == NULL) {
        return ENOMEM;
    }
    ssize_t got = resmgr_msgget(ctp, buf, n, sizeof(msg->i));
    if (got < 0 || (size_t)got != n) {
        free(buf);
        return EFAULT;
    }
    struct tp_io io = { 0, TP_IO_WRITE, 0, 0, 0, (uint32_t)n, buf };
    int r = submit_io(ctp, o, K_WRITE, TP_IO_WRITE, &io, 0, NULL);
    free(buf);
    return r;
}

static int io_lseek(resmgr_context_t *ctp, io_lseek_t *msg, struct pocb *o)
{
    if (o->status != NULL) {
        off_t base = msg->i.whence == SEEK_SET ? 0 : msg->i.whence == SEEK_CUR ? o->hdr.offset : (off_t)o->status_len;
        off_t no = base + (off_t)msg->i.offset;
        if (no < 0 || msg->i.whence > SEEK_END) {
            return EINVAL;
        }
        o->hdr.offset = no;
        msg->o = (uint64_t)no;
        return _RESMGR_PTR(ctp, &msg->o, sizeof(msg->o));
    }
    if (msg->i.whence > SEEK_END) {
        return EINVAL;
    }
    if (o->positional) { /* the position is kept here (M9.2) */
        int e = ocb_valid(ctp, o);
        if (e != 0) {
            return e;
        }
        int64_t np = seek_positional(ctp, o, msg->i.whence, (int64_t)msg->i.offset);
        if (np < 0) {
            return (int)-np;
        }
        msg->o = (uint64_t)np;
        return _RESMGR_PTR(ctp, &msg->o, sizeof(msg->o));
    }
    struct tp_io io = { 0, TP_IO_LSEEK, (uint8_t)msg->i.whence, 0, (int64_t)msg->i.offset, 0, NULL };
    if (!is_combined(msg->i.combine_len)) {
        return submit_io(ctp, o, K_LSEEK, TP_IO_LSEEK, &io, 0, NULL);
    }
    struct job *j = NULL;
    int e = submit_io(ctp, o, K_LSEEK, TP_IO_LSEEK, &io, 0, &j);
    if (e != 0) {
        return e;
    }
    e = j->err;
    msg->o = (uint64_t)j->r.offset;
    job_release_sync(j);
    return (e != 0) ? e : _RESMGR_PTR(ctp, &msg->o, sizeof(msg->o));
}

static int io_stat(resmgr_context_t *ctp, io_stat_t *msg, struct pocb *o)
{
    if (o->status != NULL) {
        struct stat st;
        memset(&st, 0, sizeof(st));
        st.st_mode = S_IFREG | 0444;
        st.st_nlink = 1;
        st.st_size = (off_t)o->status_len;
        st.st_mtime = st.st_atime = st.st_ctime = time(NULL);
        memcpy(&msg->o, &st, sizeof(st));
        _RESMGR_STATUS(ctp, _STAT_FORM_T64_2008);
        return _RESMGR_PTR(ctp, &msg->o, sizeof(st));
    }
    struct tp_io io = { 0, TP_IO_FSTAT, 0, 0, 0, 0, NULL };
    if (!is_combined(msg->i.combine_len)) {
        return submit_io(ctp, o, K_FSTAT, TP_IO_FSTAT, &io, 0, NULL);
    }
    struct job *j = NULL;
    int e = submit_io(ctp, o, K_FSTAT, TP_IO_FSTAT, &io, 0, &j);
    if (e != 0) {
        return e;
    }
    e = j->err;
    struct stat st;
    stat_from_wire(&j->r.st, &st);
    job_release_sync(j);
    if (e != 0) {
        return e;
    }
    memcpy(&msg->o, &st, sizeof(st));
    _RESMGR_STATUS(ctp, _STAT_FORM_T64_2008); /* QNX 8.0 stat form, M0 lesson 2 */
    return _RESMGR_PTR(ctp, &msg->o, sizeof(st));
}

static int io_devctl(resmgr_context_t *ctp, io_devctl_t *msg, struct pocb *o)
{
    if (is_combined(msg->i.combine_len) || o->status != NULL) {
        return ENOSYS;
    }
    /* Lengths come from the real message sizes, never from the nbytes hint. */
    ssize_t in = ctp->info.srcmsglen - (ssize_t)ctp->offset - (ssize_t)sizeof(msg->i);
    ssize_t out = ctp->info.dstmsglen - (ssize_t)sizeof(msg->o);
    if (in < 0) {
        in = 0;
    }
    if (out < 0) {
        out = 0;
    }
    if (in > (ssize_t)TP_MAX_DEVCTL || out > (ssize_t)TP_MAX_DEVCTL) {
        tlog(LOG_INFO, "%s: devctl 0x%x refused: payload in=%zd out=%zd exceeds %u bytes (E2BIG)", o->p->mount,
             (unsigned)msg->i.dcmd, in, out, TP_MAX_DEVCTL);
        return E2BIG;
    }
    int e = ocb_valid(ctp, o);
    if (e != 0) {
        return e;
    }
    forget_ready(o);
    uint8_t *buf = malloc((size_t)in + 32u);
    if (buf == NULL) {
        return ENOMEM;
    }
    if (in > 0 && resmgr_msgget(ctp, buf + 16, (size_t)in, sizeof(msg->i)) != in) {
        free(buf);
        return EFAULT;
    }
    uint8_t *pl = malloc((size_t)in + 32u);
    if (pl == NULL) {
        free(buf);
        return ENOMEM;
    }
    struct tp_devctl d = { o->handle, (uint32_t)msg->i.dcmd, (uint32_t)out, (uint32_t)in, buf + 16 };
    int n = tp_enc_devctl(&d, pl, (size_t)in + 32u);
    free(buf);
    struct job *j = job_new(o->p, J_DEFERRED, K_DEVCTL, TP_DEVCTL, 0, o, pl, n, (uint8_t)ctp->info.priority, &e);
    free(pl);
    if (j == NULL) {
        return e;
    }
    (void)pthread_mutex_lock(&g.lock);
    j->rcvid = ctp->rcvid;
    e = job_dispatch_locked(j);
    if (e != 0) {
        job_free_locked(j);
    }
    (void)pthread_mutex_unlock(&g.lock);
    return (e != 0) ? e : _RESMGR_NOREPLY;
}

static int io_notify(resmgr_context_t *ctp, io_notify_t *msg, struct pocb *o)
{
    int trig;
    int armed = 0;
    (void)pthread_mutex_lock(&g.lock);
    if (o->status != NULL) {
        trig = _NOTIFY_COND_INPUT; /* the local .status snapshot is always readable */
    } else if (o->gen != o->p->gen) {
        trig = _NOTIFY_COND_INPUT | _NOTIFY_COND_OUTPUT | _NOTIFY_COND_OBAND; /* the next call fails at once */
    } else {
        trig = notify_trig(o->ready);
    }
    int r = iofunc_notify(ctp, msg, o->nop, trig, NULL, &armed);
    if (armed && o->status == NULL) {
        o->want = armed_conditions(o);
        o->poll_prio = (uint8_t)ctp->info.priority;
        if (o->want != 0 && !o->on_armed) {
            o->armed_next = g.armed;
            g.armed = o;
            o->on_armed = 1;
        }
        poll_issue_locked(o, ms_now());
    }
    (void)pthread_mutex_unlock(&g.lock);
    return r;
}

static int io_close_dup(resmgr_context_t *ctp, io_close_t *msg, struct pocb *o)
{
    /* QNX docs: wake pollers blocked on this descriptor and drop its notification entries. */
    (void)pthread_mutex_lock(&g.lock);
    iofunc_notify_trigger_strict(ctp, o->nop, INT_MAX, IOFUNC_NOTIFY_INPUT);
    iofunc_notify_trigger_strict(ctp, o->nop, INT_MAX, IOFUNC_NOTIFY_OUTPUT);
    iofunc_notify_trigger_strict(ctp, o->nop, INT_MAX, IOFUNC_NOTIFY_OBAND);
    iofunc_notify_remove(ctp, o->nop);
    o->want = armed_conditions(o);
    if (o->want == 0 && o->on_armed) {
        armed_unlink_locked(o);
    }
    (void)pthread_mutex_unlock(&g.lock);
    return iofunc_close_dup_default(ctp, msg, &o->hdr);
}

static int io_close_ocb(resmgr_context_t *ctp, void *reserved, struct pocb *o)
{
    (void)ctp;
    (void)reserved;
    (void)pthread_mutex_lock(&g.lock);
    iofunc_notify_remove(NULL, o->nop);
    o->closed = 1;
    o->want = 0;
    if (o->on_armed) {
        armed_unlink_locked(o);
    }
    for (int i = 0; i < MAX_JOBS; i++) {
        if (g.jobs[i].used && g.jobs[i].kind == K_POLL && g.jobs[i].ocb == o) {
            send_cancel_locked(&g.jobs[i]); /* the exporter answers it; the reply frees the job */
        }
    }
    ocb_unref_locked(o); /* queued jobs keep their own reference; CLOSE is sent with the last one */
    (void)pthread_mutex_unlock(&g.lock);
    return EOK;
}

static int io_enosys(resmgr_context_t *ctp, void *msg, struct pocb *o)
{
    (void)ctp;
    (void)msg;
    (void)o;
    return ENOSYS;
}

/* ---------- start ---------- */

int proxy_count_peers(const struct tether_policy *pol)
{
    int n = 0;
    for (int i = 0; i < pol->npeers; i++) {
        n += pol->peers[i].has_address;
    }
    return n;
}

int proxy_start(const struct tether_policy *pol, SSL_CTX *ctx)
{
    g.pol = pol;
    g.ctx = ctx;
    atomic_init(&g.next_id, 1u);
    (void)pthread_mutex_init(&g.lock, NULL);
    pthread_condattr_t ca;
    (void)pthread_condattr_init(&ca);
    (void)pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
    for (int i = 0; i < MAX_JOBS; i++) {
        (void)pthread_cond_init(&g.jobs[i].cv, &ca);
    }
    (void)pthread_cond_init(&g.rd_cv, &ca);
    g.peers = calloc(POL_MAX_PEERS, sizeof(*g.peers));
    if (g.peers == NULL) {
        return -1;
    }
    g.dpp = dispatch_create();
    if (g.dpp == NULL) {
        tlog(LOG_ERR, "dispatch_create failed: %s", strerror(errno));
        return -1;
    }
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &g.connect_funcs, _RESMGR_IO_NFUNCS, &g.io_funcs);
    g.connect_funcs.open = connect_open;
    g.connect_funcs.combo = connect_combo;
    g.connect_funcs.unblock = connect_unblock;
    g.connect_funcs.unlink = NULL;
    g.connect_funcs.rename = NULL;
    g.connect_funcs.mknod = NULL;
    g.connect_funcs.readlink = NULL;
    g.connect_funcs.link = NULL;
    g.connect_funcs.mount = NULL;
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
    g.io_funcs.notify = io_notify;
    g.io_funcs.close_dup = io_close_dup;
    g.io_funcs.openfd = (void *)io_enosys;
    g.io_funcs.lock = (void *)io_enosys;

    resmgr_attr_t rattr;
    memset(&rattr, 0, sizeof(rattr));
    rattr.nparts_max = 2;
    rattr.msg_max_size = 4096;
    for (int i = 0; i < pol->npeers; i++) {
        if (!pol->peers[i].has_address) {
            continue;
        }
        struct peer *p = &g.peers[g.npeers];
        p->idx = i;
        p->cfg = &pol->peers[i];
        p->gen = 1;
        p->state = P_DOWN;
        p->state_since_ms = ms_now();
        p->want_connect = 1;
        (void)pthread_cond_init(&p->cv, &ca);
        (void)snprintf(p->mount, sizeof(p->mount), "/net/%s", p->cfg->name);
        iofunc_attr_init(&p->attr, S_IFDIR | 0555, NULL, NULL);
        int id = resmgr_attach(g.dpp, &rattr, p->mount, _FTYPE_ANY, _RESMGR_FLAG_DIR, &g.connect_funcs, &g.io_funcs,
                               &p->attr);
        if (id == -1) {
            int e = errno;
            char ty[64];
            if (sec_type_name(ty, sizeof(ty))) {
                tlog(LOG_ERR, "cannot attach %s: %s. tetherd runs with security type %s, whose policy does not allow "
                              "this path. fix: add `allow_attach %s %s default;` to the security policy and push it "
                              "(docs/SECPOL.md)",
                     p->mount, strerror(e), ty, ty, p->mount);
            } else {
                tlog(LOG_ERR, "cannot attach %s: %s. fix: start tetherd with the path-space ability: "
                              "sudo on -u tether -A nonroot,allow,pathspace tetherd ... (or as root)",
                     p->mount, strerror(e));
            }
            return -1;
        }
        g.npeers++;
        tlog(LOG_INFO, "attached %s -> %s:%u (deadline %u ms)", p->mount, p->cfg->host, p->cfg->port, p->cfg->timeout_ms);
    }
    pthread_t t;
    for (int i = 0; i < g.npeers; i++) {
        if (pthread_create(&t, NULL, connector_main, &g.peers[i]) != 0) {
            return -1;
        }
        (void)pthread_detach(t);
    }
    if (pthread_create(&t, NULL, reaper_main, NULL) != 0) {
        return -1;
    }
    (void)pthread_detach(t);
    return 0;
}

int proxy_run(void)
{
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
    pa.maximum = 64;
    thread_pool_t *tp = thread_pool_create(&pa, POOL_FLAG_EXIT_SELF); /* main thread exits, pool serves */
    if (tp == NULL) {
        tlog(LOG_ERR, "thread_pool_create failed: %s", strerror(errno));
        return -1;
    }
    return thread_pool_start(tp); /* does not return on success (POOL_FLAG_EXIT_SELF) */
}
