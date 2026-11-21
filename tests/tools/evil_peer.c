/* SPDX-License-Identifier: Apache-2.0 */
/*
 * evil-peer: a malicious or broken Tether peer for the M4 negative tests. It completes a TLS handshake
 * with the given certificate and then sends hand-made frames that bypass the encoder's checks.
 *   evil-peer HOST PORT CERT KEY SERVER_PIN MODE [N]
 * MODE:
 *   hello        a correct HELLO (smoke test: prints the reply)
 *   forge NAME   HELLO that claims to be node NAME (the server must ignore the claim)
 *   nohello      an OPEN before HELLO
 *   oversize     a header announcing a 1 MB payload
 *   badpath      an OPEN of "/data/share/../../etc/passwd"
 *   badtype      a frame of unknown type 42
 *   flood N      N stat requests of /dev/zero as fast as possible; counts the replies
 * Prints one "result:" line. Exit 0 if the run completed (the verdict is in the output).
 */
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "policy.h"
#include "proto.h"
#include "tls.h"

static SSL *ssl;

static int send_raw(uint8_t type, uint32_t id, const void *p, uint32_t len, uint32_t claimed_len)
{
    uint8_t h[TP_HDR_LEN];
    struct tp_hdr hd = { TP_VERSION, TP_HELLO, 0, 0, id, 1000, 0 };
    (void)tp_hdr_encode(&hd, h);
    h[5] = type;
    h[16] = (uint8_t)(claimed_len >> 24);
    h[17] = (uint8_t)(claimed_len >> 16);
    h[18] = (uint8_t)(claimed_len >> 8);
    h[19] = (uint8_t)claimed_len;
    if (SSL_write(ssl, h, (int)sizeof(h)) != (int)sizeof(h)) {
        return -1;
    }
    if (len > 0 && SSL_write(ssl, p, (int)len) != (int)len) {
        return -1;
    }
    return 0;
}

/* Read one frame. Returns 1 with header/payload, 0 if the server closed, -1 on timeout or error. */
static int recv_frame(struct tp_hdr *h, uint8_t *pl, size_t cap)
{
    uint8_t hb[TP_HDR_LEN];
    size_t got = 0;
    while (got < sizeof(hb)) {
        int r = SSL_read(ssl, hb + got, (int)(sizeof(hb) - got));
        if (r <= 0) {
            int e = SSL_get_error(ssl, r);
            return (e == SSL_ERROR_ZERO_RETURN || (e == SSL_ERROR_SYSCALL && errno == 0) || e == SSL_ERROR_SSL) ? 0 : -1;
        }
        got += (size_t)r;
    }
    if (tp_hdr_decode(hb, sizeof(hb), TP_MAX_PAYLOAD, h) != TP_OK || h->len > cap) {
        return -1;
    }
    got = 0;
    while (got < h->len) {
        int r = SSL_read(ssl, pl + got, (int)(h->len - got));
        if (r <= 0) {
            return 0;
        }
        got += (size_t)r;
    }
    return 1;
}

static uint8_t pl[TP_MAX_PAYLOAD];

/* Wait for the server's verdict on a bad frame: an ERROR frame and/or the connection closing. */
static void expect_close(const char *what)
{
    struct tp_hdr h;
    for (int i = 0; i < 20; i++) {
        int r = recv_frame(&h, pl, sizeof(pl));
        if (r == 1 && h.type == TP_ERROR) {
            struct tp_msg m;
            m.h = h;
            if (tp_dec_payload(&m, pl, h.len) == TP_OK) {
                (void)printf("server sent ERROR: %.*s\n", (int)m.u.error.text_len, m.u.error.text);
            }
            continue;
        }
        if (r == 1) {
            continue; /* PING etc. */
        }
        (void)printf("result: %s -> connection %s by the server\n", what, r == 0 ? "closed" : "dropped");
        return;
    }
    (void)printf("result: %s -> connection still open (NOT refused)\n", what);
}

static int hello(const char *name, int print)
{
    uint8_t p[80];
    struct tp_hello hm = { 1, 1, (uint16_t)strlen(name), name };
    int n = tp_enc_hello(&hm, p, sizeof(p));
    if (n < 0 || send_raw(TP_HELLO, 1, p, (uint32_t)n, (uint32_t)n) != 0) {
        return -1;
    }
    struct tp_hdr h;
    for (int i = 0; i < 20; i++) {
        int r = recv_frame(&h, pl, sizeof(pl));
        if (r != 1) {
            (void)printf("result: HELLO as '%s' -> connection closed by the server\n", name);
            return -1;
        }
        if (h.type == TP_ERROR) {
            struct tp_msg m;
            m.h = h;
            if (tp_dec_payload(&m, pl, h.len) == TP_OK) {
                (void)printf("server sent ERROR: %.*s\n", (int)m.u.error.text_len, m.u.error.text);
            }
            continue;
        }
        if (h.type == TP_REPLY && h.id == 1) {
            struct tp_reply rep;
            if (tp_dec_reply(TP_HELLO, 0, pl, h.len, &rep) == TP_OK && print) {
                (void)printf("result: HELLO as '%s' accepted by node '%.*s' (identity comes from the certificate)\n", name,
                             (int)rep.data_len, rep.data);
            }
            return 0;
        }
    }
    return -1;
}

int main(int argc, char **argv)
{
    if (argc < 7) {
        (void)fprintf(stderr, "usage: evil-peer HOST PORT CERT KEY SERVER_PIN hello|forge NAME|nohello|oversize|badpath|badtype|flood N\n");
        return 2;
    }
    const char *mode = argv[6];
    struct tls_pins pins;
    memset(&pins, 0, sizeof(pins));
    pins.n = 1;
    if (pol_parse_fingerprint(argv[5], pins.fp[0]) != 0) {
        (void)fprintf(stderr, "bad pin\n");
        return 2;
    }
    char err[512];
    SSL_CTX *ctx = tls_ctx_new(0, argv[3], argv[4], &pins, err, sizeof(err));
    if (ctx == NULL) {
        (void)fprintf(stderr, "%s\n", err);
        return 1;
    }
    struct addrinfo hints, *ai;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(argv[1], argv[2], &hints, &ai) != 0) {
        return 1;
    }
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0 || connect(fd, ai->ai_addr, ai->ai_addrlen) != 0) {
        (void)printf("result: cannot connect: %s\n", strerror(errno));
        return 1;
    }
    freeaddrinfo(ai);
    uint8_t fp[32];
    ssl = tls_handshake(ctx, fd, 0, 3000, fp, err, sizeof(err));
    if (ssl == NULL) {
        (void)printf("result: TLS handshake refused: %s\n", err);
        return 0;
    }
    /* Back to blocking mode with a receive timeout for the simple request/response logic below. */
    struct timeval tv = { 3, 0 };
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    BIO_set_nbio(SSL_get_rbio(ssl), 0);
    {
        int f = fcntl(fd, F_GETFL);
        (void)fcntl(fd, F_SETFL, f & ~O_NONBLOCK);
    }
    /* With TLS 1.3 a refused client certificate shows up only now, at the first read. */
    if (strcmp(mode, "hello") == 0) {
        (void)hello("evil-peer", 1);
    } else if (strcmp(mode, "forge") == 0 && argc > 7) {
        (void)hello(argv[7], 1);
    } else if (strcmp(mode, "nohello") == 0) {
        uint8_t p[64];
        struct tp_open om = { 0, 0, 9, "/dev/zero" };
        int n = tp_enc_open(&om, p, sizeof(p));
        (void)send_raw(TP_OPEN, 2, p, (uint32_t)n, (uint32_t)n);
        expect_close("OPEN before HELLO");
    } else if (strcmp(mode, "oversize") == 0) {
        if (hello("evil-peer", 0) == 0) {
            (void)send_raw(TP_IO, 2, NULL, 0, 1000000u);
            expect_close("header announcing a 1000000-byte payload");
        }
    } else if (strcmp(mode, "badpath") == 0) {
        if (hello("evil-peer", 0) == 0) {
            const char *bad = "/data/share/../../etc/passwd";
            size_t bl = strlen(bad);
            uint8_t p[64];
            memset(p, 0, 8);
            p[8] = 0;
            p[9] = (uint8_t)bl;
            memcpy(p + 10, bad, bl);
            (void)send_raw(TP_OPEN, 2, p, (uint32_t)(10 + bl), (uint32_t)(10 + bl));
            expect_close("OPEN /data/share/../../etc/passwd");
        }
    } else if (strcmp(mode, "badtype") == 0) {
        if (hello("evil-peer", 0) == 0) {
            (void)send_raw(42, 2, NULL, 0, 0);
            expect_close("frame of unknown type 42");
        }
    } else if (strcmp(mode, "flood") == 0 && argc > 7) {
        long n = strtol(argv[7], NULL, 10);
        if (n < 1 || n > 1000000) {
            (void)fprintf(stderr, "flood: N must be 1..1000000\n");
            return 2;
        }
        if (hello("evil-peer", 0) == 0) {
            /* Pipelined: keep up to FLOOD_WINDOW requests outstanding (below max_inflight_per_peer, so
             * only the rate limit can refuse) and write each batch with one SSL_write. */
            enum { FLOOD_WINDOW = 16 };
            uint8_t p[64];
            struct tp_io io = { 0, TP_IO_STATPATH, 0, 0, 0, 9, (const uint8_t *)"/dev/zero" };
            int k = tp_enc_io(&io, p, sizeof(p));
            if (k < 0) {
                return 1;
            }
            static uint8_t batch[FLOOD_WINDOW * (TP_HDR_LEN + 64)];
            long sent = 0, ok = 0, again = 0, other = 0, lost = 0;
            struct timeval t0, t1;
            (void)gettimeofday(&t0, NULL);
            while (ok + again + other < n) {
                size_t used = 0;
                while (sent < n && sent - (ok + again + other) < FLOOD_WINDOW) {
                    struct tp_hdr hd = { TP_VERSION, TP_IO, 0, 0, (uint32_t)(100 + sent), 1000, (uint32_t)k };
                    (void)tp_hdr_encode(&hd, batch + used);
                    memcpy(batch + used + TP_HDR_LEN, p, (size_t)k);
                    used += TP_HDR_LEN + (size_t)k;
                    sent++;
                }
                if (used > 0 && SSL_write(ssl, batch, (int)used) != (int)used) {
                    break;
                }
                struct tp_hdr h;
                int r = recv_frame(&h, pl, sizeof(pl));
                if (r != 1) {
                    lost = sent - (ok + again + other);
                    break;
                }
                if (h.type != TP_REPLY) {
                    continue;
                }
                struct tp_reply rep;
                if (tp_dec_reply(TP_IO, TP_IO_STATPATH, pl, h.len, &rep) != TP_OK) {
                    other++;
                } else if (rep.status >= 0) {
                    ok++;
                } else if (-rep.status == TP_EAGAIN) {
                    again++;
                } else {
                    other++;
                }
            }
            (void)gettimeofday(&t1, NULL);
            double secs = (double)(t1.tv_sec - t0.tv_sec) + (double)(t1.tv_usec - t0.tv_usec) / 1e6;
            (void)printf("result: flood of %ld stat requests in %.2f s (%.0f/s) -> ok=%ld EAGAIN=%ld other=%ld unanswered=%ld\n", n,
                         secs, secs > 0 ? (double)n / secs : 0.0, ok, again, other, lost);
        }
    } else {
        (void)fprintf(stderr, "unknown mode %s\n", mode);
        return 2;
    }
    SSL_free(ssl);
    (void)close(fd);
    tls_ctx_free(ctx);
    return 0;
}
