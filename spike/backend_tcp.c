/* SPDX-License-Identifier: Apache-2.0 */
/*
 * M0 spike: TCP backend. Forwards requests to an exporter over plain TCP (no TLS in the spike).
 *
 * One connection per peer, requests multiplexed by id. A reader thread matches replies to
 * waiting callers. Each call waits at most its deadline (ETIMEDOUT). A broken connection fails
 * every waiting call with ENOTCONN; the next call reconnects (connect bounded by the deadline,
 * EHOSTDOWN on failure). Handles carry the connection generation, so a handle opened before a
 * reconnect fails with ENOTCONN instead of silently reaching a different remote file.
 */
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>

#include "wire.h"

#define TCP_MAX_PENDING 64

struct pending {
    int            used;
    int            done;
    uint32_t       id;
    struct sp_rep *rep;
    int            err; /* transport error (positive errno) */
    pthread_cond_t cv;
};

struct tcp_link {
    char            host[256];
    int             port;
    pthread_mutex_t lock;   /* state and pending table */
    pthread_mutex_t wlock;  /* serialises writes on the socket */
    int             fd;     /* -1 = down */
    uint16_t        gen;    /* connection generation, part of every handle */
    struct pending  p[TCP_MAX_PENDING];
    long            connects, connect_failures, link_losses, timeouts, stale_handles;
};

struct reader_arg {
    struct tcp_link *l;
    int              fd;
    uint16_t         gen;
};

static int read_full(int fd, void *buf, size_t n)
{
    unsigned char *p = buf;
    while (n > 0) {
        ssize_t r = recv(fd, p, n, 0);
        if (r == 0) {
            return -ECONNRESET;
        }
        if (r < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -errno;
        }
        p += r;
        n -= (size_t)r;
    }
    return 0;
}

static int write_full(int fd, const void *buf, size_t n)
{
    const unsigned char *p = buf;
    while (n > 0) {
        ssize_t r = send(fd, p, n, MSG_NOSIGNAL);
        if (r < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -errno;
        }
        p += r;
        n -= (size_t)r;
    }
    return 0;
}

/* Mark the link down if it is still generation gen. Caller holds l->lock. */
static void link_down_locked(struct tcp_link *l, uint16_t gen, int err)
{
    if (l->fd < 0 || l->gen != gen) {
        return;
    }
    (void)shutdown(l->fd, SHUT_RDWR);
    (void)close(l->fd);
    l->fd = -1;
    l->gen++;
    l->link_losses++;
    for (int i = 0; i < TCP_MAX_PENDING; i++) {
        if (l->p[i].used && !l->p[i].done) {
            l->p[i].done = 1;
            l->p[i].err = err;
            (void)pthread_cond_signal(&l->p[i].cv);
        }
    }
    (void)fprintf(stderr, "[tcp] link to %s:%d down (%s)\n", l->host, l->port, strerror(err));
}

static void *reader_main(void *argp)
{
    struct reader_arg a = *(struct reader_arg *)argp;
    free(argp);
    struct tcp_link *l = a.l;
    unsigned char *buf = malloc(SP_MAX_DATA);
    int r = (buf == NULL) ? -ENOMEM : 0;
    while (r == 0) {
        struct sp_hdr h;
        r = read_full(a.fd, &h, sizeof(h));
        if (r == 0 && (h.magic != SP_MAGIC || h.type != SP_REPLY || h.len > SP_MAX_DATA)) {
            r = -EPROTO;
        }
        if (r == 0 && h.len > 0) {
            r = read_full(a.fd, buf, h.len);
        }
        if (r != 0) {
            break;
        }
        /* Copy into the waiting caller's buffer under the lock: a caller that already timed
         * out has released its slot, and its buffer may be gone. */
        (void)pthread_mutex_lock(&l->lock);
        for (int i = 0; i < TCP_MAX_PENDING; i++) {
            struct pending *pp = &l->p[i];
            if (!pp->used || pp->done || pp->id != h.id) {
                continue;
            }
            void *out = pp->rep->out;
            size_t cap = pp->rep->outcap;
            pp->rep->h = h;
            pp->rep->out = out;
            pp->rep->outcap = cap;
            if (h.len > cap) {
                pp->rep->h.status = -EOVERFLOW;
                pp->rep->h.len = 0;
            } else if (h.len > 0) {
                memcpy(out, buf, h.len);
            }
            pp->done = 1;
            (void)pthread_cond_signal(&pp->cv);
            break;
        }
        (void)pthread_mutex_unlock(&l->lock);
    }
    (void)pthread_mutex_lock(&l->lock);
    link_down_locked(l, a.gen, -r);
    (void)pthread_mutex_unlock(&l->lock);
    free(buf);
    return NULL;
}

/* Connect with a bounded wait. Caller holds l->lock. Returns 0 or -errno. */
static int link_connect_locked(struct tcp_link *l, uint32_t budget_ms)
{
    char port[16];
    (void)snprintf(port, sizeof(port), "%d", l->port);
    struct addrinfo hints, *ai = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(l->host, port, &hints, &ai) != 0 || ai == NULL) {
        return -EHOSTUNREACH;
    }
    int fd = socket(ai->ai_family, ai->ai_socktype, 0);
    if (fd < 0) {
        int e = errno;
        freeaddrinfo(ai);
        return -e;
    }
    int fl = fcntl(fd, F_GETFL);
    (void)fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    int r = connect(fd, ai->ai_addr, ai->ai_addrlen);
    freeaddrinfo(ai);
    if (r != 0 && errno == EINPROGRESS) {
        struct pollfd pf = { .fd = fd, .events = POLLOUT };
        r = poll(&pf, 1, (int)budget_ms);
        if (r == 1) {
            int soerr = 0;
            socklen_t sl = sizeof(soerr);
            (void)getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &sl);
            r = (soerr == 0) ? 0 : -soerr;
        } else {
            r = -ETIMEDOUT;
        }
    } else if (r != 0) {
        r = -errno;
    }
    if (r != 0) {
        (void)close(fd);
        l->connect_failures++;
        return r;
    }
    (void)fcntl(fd, F_SETFL, fl);
    int one = 1;
    (void)setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    struct reader_arg *a = malloc(sizeof(*a));
    if (a == NULL) {
        (void)close(fd);
        return -ENOMEM;
    }
    l->fd = fd;
    a->l = l;
    a->fd = fd;
    a->gen = l->gen;
    pthread_t t;
    if (pthread_create(&t, NULL, reader_main, a) != 0) {
        free(a);
        (void)close(fd);
        l->fd = -1;
        return -EAGAIN;
    }
    (void)pthread_detach(t);
    l->connects++;
    (void)fprintf(stderr, "[tcp] connected to %s:%d (generation %u)\n", l->host, l->port, l->gen);
    return 0;
}

struct tcp_link *tcp_link_new(const char *host, int port)
{
    struct tcp_link *l = calloc(1, sizeof(*l));
    if (l == NULL || strlen(host) >= sizeof(l->host)) {
        free(l);
        return NULL;
    }
    (void)snprintf(l->host, sizeof(l->host), "%s", host);
    l->port = port;
    l->fd = -1;
    l->gen = 1;
    if (pthread_mutex_init(&l->lock, NULL) != 0 || pthread_mutex_init(&l->wlock, NULL) != 0) {
        free(l);
        return NULL;
    }
    pthread_condattr_t ca;
    if (pthread_condattr_init(&ca) != 0 || pthread_condattr_setclock(&ca, CLOCK_MONOTONIC) != 0) {
        free(l);
        return NULL;
    }
    for (int i = 0; i < TCP_MAX_PENDING; i++) {
        if (pthread_cond_init(&l->p[i].cv, &ca) != 0) {
            free(l);
            return NULL;
        }
    }
    (void)pthread_condattr_destroy(&ca);
    return l;
}

void tcp_link_stats(struct tcp_link *l, char *buf, size_t cap)
{
    (void)pthread_mutex_lock(&l->lock);
    (void)snprintf(buf, cap, "tcp %s:%d state=%s gen=%u connects=%ld connect_failures=%ld "
                   "link_losses=%ld timeouts=%ld stale_handles=%ld",
                   l->host, l->port, l->fd >= 0 ? "up" : "down", l->gen, l->connects,
                   l->connect_failures, l->link_losses, l->timeouts, l->stale_handles);
    (void)pthread_mutex_unlock(&l->lock);
}

int tcp_call(void *ctx, const struct sp_req *req, struct sp_rep *rep)
{
    struct tcp_link *l = ctx;
    uint64_t deadline = sp_now_ms() + req->h.deadline_ms;
    struct sp_hdr h = req->h;

    (void)pthread_mutex_lock(&l->lock);
    /* Handles name a file on one connection. After a reconnect they are stale. */
    if (h.handle != 0) {
        if ((h.handle >> 16) != l->gen || l->fd < 0) {
            l->stale_handles++;
            (void)pthread_mutex_unlock(&l->lock);
            return (h.type == SP_CLOSE) ? 0 : -ENOTCONN;
        }
        h.handle &= 0xffffu;
    }
    if (l->fd < 0) {
        int r = link_connect_locked(l, req->h.deadline_ms);
        if (r != 0) {
            (void)pthread_mutex_unlock(&l->lock);
            return -EHOSTDOWN;
        }
    }
    struct pending *pp = NULL;
    for (int i = 0; i < TCP_MAX_PENDING; i++) {
        if (!l->p[i].used) {
            pp = &l->p[i];
            break;
        }
    }
    if (pp == NULL) {
        (void)pthread_mutex_unlock(&l->lock);
        return -EAGAIN;
    }
    pp->used = 1;
    pp->done = 0;
    pp->err = 0;
    pp->id = h.id;
    pp->rep = rep;
    int fd = l->fd;
    uint16_t gen = l->gen;
    (void)pthread_mutex_unlock(&l->lock);

    /* Server-side budget: what is left of ours. */
    uint64_t now = sp_now_ms();
    h.deadline_ms = (now < deadline) ? (uint32_t)(deadline - now) : 1u;
    (void)pthread_mutex_lock(&l->wlock);
    int r = write_full(fd, &h, sizeof(h));
    if (r == 0 && h.len > 0) {
        r = write_full(fd, req->in, h.len);
    }
    (void)pthread_mutex_unlock(&l->wlock);

    (void)pthread_mutex_lock(&l->lock);
    if (r != 0) {
        link_down_locked(l, gen, -r);
    }
    while (!pp->done) {
        uint64_t t = sp_now_ms();
        if (t >= deadline) {
            break;
        }
        struct timespec ts;
        (void)clock_gettime(CLOCK_MONOTONIC, &ts);
        uint64_t left = deadline - t;
        ts.tv_sec += (time_t)(left / 1000u);
        ts.tv_nsec += (long)((left % 1000u) * 1000000u);
        if (ts.tv_nsec >= 1000000000L) {
            ts.tv_sec++;
            ts.tv_nsec -= 1000000000L;
        }
        (void)pthread_cond_timedwait(&pp->cv, &l->lock, &ts);
    }
    int result;
    if (!pp->done) {
        l->timeouts++;
        result = -ETIMEDOUT;
    } else if (pp->err != 0) {
        result = -ENOTCONN;
    } else {
        result = 0;
        /* Tag new handles with this connection's generation. */
        if (req->h.type == SP_OPEN && rep->h.status > 0) {
            rep->h.status = (int32_t)(((uint32_t)gen << 16) | (uint32_t)rep->h.status);
        }
    }
    pp->used = 0;
    (void)pthread_mutex_unlock(&l->lock);
    return result;
}
