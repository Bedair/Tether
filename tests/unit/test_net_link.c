/* SPDX-License-Identifier: Apache-2.0 */
/* Host test of the TLS layer and the link engine (src/tetherd/tls.c, link.c) over a local socketpair. */
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "link.h"
#include "tls.h"
#include "unit.h"

static char dir[] = "/tmp/tether_test_XXXXXX";
static char ca[256], ka[256], cb_[256], kb[256], cr[256], kr[256];
static uint8_t fpa[32], fpb[32], fpr[32];

struct side {
    SSL_CTX *ctx;
    int      fd, server;
    SSL     *ssl;
    uint8_t  peer[32];
    char     err[256];
};

static void *hs_main(void *arg)
{
    struct side *s = arg;
    s->ssl = tls_handshake(s->ctx, s->fd, s->server, 2000, s->peer, s->err, sizeof(s->err));
    return NULL;
}

static int pair_handshake(struct side *a, struct side *b)
{
    int sv[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0) {
        return -1;
    }
    a->fd = sv[0];
    b->fd = sv[1];
    pthread_t t;
    (void)pthread_create(&t, NULL, hs_main, b);
    hs_main(a);
    (void)pthread_join(t, NULL);
    return (a->ssl != NULL && b->ssl != NULL) ? 0 : -1;
}

struct rx {
    pthread_mutex_t lock;
    int frames, down, down_err;
    uint32_t last_id;
    uint64_t down_at_us;
    char why[128];
};

static void on_frame(void *arg, const struct tp_hdr *h, const uint8_t *p)
{
    struct rx *r = arg;
    (void)p;
    (void)pthread_mutex_lock(&r->lock);
    r->frames++;
    r->last_id = h->id;
    (void)pthread_mutex_unlock(&r->lock);
}

static void on_down(void *arg, int err, const char *why)
{
    struct rx *r = arg;
    (void)pthread_mutex_lock(&r->lock);
    r->down = 1;
    r->down_err = err;
    r->down_at_us = tlink_now_us();
    (void)snprintf(r->why, sizeof(r->why), "%s", why);
    (void)pthread_mutex_unlock(&r->lock);
}

static void sleep_ms(int ms)
{
    struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L };
    (void)nanosleep(&ts, NULL);
}

static SSL_CTX *ctx_for(int server, const char *c, const char *k, const uint8_t *pin)
{
    struct tls_pins p;
    memset(&p, 0, sizeof(p));
    p.n = 1;
    memcpy(p.fp[0], pin, 32);
    char err[512];
    SSL_CTX *x = tls_ctx_new(server, c, k, &p, err, sizeof(err));
    if (x == NULL) {
        (void)fprintf(stderr, "ctx: %s\n", err);
    }
    return x;
}

int main(void)
{
    char err[512];
    CHECK(mkdtemp(dir) != NULL);
    (void)snprintf(ca, sizeof(ca), "%s/a.crt", dir);
    (void)snprintf(ka, sizeof(ka), "%s/a.key", dir);
    (void)snprintf(cb_, sizeof(cb_), "%s/b.crt", dir);
    (void)snprintf(kb, sizeof(kb), "%s/b.key", dir);
    (void)snprintf(cr, sizeof(cr), "%s/r.crt", dir);
    (void)snprintf(kr, sizeof(kr), "%s/r.key", dir);
    CHECK_EQ(tls_keygen("node-a", ca, ka, 30, fpa, err, sizeof(err)), 0);
    CHECK_EQ(tls_keygen("node-b", cb_, kb, 30, fpb, err, sizeof(err)), 0);
    CHECK_EQ(tls_keygen("rogue", cr, kr, 30, fpr, err, sizeof(err)), 0);
    /* keygen: key is 0600, never overwritten, fingerprint matches the file */
    struct stat st;
    CHECK(stat(ka, &st) == 0 && (st.st_mode & 0777) == 0600);
    uint8_t fp2[32];
    CHECK(tls_keygen("node-a", ca, ka, 30, fp2, err, sizeof(err)) == -1 && strstr(err, "never overwrites") != NULL);
    CHECK(tls_cert_fingerprint(ca, fp2) == 0 && memcmp(fp2, fpa, 32) == 0);

    /* 1. Mutual TLS 1.3 with pins: both sides learn the other's fingerprint. */
    struct side a = { ctx_for(0, ca, ka, fpb), -1, 0, NULL, { 0 }, "" };
    struct side b = { ctx_for(1, cb_, kb, fpa), -1, 1, NULL, { 0 }, "" };
    CHECK(a.ctx != NULL && b.ctx != NULL);
    CHECK_EQ(pair_handshake(&a, &b), 0);
    CHECK(memcmp(a.peer, fpb, 32) == 0 && memcmp(b.peer, fpa, 32) == 0);
    CHECK(a.ssl != NULL && SSL_version(a.ssl) == TLS1_3_VERSION);

    /* 2. Frames flow both ways; heartbeats measure an RTT. */
    struct rx ra, rb;
    memset(&ra, 0, sizeof(ra));
    memset(&rb, 0, sizeof(rb));
    (void)pthread_mutex_init(&ra.lock, NULL);
    (void)pthread_mutex_init(&rb.lock, NULL);
    struct tlink_cfg cfg = { 50, 3, TP_MAX_PAYLOAD, 1u << 20, 0 };
    struct tlink_cb cba = { on_frame, on_down, &ra }, cbb = { on_frame, on_down, &rb };
    struct tlink *la = tlink_start(a.ssl, a.fd, &cfg, &cba, err, sizeof(err));
    struct tlink *lb = tlink_start(b.ssl, b.fd, &cfg, &cbb, err, sizeof(err));
    CHECK(la != NULL && lb != NULL);
    static uint8_t big[TP_MAX_DATA + 24];
    memset(big, 0x5a, sizeof(big));
    for (uint32_t i = 1; i <= 200; i++) {
        struct tp_hdr h = { TP_VERSION, TP_IO, 0, 0, i, 1000, (i % 50 == 0) ? (uint32_t)sizeof(big) : 24u };
        CHECK_EQ(tlink_send(la, &h, big), 0);
    }
    sleep_ms(400);
    CHECK_EQ(rb.frames, 200);
    CHECK_EQ(rb.last_id, 200);
    struct tlink_stats sa;
    tlink_get_stats(la, &sa);
    CHECK(sa.up && sa.pongs_in >= 3 && sa.rtt_last_us > 0 && sa.rtt_max_us < 200000);
    (void)printf("link: %llu pings, rtt last %u us, min %u, max %u\n", (unsigned long long)sa.pings_sent,
                 sa.rtt_last_us, sa.rtt_min_us, sa.rtt_max_us);
    CHECK(ra.down == 0 && rb.down == 0);

    /* 3. Orderly close: the other side sees the link go down. */
    tlink_close(la, ECONNRESET, "test close");
    sleep_ms(200);
    CHECK(ra.down == 1 && rb.down == 1);
    struct tp_hdr h1 = { TP_VERSION, TP_CLOSE, 0, 0, 1, 0, 4 };
    CHECK_EQ(tlink_send(la, &h1, "\0\0\0\1"), -ENOTCONN);
    tlink_free(la);
    tlink_free(lb);

    /* 4. A peer that goes silent is declared down after heartbeat * misses (ETIMEDOUT). */
    struct side a2 = { a.ctx, -1, 0, NULL, { 0 }, "" }, b2 = { b.ctx, -1, 1, NULL, { 0 }, "" };
    CHECK_EQ(pair_handshake(&a2, &b2), 0);
    memset(&ra, 0, sizeof(ra));
    (void)pthread_mutex_init(&ra.lock, NULL);
    uint64_t t0 = tlink_now_us();
    /* Also: an I/O priority the process may not use (SCHED_OTHER on the host allows only 0) falls back
     * to the inherited priority instead of failing the link. */
    struct tlink_cfg pcfg = cfg;
    pcfg.io_priority = 99;
    la = tlink_start(a2.ssl, a2.fd, &pcfg, &cba, err, sizeof(err));
    CHECK(la != NULL);
    CHECK(la != NULL && tlink_io_priority(la) >= 0);
    sleep_ms(400);
    CHECK(ra.down == 1 && ra.down_err == ETIMEDOUT && strstr(ra.why, "no heartbeat") != NULL);
    uint64_t det_ms = (ra.down_at_us - t0) / 1000u;
    (void)printf("link: silent peer detected after %llu ms (limit %u ms + 1 tick)\n", (unsigned long long)det_ms,
                 cfg.heartbeat_ms * cfg.heartbeat_misses);
    CHECK(det_ms >= 150 && det_ms <= 150 + 60);
    tlink_free(la);
    SSL_free(b2.ssl);
    (void)close(b2.fd);

    /* 5. Garbage from the peer is a protocol error (EPROTO). */
    struct side a3 = { a.ctx, -1, 0, NULL, { 0 }, "" }, b3 = { b.ctx, -1, 1, NULL, { 0 }, "" };
    CHECK_EQ(pair_handshake(&a3, &b3), 0);
    memset(&ra, 0, sizeof(ra));
    (void)pthread_mutex_init(&ra.lock, NULL);
    la = tlink_start(a3.ssl, a3.fd, &cfg, &cba, err, sizeof(err));
    static const char junk[32] = "GET / HTTP/1.1\r\nHost: x\r\n\r\n";
    CHECK(SSL_write(b3.ssl, junk, sizeof(junk)) == (int)sizeof(junk));
    sleep_ms(150);
    CHECK(ra.down == 1 && ra.down_err == EPROTO && strstr(ra.why, "bad magic") != NULL);
    tlink_free(la);
    SSL_free(b3.ssl);
    (void)close(b3.fd);

    /* 6. An unknown certificate is refused by the server, and a wrong pin by the client. */
    struct side r = { ctx_for(0, cr, kr, fpb), -1, 0, NULL, { 0 }, "" };
    struct side b4 = { b.ctx, -1, 1, NULL, { 0 }, "" };
    CHECK(pair_handshake(&r, &b4) != 0);
    CHECK(b4.ssl == NULL && strstr(b4.err, "refused") != NULL);
    (void)printf("link: unknown client refused: %s\n", b4.err);
    SSL_free(r.ssl);
    (void)close(r.fd);
    (void)close(b4.fd);
    struct side a5 = { ctx_for(0, ca, ka, fpr), -1, 0, NULL, { 0 }, "" }; /* client pins the rogue */
    struct side b5 = { b.ctx, -1, 1, NULL, { 0 }, "" };
    CHECK(pair_handshake(&a5, &b5) != 0 && a5.ssl == NULL);
    (void)printf("link: wrong server pin refused: %s\n", a5.err);
    SSL_free(b5.ssl);
    (void)close(a5.fd);
    (void)close(b5.fd);

    tls_ctx_free(a.ctx);
    tls_ctx_free(b.ctx);
    tls_ctx_free(r.ctx);
    tls_ctx_free(a5.ctx);
    const char *files[] = { ca, ka, cb_, kb, cr, kr };
    for (size_t i = 0; i < 6; i++) {
        (void)unlink(files[i]);
    }
    (void)rmdir(dir);
    return unit_done("test_net_link");
}
