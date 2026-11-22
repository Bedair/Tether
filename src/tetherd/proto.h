/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Tether wire protocol v1: encoder and decoder. Portable C17, no QNX headers (built for the host
 * tests and fuzzers and with qcc for the targets). Specification: docs/PROTOCOL.md.
 *
 * Every integer is big-endian. A frame is a 20-byte header followed by `len` payload bytes.
 * Decoders never trust a length they did not check against the bytes actually present, return
 * TP_OK or a negative TP_ERR_* code, and point into the caller's buffer (no allocation).
 */
#ifndef TETHER_PROTO_H
#define TETHER_PROTO_H

#include <stddef.h>
#include <stdint.h>

#define TP_MAGIC        0x54455448u /* "TETH" */
#define TP_VERSION      1u
#define TP_HDR_LEN      20u
#define TP_MAX_PATH     1023u       /* bytes, without a terminator */
#define TP_MAX_DATA     65536u      /* read/write data per request */
#define TP_MAX_DEVCTL   16384u      /* devctl payload each way (spec section 4) */
#define TP_MAX_NAME     63u         /* node names */
#define TP_MAX_TEXT     255u        /* ERROR message text */
#define TP_STAT_LEN     96u
#define TP_MAX_PAYLOAD  (TP_MAX_DATA + 64u) /* largest legal payload of any type */

/* Header flags */
#define TP_F_NONBLOCK   0x01u       /* request: do not wait for a busy resource (EAGAIN) */

enum tp_type {
    TP_HELLO  = 1,
    TP_OPEN   = 2,
    TP_IO     = 3,
    TP_DEVCTL = 4,
    TP_CLOSE  = 5,
    TP_CANCEL = 6,
    TP_REPLY  = 7,
    TP_ERROR  = 8,
    TP_PING   = 9,
    TP_PONG   = 10
};

enum tp_io_op {
    TP_IO_READ     = 1,
    TP_IO_WRITE    = 2,
    TP_IO_LSEEK    = 3,
    TP_IO_FSTAT    = 4,
    TP_IO_READDIR  = 5,
    TP_IO_STATPATH = 6, /* stat(path) without a handle: handle 0, data = path */
    TP_IO_POLL     = 7, /* readiness: count = TP_POLL_IN/OUT/PRI wanted; waits until one is met or the
                         * deadline is near; reply status = conditions met (0 = none before the wait ended) */
    TP_IO_PREAD    = 8  /* positional read (read-ahead, M9.2): count bytes at offset >= 0, the handle's
                         * position is neither used nor moved; only on regular files (else ESPIPE) */
};

/* OPEN reply status flags (status >= 0). */
#define TP_OPEN_STATELESS 0x1u /* the export is `reopen: stateless`: the proxy may reopen after a reconnect */
#define TP_OPEN_REGULAR   0x2u /* the opened object is a regular file: PREAD (read-ahead) is allowed */
#define TP_OPEN_FLAGS     (TP_OPEN_STATELESS | TP_OPEN_REGULAR)

/* POLL conditions. ERR and HUP are only reported, never asked for. */
#define TP_POLL_IN      0x01u
#define TP_POLL_OUT     0x02u
#define TP_POLL_PRI     0x04u
#define TP_POLL_ERR     0x08u
#define TP_POLL_HUP     0x10u
#define TP_POLL_WANT    0x07u
#define TP_POLL_ALL     0x1fu

/* Decoder results (negative). */
enum tp_err {
    TP_OK            = 0,
    TP_ERR_SHORT     = -1,  /* fewer bytes than the format needs */
    TP_ERR_MAGIC     = -2,
    TP_ERR_VERSION   = -3,
    TP_ERR_TYPE      = -4,  /* unknown message type or io op */
    TP_ERR_TOOBIG    = -5,  /* length over a limit */
    TP_ERR_TRAILING  = -6,  /* bytes left after the last field */
    TP_ERR_PATH      = -7,  /* path empty, too long, not absolute, NUL, '.' or '..' component */
    TP_ERR_FIELD     = -8,  /* a field has an illegal value (reserved bits, bad whence, ...) */
    TP_ERR_SPACE     = -9   /* encoder: output buffer too small */
};

struct tp_hdr {
    uint8_t  version;
    uint8_t  type;
    uint8_t  flags;
    uint8_t  prio;          /* client thread priority (0 = not given) */
    uint32_t id;            /* request id; replies echo it */
    uint32_t deadline_ms;   /* request: time budget at the server; 0 in replies */
    uint32_t len;           /* payload bytes after the header */
};

struct tp_hello {
    uint16_t    proto_min, proto_max;
    uint16_t    name_len;
    const char *name;       /* claimed node name: informative only, identity is the certificate */
};

struct tp_open {
    uint32_t    oflag;      /* TP_O_* */
    uint32_t    mode;       /* permission bits for O_CREAT, 07777 max */
    uint16_t    path_len;
    const char *path;
};

struct tp_io {
    uint32_t       handle;
    uint8_t        op;      /* enum tp_io_op */
    uint8_t        whence;  /* LSEEK: 0 SET, 1 CUR, 2 END */
    uint32_t       count;   /* READ/READDIR: max bytes wanted */
    int64_t        offset;  /* LSEEK */
    uint32_t       data_len;
    const uint8_t *data;    /* WRITE data, STATPATH path */
};

struct tp_devctl {
    uint32_t       handle;
    uint32_t       dcmd;
    uint32_t       out_max; /* reply bytes wanted, <= TP_MAX_DEVCTL */
    uint32_t       data_len;
    const uint8_t *data;
};

struct tp_error {
    int32_t     err;        /* TP_E* wire errno */
    uint16_t    text_len;
    const char *text;
};

/* Decoded request or control message (all types except REPLY, whose layout depends on the request). */
struct tp_msg {
    struct tp_hdr h;
    union {
        struct tp_hello  hello;
        struct tp_open   open;
        struct tp_io     io;
        struct tp_devctl devctl;
        uint32_t         close_handle;
        uint32_t         cancel_id;
        struct tp_error  error;
        uint64_t         ping_stamp; /* PING and PONG */
    } u;
};

/* Portable stat, fixed 96-byte wire form. mode uses the POSIX octal values (S_IFDIR = 0040000 ...). */
struct tp_stat {
    uint32_t mode, uid, gid, nlink;
    uint64_t size, ino, dev, rdev, blocks;
    uint32_t blksize;
    int64_t  atime_s, mtime_s, ctime_s;
    uint32_t atime_ns, mtime_ns, ctime_ns;
};

/* REPLY payload, decoded for the request it answers. */
struct tp_reply {
    int32_t        status;    /* >= 0 result, < 0 is -TP_E* */
    uint32_t       handle;    /* OPEN */
    int64_t        offset;    /* LSEEK */
    int32_t        ret_val;   /* DEVCTL */
    struct tp_stat st;        /* FSTAT, STATPATH */
    uint32_t       data_len;  /* READ, READDIR (packed entries), DEVCTL, HELLO (server name) */
    const uint8_t *data;
};

/* ---- header ---- */
int tp_hdr_encode(const struct tp_hdr *h, uint8_t out[TP_HDR_LEN]);
/* Checks magic, version, type and len <= max_payload (which must be <= TP_MAX_PAYLOAD). */
int tp_hdr_decode(const uint8_t *buf, size_t n, uint32_t max_payload, struct tp_hdr *h);

/* ---- payloads: encode into out (cap bytes), returning the payload length or TP_ERR_SPACE/FIELD ---- */
int tp_enc_hello(const struct tp_hello *m, uint8_t *out, size_t cap);
int tp_enc_open(const struct tp_open *m, uint8_t *out, size_t cap);
int tp_enc_io(const struct tp_io *m, uint8_t *out, size_t cap);
int tp_enc_devctl(const struct tp_devctl *m, uint8_t *out, size_t cap);
int tp_enc_u32(uint32_t v, uint8_t *out, size_t cap);   /* CLOSE, CANCEL */
int tp_enc_u64(uint64_t v, uint8_t *out, size_t cap);   /* PING, PONG */
int tp_enc_error(const struct tp_error *m, uint8_t *out, size_t cap);
/* REPLY for a request of type req_type (and io op for TP_IO). Only the fields that type uses are read. */
int tp_enc_reply(uint8_t req_type, uint8_t io_op, const struct tp_reply *r, uint8_t *out, size_t cap);

/* ---- payload decoders. m->h must hold the decoded header; p/n is exactly the payload. ---- */
int tp_dec_payload(struct tp_msg *m, const uint8_t *p, size_t n);
int tp_dec_reply(uint8_t req_type, uint8_t io_op, const uint8_t *p, size_t n, struct tp_reply *r);

/* Path rules shared by the decoder and the policy: absolute, 1..TP_MAX_PATH bytes, no NUL, no empty,
 * "." or ".." component, no trailing '/' except for "/" itself. Returns 1 if acceptable. */
int tp_path_ok(const char *p, size_t n);

/* ---- readdir entries: u64 ino, u16 name_len, name ---- */
/* Append one entry; returns the new used length, or TP_ERR_SPACE if it does not fit. */
int tp_dirent_put(uint8_t *out, size_t cap, size_t used, uint64_t ino, const char *name, size_t name_len);
/* Read the entry at *pos; advances *pos. Returns 1 for an entry, 0 at the end, or a TP_ERR_* code. */
int tp_dirent_next(const uint8_t *p, size_t n, size_t *pos, uint64_t *ino, const char **name, uint16_t *name_len);

/* ---- portable errno and open flags ---- */
enum tp_errno {
    TP_EPERM = 1, TP_ENOENT = 2, TP_EINTR = 4, TP_EIO = 5, TP_ENXIO = 6, TP_E2BIG = 7, TP_EBADF = 9,
    TP_EAGAIN = 11, TP_ENOMEM = 12, TP_EACCES = 13, TP_EFAULT = 14, TP_EBUSY = 16, TP_EEXIST = 17,
    TP_ENODEV = 19, TP_ENOTDIR = 20, TP_EISDIR = 21, TP_EINVAL = 22, TP_ENFILE = 23, TP_EMFILE = 24,
    TP_ENOTTY = 25, TP_ENOSPC = 28, TP_ESPIPE = 29, TP_EROFS = 30, TP_EPIPE = 32, TP_ERANGE = 34,
    TP_ENAMETOOLONG = 36, TP_ENOSYS = 38, TP_ENOTEMPTY = 39, TP_ELOOP = 40, TP_EOVERFLOW = 75,
    TP_EBADMSG = 74, TP_EPROTO = 71, TP_EMSGSIZE = 90, TP_ENOTSUP = 95, TP_ECONNRESET = 104,
    TP_ENOTCONN = 107, TP_ETIMEDOUT = 110, TP_ECONNREFUSED = 111, TP_EHOSTDOWN = 112,
    TP_EHOSTUNREACH = 113, TP_ECANCELED = 125
};
int32_t tp_errno_to_wire(int local_errno);  /* unknown -> TP_EIO */
int     tp_errno_from_wire(int32_t wire);   /* unknown -> EIO */

#define TP_O_ACCMODE   0x0003u /* 0 RDONLY, 1 WRONLY, 2 RDWR */
#define TP_O_APPEND    0x0008u
#define TP_O_NONBLOCK  0x0010u
#define TP_O_CREAT     0x0100u
#define TP_O_TRUNC     0x0200u
#define TP_O_EXCL      0x0400u
#define TP_O_NOCTTY    0x0800u
#define TP_O_SYNC      0x1000u
#define TP_O_DSYNC     0x2000u
#define TP_O_DIRECTORY 0x4000u
#define TP_O_PATHONLY  0x8000u /* open for stat/readdir style access, no read or write */
#define TP_O_ALL       0xff1bu
uint32_t tp_oflag_to_wire(int oflag);
int      tp_oflag_from_wire(uint32_t w); /* without TP_O_PATHONLY */

/* struct stat <-> wire mode type bits */
uint32_t tp_mode_to_wire(unsigned local_mode);
unsigned tp_mode_from_wire(uint32_t wire_mode);
void     tp_stat_put(const struct tp_stat *s, uint8_t out[TP_STAT_LEN]);
void     tp_stat_get(const uint8_t in[TP_STAT_LEN], struct tp_stat *s);

const char *tp_type_name(uint8_t type);
const char *tp_err_name(int err);

#endif
