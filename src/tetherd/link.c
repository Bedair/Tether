/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Link engine (see link.h).
 */
#include "link.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include <openssl/err.h>

struct qbuf {
    struct qbuf *next;
    size_t       len, off;
    uint8_t      data[];
};

struct tlink {
    SSL            *ssl;
    int             fd;
    int             wake[2];
    struct tlink_cfg cfg;
    struct tlink_cb cb;
    pthread_t       thread;
    pthread_mutex_t lock;     /* queue, state, stats */
    struct qbuf    *qhead, *qtail;
    size_t          qbytes;
    int             down;     /* no more sends accepted */
    int             stop_err;
    char            stop_why[96];
    uint8_t        *in;       /* frame assembly buffer */
    size_t          infill;
    struct tlink_stats st;
    uint64_t        last_rx_ms, last_ping_ms;
};

uint64_t tlink_now_us(void)
{
    struct timespec ts;
    (void)clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

static uint64_t now_ms(void)
{
    return tlink_now_us() / 1000u;
}

static void wake(struct tlink *l)
{
    char c = 1;
    ssize_t r = write(l->wake[1], &c, 1);
    (void)r; /* a full pipe already guarantees a wake-up */
}

/* Queue a frame; caller holds l->lock. */
static int enqueue_locked(struct tlink *l, const struct tp_hdr *h, const void *payload, int force)
{
    if (l->down) {
        return -ENOTCONN;
    }
    size_t len = TP_HDR_LEN + h->len;
    if (!force && l->qbytes + len > l->cfg.outq_max_bytes) {
        return -EAGAIN;
    }
    struct qbuf *b = malloc(sizeof(*b) + len);
    if (b == NULL) {
        return -ENOMEM;
    }
    if (tp_hdr_encode(h, b->data) != (int)TP_HDR_LEN) {
        free(b);
        return -EINVAL;
    }
    if (h->len > 0) {
        memcpy(b->data + TP_HDR_LEN, payload, h->len);
    }
    b->len = len;
    b->off = 0;
    b->next = NULL;
    if (l->qtail != NULL) {
        l->qtail->next = b;
    } else {
        l->qhead = b;
    }
    l->qtail = b;
    l->qbytes += len;
    return 0;
}

int tlink_send(struct tlink *l, const struct tp_hdr *h, const void *payload)
{
    (void)pthread_mutex_lock(&l->lock);
    int r = enqueue_locked(l, h, payload, 0);
    (void)pthread_mutex_unlock(&l->lock);
    if (r == 0) {
        wake(l);
    }
    return r;
}

static void send_ctl(struct tlink *l, uint8_t type, uint64_t stamp)
{
    uint8_t p[8];
    struct tp_hdr h = { TP_VERSION, type, 0, 0, 0, 0, 8 };
    (void)tp_enc_u64(stamp, p, sizeof(p));
    (void)pthread_mutex_lock(&l->lock);
    if (enqueue_locked(l, &h, p, 1) == 0 && type == TP_PING) {
        l->st.pings_sent++;
    }
    (void)pthread_mutex_unlock(&l->lock);
}

/* Best effort: tell the peer why we close (framing errors), then stop. */
static void send_error_now(struct tlink *l, int32_t werr, const char *text)
{
    uint8_t p[TP_MAX_TEXT + 8];
    struct tp_error e = { werr, (uint16_t)strnlen(text, TP_MAX_TEXT), text };
    int n = tp_enc_error(&e, p, sizeof(p));
    if (n <= 0) {
        return;
    }
    uint8_t buf[TP_HDR_LEN + sizeof(p)];
    struct tp_hdr h = { TP_VERSION, TP_ERROR, 0, 0, 0, 0, (uint32_t)n };
    if (tp_hdr_encode(&h, buf) != (int)TP_HDR_LEN) {
        return;
    }
    memcpy(buf + TP_HDR_LEN, p, (size_t)n);
    (void)SSL_write(l->ssl, buf, (int)TP_HDR_LEN + n);
}

/* Handle one complete frame. Returns 0, or -errno to take the link down. */
static int handle_frame(struct tlink *l, const struct tp_hdr *h, const uint8_t *p)
{
    l->st.frames_in++;
    if (h->type == TP_PING || h->type == TP_PONG) {
        struct tp_msg m;
        m.h = *h;
        if (tp_dec_payload(&m, p, h->len) != TP_OK) {
            return -EPROTO;
        }
        if (h->type == TP_PING) {
            send_ctl(l, TP_PONG, m.u.ping_stamp);
        } else {
            uint64_t now = tlink_now_us();
            if (m.u.ping_stamp <= now) {
                uint64_t rtt = now - m.u.ping_stamp;
                uint32_t r = rtt > 0xffffffffu ? 0xffffffffu : (uint32_t)rtt;
                (void)pthread_mutex_lock(&l->lock);
                l->st.pongs_in++;
                l->st.rtt_last_us = r;
                l->st.rtt_sum_us += r;
                if (l->st.rtt_min_us == 0 || r < l->st.rtt_min_us) {
                    l->st.rtt_min_us = r;
                }
                if (r > l->st.rtt_max_us) {
                    l->st.rtt_max_us = r;
                }
                (void)pthread_mutex_unlock(&l->lock);
            }
        }
        return 0;
    }
    l->cb.on_frame(l->cb.arg, h, p);
    return 0;
}

/* Read what is available. Returns 0, or -errno when the link must go down (why is set). */
static int do_read(struct tlink *l, char *why, size_t whycap)
{
    size_t cap = TP_HDR_LEN + l->cfg.max_payload;
    for (int rounds = 0; rounds < 64; rounds++) {
        ERR_clear_error();
        int r = SSL_read(l->ssl, l->in + l->infill, (int)(cap - l->infill));
        if (r <= 0) {
            int e = SSL_get_error(l->ssl, r);
            if (e == SSL_ERROR_WANT_READ || e == SSL_ERROR_WANT_WRITE) {
                return 0;
            }
            if (e == SSL_ERROR_ZERO_RETURN || (e == SSL_ERROR_SYSCALL && r == 0)) {
                (void)snprintf(why, whycap, "peer closed the connection");
                return -ECONNRESET;
            }
            (void)snprintf(why, whycap, "connection error (%s)", e == SSL_ERROR_SYSCALL ? strerror(errno) : "TLS");
            return -ECONNRESET;
        }
        l->infill += (size_t)r;
        l->st.bytes_in += (uint64_t)r;
        l->last_rx_ms = now_ms();
        /* Process every complete frame in the buffer. */
        size_t off = 0;
        while (l->infill - off >= TP_HDR_LEN) {
            struct tp_hdr h;
            int d = tp_hdr_decode(l->in + off, l->infill - off, l->cfg.max_payload, &h);
            if (d != TP_OK) {
                (void)snprintf(why, whycap, "protocol error from peer: %s", tp_err_name(d));
                send_error_now(l, TP_EPROTO, why);
                return -EPROTO;
            }
            if (l->infill - off - TP_HDR_LEN < h.len) {
                break;
            }
            int hr = handle_frame(l, &h, l->in + off + TP_HDR_LEN);
            if (hr != 0) {
                (void)snprintf(why, whycap, "protocol error from peer: bad %s payload", tp_type_name(h.type));
                send_error_now(l, TP_EPROTO, why);
                return hr;
            }
            off += TP_HDR_LEN + h.len;
        }
        if (off > 0) {
            memmove(l->in, l->in + off, l->infill - off);
            l->infill -= off;
        }
        if (SSL_pending(l->ssl) <= 0 && (size_t)r < cap) {
            return 0;
        }
    }
    return 0;
}

/* Write queued data. Returns 0, or -errno. Sets *want_write if the socket is full. */
static int do_write(struct tlink *l, int *want_write, char *why, size_t whycap)
{
    *want_write = 0;
    for (;;) {
        (void)pthread_mutex_lock(&l->lock);
        struct qbuf *b = l->qhead;
        (void)pthread_mutex_unlock(&l->lock);
        if (b == NULL) {
            return 0;
        }
        ERR_clear_error();
        int r = SSL_write(l->ssl, b->data + b->off, (int)(b->len - b->off));
        if (r <= 0) {
            int e = SSL_get_error(l->ssl, r);
            if (e == SSL_ERROR_WANT_WRITE || e == SSL_ERROR_WANT_READ) {
                *want_write = 1;
                return 0;
            }
            (void)snprintf(why, whycap, "send failed (%s)", e == SSL_ERROR_SYSCALL ? strerror(errno) : "TLS");
            return -ECONNRESET;
        }
        b->off += (size_t)r;
        l->st.bytes_out += (uint64_t)r;
        if (b->off == b->len) {
            (void)pthread_mutex_lock(&l->lock);
            l->qhead = b->next;
            if (l->qhead == NULL) {
                l->qtail = NULL;
            }
            l->qbytes -= b->len;
            l->st.frames_out++;
            (void)pthread_mutex_unlock(&l->lock);
            free(b);
        }
    }
}

static void *io_main(void *arg)
{
    struct tlink *l = arg;
    char why[128] = "";
    int err = 0;
    int want_write = 0;
    l->last_rx_ms = now_ms();
    l->last_ping_ms = 0;
    for (;;) {
        (void)pthread_mutex_lock(&l->lock);
        int stop = l->stop_err;
        int have_out = (l->qhead != NULL);
        if (stop != 0) {
            (void)snprintf(why, sizeof(why), "%s", l->stop_why);
        }
        (void)pthread_mutex_unlock(&l->lock);
        if (stop != 0) {
            err = stop;
            break;
        }
        uint64_t now = now_ms();
        uint64_t silent = now - l->last_rx_ms;
        uint64_t limit = (uint64_t)l->cfg.heartbeat_ms * l->cfg.heartbeat_misses;
        if (silent > limit) {
            err = ETIMEDOUT;
            (void)snprintf(why, sizeof(why), "no heartbeat for %llu ms (%u missed)", (unsigned long long)silent,
                           l->cfg.heartbeat_misses);
            break;
        }
        if (now - l->last_ping_ms >= l->cfg.heartbeat_ms) {
            send_ctl(l, TP_PING, tlink_now_us());
            l->last_ping_ms = now;
            have_out = 1;
        }
        if (have_out || want_write) {
            int r = do_write(l, &want_write, why, sizeof(why));
            if (r != 0) {
                err = -r;
                break;
            }
        }
        uint64_t next_ping = l->last_ping_ms + l->cfg.heartbeat_ms;
        uint64_t next_down = l->last_rx_ms + limit + 1;
        uint64_t t = now_ms();
        uint64_t until = next_ping < next_down ? next_ping : next_down;
        int timeout = (until > t) ? (int)(until - t) : 0;
        if (timeout > 50) {
            timeout = 50;
        }
        struct pollfd pf[2] = { { l->fd, (short)(POLLIN | (want_write ? POLLOUT : 0)), 0 }, { l->wake[0], POLLIN, 0 } };
        int pr = poll(pf, 2, timeout);
        if (pr < 0 && errno != EINTR) {
            err = errno;
            (void)snprintf(why, sizeof(why), "poll: %s", strerror(errno));
            break;
        }
        if (pr > 0 && (pf[1].revents & POLLIN) != 0) {
            char drain[64];
            while (read(l->wake[0], drain, sizeof(drain)) > 0) {
            }
        }
        if (pr > 0 && (pf[0].revents & (POLLIN | POLLERR | POLLHUP)) != 0) {
            int r = do_read(l, why, sizeof(why));
            if (r != 0) {
                err = -r;
                break;
            }
        } else if (SSL_pending(l->ssl) > 0) {
            int r = do_read(l, why, sizeof(why));
            if (r != 0) {
                err = -r;
                break;
            }
        }
    }
    (void)pthread_mutex_lock(&l->lock);
    int notify = !l->down || l->stop_err != 0;
    l->down = 1;
    l->st.up = 0;
    (void)pthread_mutex_unlock(&l->lock);
    (void)shutdown(l->fd, SHUT_RDWR);
    if (notify) {
        l->cb.on_down(l->cb.arg, err, why);
    }
    return NULL;
}

struct tlink *tlink_start(SSL *ssl, int fd, const struct tlink_cfg *cfg, const struct tlink_cb *cb, char *err,
                          size_t errcap)
{
    struct tlink *l = calloc(1, sizeof(*l));
    if (l == NULL) {
        (void)snprintf(err, errcap, "out of memory");
        return NULL;
    }
    l->ssl = ssl;
    l->fd = fd;
    l->cfg = *cfg;
    l->cb = *cb;
    l->in = malloc(TP_HDR_LEN + cfg->max_payload);
    if (l->in == NULL || pipe(l->wake) != 0) {
        (void)snprintf(err, errcap, "cannot create link resources: %s. fix: the pipe manager must be running", strerror(errno));
        free(l->in);
        free(l);
        return NULL;
    }
    (void)fcntl(l->wake[0], F_SETFL, O_NONBLOCK);
    (void)fcntl(l->wake[1], F_SETFL, O_NONBLOCK);
    SSL_set_mode(ssl, SSL_MODE_ACCEPT_MOVING_WRITE_BUFFER);
    (void)pthread_mutex_init(&l->lock, NULL);
    l->st.up = 1;
    sigset_t all, old;
    (void)sigfillset(&all);
    (void)pthread_sigmask(SIG_BLOCK, &all, &old);
    int r = EINVAL;
    if (cfg->io_priority > 0) {
        pthread_attr_t at;
        struct sched_param sp;
        int policy;
        if (pthread_attr_init(&at) == 0) {
            if (pthread_getschedparam(pthread_self(), &policy, &sp) == 0) {
                sp.sched_priority = cfg->io_priority;
                if (pthread_attr_setinheritsched(&at, PTHREAD_EXPLICIT_SCHED) == 0 &&
                    pthread_attr_setschedpolicy(&at, policy) == 0 && pthread_attr_setschedparam(&at, &sp) == 0) {
                    r = pthread_create(&l->thread, &at, io_main, l);
                }
            }
            (void)pthread_attr_destroy(&at);
        }
    }
    if (r != 0) {
        r = pthread_create(&l->thread, NULL, io_main, l); /* inherit (also the fallback) */
    }
    (void)pthread_sigmask(SIG_SETMASK, &old, NULL);
    if (r != 0) {
        (void)snprintf(err, errcap, "cannot start the link thread: %s", strerror(r));
        (void)close(l->wake[0]);
        (void)close(l->wake[1]);
        free(l->in);
        free(l);
        return NULL;
    }
    return l;
}

int tlink_io_priority(struct tlink *l)
{
    struct sched_param sp;
    int policy;
    return pthread_getschedparam(l->thread, &policy, &sp) == 0 ? sp.sched_priority : -1;
}

void tlink_close(struct tlink *l, int err, const char *why)
{
    (void)pthread_mutex_lock(&l->lock);
    if (l->stop_err == 0 && !l->down) {
        l->stop_err = err != 0 ? err : ECONNRESET;
        (void)snprintf(l->stop_why, sizeof(l->stop_why), "%s", why);
    }
    (void)pthread_mutex_unlock(&l->lock);
    wake(l);
}

void tlink_free(struct tlink *l)
{
    if (l == NULL) {
        return;
    }
    tlink_close(l, ECONNRESET, "closed locally");
    (void)pthread_join(l->thread, NULL);
    SSL_free(l->ssl);
    (void)close(l->fd);
    (void)close(l->wake[0]);
    (void)close(l->wake[1]);
    struct qbuf *b = l->qhead;
    while (b != NULL) {
        struct qbuf *n = b->next;
        free(b);
        b = n;
    }
    (void)pthread_mutex_destroy(&l->lock);
    free(l->in);
    free(l);
}

void tlink_get_stats(struct tlink *l, struct tlink_stats *s)
{
    (void)pthread_mutex_lock(&l->lock);
    *s = l->st;
    s->last_rx_age_ms = now_ms() - l->last_rx_ms;
    (void)pthread_mutex_unlock(&l->lock);
}
