/* SPDX-License-Identifier: Apache-2.0 */
/*
 * M0 spike: request/reply format shared by the proxy, the backends and the exporter.
 *
 * SPIKE ONLY. Host byte order, raw struct stat and dirent bytes (same architecture on both
 * ends). The real protocol (docs/PROTOCOL.md, M2) is versioned, endian-defined and fuzzed.
 */
#ifndef SPIKE_WIRE_H
#define SPIKE_WIRE_H

#include <stdint.h>
#include <stddef.h>

#define SP_MAGIC        0x54485231u /* "THR1" */
#define SP_MAX_PATH     1024u
#define SP_MAX_DATA     65536u      /* read/write chunk limit */
#define SP_MAX_DEVCTL   16384u      /* devctl payload limit (spec section 4) */

/* sp_hdr.flags */
#define SP_F_PATHONLY   0x0001u     /* SP_OPEN with no read/write access (stat-style open) */

enum sp_type {
    SP_OPEN = 1,   /* payload: path; a = open flags; b = mode. reply: handle */
    SP_CLOSE,      /* handle */
    SP_READ,       /* handle; a = max bytes. reply payload: data */
    SP_WRITE,      /* handle; payload: data. reply status: bytes written */
    SP_LSEEK,      /* handle; off; a = whence. reply off: new offset */
    SP_FSTAT,      /* handle. reply payload: struct stat */
    SP_STAT,       /* payload: path. reply payload: struct stat */
    SP_DEVCTL,     /* handle; a = dcmd; b = reply bytes wanted; payload: input. reply a = ret_val */
    SP_PING,
    SP_READDIR,    /* handle; a = max bytes; b = xtype incl. flags. reply payload: raw dirents */
    SP_REPLY = 100
};

struct sp_hdr {
    uint32_t magic;
    uint16_t type;
    uint16_t flags;       /* SP_F_* */
    uint32_t id;          /* request id, echoed in the reply */
    uint32_t handle;      /* remote handle (0 = none) */
    int32_t  status;      /* reply: >= 0 result, < 0 is -errno */
    uint32_t a;
    uint32_t b;
    uint32_t deadline_ms; /* request: time budget at the server */
    int64_t  off;
    uint32_t len;         /* payload bytes that follow */
    uint32_t rsv2;
};

/* One request as seen by a backend. */
struct sp_req {
    struct sp_hdr h;
    const void   *in;     /* payload (path or data), h.len bytes */
};

/* Reply filled in by a backend. out has outcap bytes; h.len says how many are valid. */
struct sp_rep {
    struct sp_hdr h;
    void         *out;
    size_t        outcap;
};

/* A backend performs one request synchronously, within deadline_ms. Returns 0, or -errno
 * for a transport failure (the request result itself is in rep->h.status). */
struct backend {
    const char *name;
    int (*call)(void *ctx, const struct sp_req *req, struct sp_rep *rep);
    void *ctx;
};

/* backend_local.c: performs requests with ordinary POSIX calls on this node. */
struct local_session;
struct local_session *local_session_new(void);
void local_session_free(struct local_session *s); /* closes every open handle */
int  local_call(void *session, const struct sp_req *req, struct sp_rep *rep);
int  local_session_open_count(struct local_session *s);

/* backend_tcp.c: forwards requests to an exporter over plain TCP (spike: no TLS). */
struct tcp_link;
struct tcp_link *tcp_link_new(const char *host, int port);
int  tcp_call(void *link, const struct sp_req *req, struct sp_rep *rep);
void tcp_link_stats(struct tcp_link *l, char *buf, size_t cap);

/* Monotonic milliseconds. */
uint64_t sp_now_ms(void);

#endif
