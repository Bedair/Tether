/* SPDX-License-Identifier: Apache-2.0 */
/*
 * One authenticated TLS connection carrying Tether frames. A single I/O thread owns the SSL object
 * (OpenSSL forbids concurrent use of one SSL), reads and decodes frames, writes the send queue, sends a
 * PING every heartbeat interval, answers PINGs, measures RTT from PONGs, and declares the link down when
 * nothing arrived for interval * misses (ETIMEDOUT), on a framing error (EPROTO) or a socket error.
 * Portable (POSIX + OpenSSL): host unit tests run it over loopback.
 */
#ifndef TETHER_LINK_H
#define TETHER_LINK_H

#include <stddef.h>
#include <stdint.h>

#include <openssl/ssl.h>

#include "proto.h"

struct tlink;

struct tlink_cb {
    /* A request or reply frame (not PING/PONG). Runs in the I/O thread: must not block. */
    void (*on_frame)(void *arg, const struct tp_hdr *h, const uint8_t *payload);
    /* Called once, in the I/O thread, when the link goes down. Do not call tlink_free() from here. */
    void (*on_down)(void *arg, int err, const char *why);
    void *arg;
};

struct tlink_cfg {
    uint32_t heartbeat_ms;     /* PING interval */
    uint32_t heartbeat_misses; /* down after this many intervals without any frame */
    uint32_t max_payload;      /* largest payload accepted from the peer */
    size_t   outq_max_bytes;   /* send queue limit; tlink_send() returns -EAGAIN above it */
    int      io_priority;      /* > 0: run the I/O thread at this priority (same policy); 0: inherit */
};

struct tlink_stats {
    int      up;
    uint64_t frames_in, frames_out, bytes_in, bytes_out, pings_sent, pongs_in;
    uint32_t rtt_last_us, rtt_min_us, rtt_max_us;
    uint64_t rtt_sum_us;
    uint64_t last_rx_age_ms;
};

/* Start the I/O thread on a handshaken SSL (fd non-blocking). Takes ownership of ssl and fd. If
 * cfg->io_priority cannot be set (not permitted), the thread inherits the caller's priority instead;
 * tlink_io_priority() tells which one it got. */
struct tlink *tlink_start(SSL *ssl, int fd, const struct tlink_cfg *cfg, const struct tlink_cb *cb, char *err,
                          size_t errcap);
/* Queue a frame. Returns 0, -ENOTCONN (link down), -EAGAIN (queue full) or -EINVAL (bad header). */
int  tlink_send(struct tlink *l, const struct tp_hdr *h, const void *payload);
/* Ask the I/O thread to stop; on_down is called with err (unless the link is already down). */
void tlink_close(struct tlink *l, int err, const char *why);
/* Wait for the I/O thread to finish and free everything (closes the socket). Not from a callback. */
void tlink_free(struct tlink *l);
void tlink_get_stats(struct tlink *l, struct tlink_stats *s);
int  tlink_io_priority(struct tlink *l); /* the I/O thread's scheduling priority, -1 if unknown */
uint64_t tlink_now_us(void);

#endif
