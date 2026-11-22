/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Tether wire protocol v1 (see proto.h and docs/PROTOCOL.md).
 */
#include "proto.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>

/* ---------- bounded cursors ---------- */

struct rd {
    const uint8_t *p;
    size_t         n, pos;
    int            err;
};

struct wr {
    uint8_t *p;
    size_t   cap, pos;
    int      err;
};

static int rd_need(struct rd *r, size_t k)
{
    if (r->err != 0 || r->n - r->pos < k) {
        r->err = TP_ERR_SHORT;
        return 0;
    }
    return 1;
}

static uint8_t rd_u8(struct rd *r)
{
    if (!rd_need(r, 1)) {
        return 0;
    }
    return r->p[r->pos++];
}

static uint16_t rd_u16(struct rd *r)
{
    if (!rd_need(r, 2)) {
        return 0;
    }
    uint16_t v = (uint16_t)((uint16_t)r->p[r->pos] << 8 | r->p[r->pos + 1]);
    r->pos += 2;
    return v;
}

static uint32_t rd_u32(struct rd *r)
{
    if (!rd_need(r, 4)) {
        return 0;
    }
    const uint8_t *q = r->p + r->pos;
    r->pos += 4;
    return (uint32_t)q[0] << 24 | (uint32_t)q[1] << 16 | (uint32_t)q[2] << 8 | (uint32_t)q[3];
}

static uint64_t rd_u64(struct rd *r)
{
    uint64_t hi = rd_u32(r);
    uint64_t lo = rd_u32(r);
    return hi << 32 | lo;
}

/* Return a pointer to the next k bytes and skip them, or NULL. */
static const uint8_t *rd_bytes(struct rd *r, size_t k)
{
    if (!rd_need(r, k)) {
        return NULL;
    }
    const uint8_t *q = r->p + r->pos;
    r->pos += k;
    return q;
}

/* The decoder finished: report a pending error, or trailing bytes. */
static int rd_end(const struct rd *r)
{
    if (r->err != 0) {
        return r->err;
    }
    return (r->pos == r->n) ? TP_OK : TP_ERR_TRAILING;
}

static int wr_need(struct wr *w, size_t k)
{
    if (w->err != 0 || w->cap - w->pos < k) {
        w->err = TP_ERR_SPACE;
        return 0;
    }
    return 1;
}

static void wr_u8(struct wr *w, uint8_t v)
{
    if (wr_need(w, 1)) {
        w->p[w->pos++] = v;
    }
}

static void wr_u16(struct wr *w, uint16_t v)
{
    if (wr_need(w, 2)) {
        w->p[w->pos++] = (uint8_t)(v >> 8);
        w->p[w->pos++] = (uint8_t)v;
    }
}

static void wr_u32(struct wr *w, uint32_t v)
{
    if (wr_need(w, 4)) {
        w->p[w->pos++] = (uint8_t)(v >> 24);
        w->p[w->pos++] = (uint8_t)(v >> 16);
        w->p[w->pos++] = (uint8_t)(v >> 8);
        w->p[w->pos++] = (uint8_t)v;
    }
}

static void wr_u64(struct wr *w, uint64_t v)
{
    wr_u32(w, (uint32_t)(v >> 32));
    wr_u32(w, (uint32_t)v);
}

static void wr_bytes(struct wr *w, const void *src, size_t k)
{
    if (k > 0 && wr_need(w, k)) {
        memcpy(w->p + w->pos, src, k);
        w->pos += k;
    }
}

static int wr_end(const struct wr *w)
{
    if (w->err != 0) {
        return w->err;
    }
    return (int)w->pos;
}

/* ---------- header ---------- */

static int type_known(uint8_t t)
{
    return t >= TP_HELLO && t <= TP_PONG;
}

int tp_hdr_encode(const struct tp_hdr *h, uint8_t out[TP_HDR_LEN])
{
    if (!type_known(h->type) || h->len > TP_MAX_PAYLOAD || (h->flags & ~TP_F_NONBLOCK) != 0) {
        return TP_ERR_FIELD;
    }
    struct wr w = { out, TP_HDR_LEN, 0, 0 };
    wr_u32(&w, TP_MAGIC);
    wr_u8(&w, TP_VERSION);
    wr_u8(&w, h->type);
    wr_u8(&w, h->flags);
    wr_u8(&w, h->prio);
    wr_u32(&w, h->id);
    wr_u32(&w, h->deadline_ms);
    wr_u32(&w, h->len);
    return wr_end(&w);
}

int tp_hdr_decode(const uint8_t *buf, size_t n, uint32_t max_payload, struct tp_hdr *h)
{
    struct rd r = { buf, n < TP_HDR_LEN ? n : TP_HDR_LEN, 0, 0 };
    if (n < TP_HDR_LEN) {
        return TP_ERR_SHORT;
    }
    if (rd_u32(&r) != TP_MAGIC) {
        return TP_ERR_MAGIC;
    }
    h->version = rd_u8(&r);
    h->type = rd_u8(&r);
    h->flags = rd_u8(&r);
    h->prio = rd_u8(&r);
    h->id = rd_u32(&r);
    h->deadline_ms = rd_u32(&r);
    h->len = rd_u32(&r);
    if (h->version != TP_VERSION) {
        return TP_ERR_VERSION;
    }
    if (!type_known(h->type)) {
        return TP_ERR_TYPE;
    }
    if ((h->flags & ~TP_F_NONBLOCK) != 0) {
        return TP_ERR_FIELD;
    }
    if (max_payload > TP_MAX_PAYLOAD) {
        max_payload = TP_MAX_PAYLOAD;
    }
    if (h->len > max_payload) {
        return TP_ERR_TOOBIG;
    }
    return TP_OK;
}

/* ---------- paths and names ---------- */

int tp_path_ok(const char *p, size_t n)
{
    if (p == NULL || n == 0 || n > TP_MAX_PATH || p[0] != '/') {
        return 0;
    }
    if (n == 1) {
        return 1;
    }
    if (p[n - 1] == '/') {
        return 0;
    }
    size_t start = 1;
    for (size_t i = 1; i <= n; i++) {
        if (i < n && p[i] == '\0') {
            return 0;
        }
        if (i == n || p[i] == '/') {
            size_t len = i - start;
            if (len == 0) {
                return 0; /* "//" */
            }
            if ((len == 1 && p[start] == '.') || (len == 2 && p[start] == '.' && p[start + 1] == '.')) {
                return 0;
            }
            start = i + 1;
        }
    }
    return 1;
}

static int name_ok(const char *s, size_t n)
{
    if (n == 0 || n > TP_MAX_NAME) {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
                 c == '_' || c == '.';
        if (!ok) {
            return 0;
        }
    }
    return 1;
}

/* ---------- encoders ---------- */

int tp_enc_hello(const struct tp_hello *m, uint8_t *out, size_t cap)
{
    if (!name_ok(m->name, m->name_len) || m->proto_min > m->proto_max) {
        return TP_ERR_FIELD;
    }
    struct wr w = { out, cap, 0, 0 };
    wr_u16(&w, m->proto_min);
    wr_u16(&w, m->proto_max);
    wr_u16(&w, m->name_len);
    wr_bytes(&w, m->name, m->name_len);
    return wr_end(&w);
}

int tp_enc_open(const struct tp_open *m, uint8_t *out, size_t cap)
{
    if ((m->oflag & ~TP_O_ALL) != 0 || (m->oflag & TP_O_ACCMODE) == 3u || m->mode > 07777u ||
        !tp_path_ok(m->path, m->path_len)) {
        return TP_ERR_FIELD;
    }
    struct wr w = { out, cap, 0, 0 };
    wr_u32(&w, m->oflag);
    wr_u32(&w, m->mode);
    wr_u16(&w, m->path_len);
    wr_bytes(&w, m->path, m->path_len);
    return wr_end(&w);
}

/* Field rules for an io request; shared by the encoder and the decoder. */
static int io_check(const struct tp_io *m)
{
    switch (m->op) {
    case TP_IO_READ:
    case TP_IO_READDIR:
        return m->handle != 0 && m->count >= 1 && m->count <= TP_MAX_DATA && m->data_len == 0;
    case TP_IO_PREAD:
        return m->handle != 0 && m->count >= 1 && m->count <= TP_MAX_DATA && m->data_len == 0 && m->offset >= 0;
    case TP_IO_WRITE:
        return m->handle != 0 && m->count == 0 && m->data_len <= TP_MAX_DATA;
    case TP_IO_LSEEK:
        return m->handle != 0 && m->whence <= 2 && m->count == 0 && m->data_len == 0;
    case TP_IO_FSTAT:
        return m->handle != 0 && m->count == 0 && m->data_len == 0;
    case TP_IO_STATPATH:
        return m->handle == 0 && m->count == 0 && tp_path_ok((const char *)m->data, m->data_len);
    case TP_IO_POLL:
        return m->handle != 0 && m->count != 0 && (m->count & ~TP_POLL_WANT) == 0 && m->data_len == 0;
    default:
        return 0;
    }
}

int tp_enc_io(const struct tp_io *m, uint8_t *out, size_t cap)
{
    if (!io_check(m) || (m->op != TP_IO_LSEEK && m->whence != 0) ||
        (m->op != TP_IO_LSEEK && m->op != TP_IO_PREAD && m->offset != 0)) {
        return TP_ERR_FIELD;
    }
    struct wr w = { out, cap, 0, 0 };
    wr_u32(&w, m->handle);
    wr_u8(&w, m->op);
    wr_u8(&w, m->whence);
    wr_u16(&w, 0);
    wr_u32(&w, m->count);
    wr_u64(&w, (uint64_t)m->offset);
    wr_u32(&w, m->data_len);
    wr_bytes(&w, m->data, m->data_len);
    return wr_end(&w);
}

int tp_enc_devctl(const struct tp_devctl *m, uint8_t *out, size_t cap)
{
    if (m->handle == 0 || m->out_max > TP_MAX_DEVCTL || m->data_len > TP_MAX_DEVCTL) {
        return TP_ERR_FIELD;
    }
    struct wr w = { out, cap, 0, 0 };
    wr_u32(&w, m->handle);
    wr_u32(&w, m->dcmd);
    wr_u32(&w, m->out_max);
    wr_u32(&w, m->data_len);
    wr_bytes(&w, m->data, m->data_len);
    return wr_end(&w);
}

int tp_enc_u32(uint32_t v, uint8_t *out, size_t cap)
{
    struct wr w = { out, cap, 0, 0 };
    wr_u32(&w, v);
    return wr_end(&w);
}

int tp_enc_u64(uint64_t v, uint8_t *out, size_t cap)
{
    struct wr w = { out, cap, 0, 0 };
    wr_u64(&w, v);
    return wr_end(&w);
}

static int text_ok(const char *s, size_t n)
{
    if (n > TP_MAX_TEXT) {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '\0') {
            return 0;
        }
    }
    return 1;
}

int tp_enc_error(const struct tp_error *m, uint8_t *out, size_t cap)
{
    if (m->err <= 0 || !text_ok(m->text, m->text_len)) {
        return TP_ERR_FIELD;
    }
    struct wr w = { out, cap, 0, 0 };
    wr_u32(&w, (uint32_t)m->err);
    wr_u16(&w, m->text_len);
    wr_bytes(&w, m->text, m->text_len);
    return wr_end(&w);
}

void tp_stat_put(const struct tp_stat *s, uint8_t out[TP_STAT_LEN])
{
    struct wr w = { out, TP_STAT_LEN, 0, 0 };
    wr_u32(&w, s->mode);
    wr_u32(&w, s->uid);
    wr_u32(&w, s->gid);
    wr_u32(&w, s->nlink);
    wr_u64(&w, s->size);
    wr_u64(&w, s->ino);
    wr_u64(&w, s->dev);
    wr_u64(&w, s->rdev);
    wr_u64(&w, s->blocks);
    wr_u32(&w, s->blksize);
    wr_u64(&w, (uint64_t)s->atime_s);
    wr_u64(&w, (uint64_t)s->mtime_s);
    wr_u64(&w, (uint64_t)s->ctime_s);
    wr_u32(&w, s->atime_ns);
    wr_u32(&w, s->mtime_ns);
    wr_u32(&w, s->ctime_ns);
}

void tp_stat_get(const uint8_t in[TP_STAT_LEN], struct tp_stat *s)
{
    struct rd r = { in, TP_STAT_LEN, 0, 0 };
    s->mode = rd_u32(&r);
    s->uid = rd_u32(&r);
    s->gid = rd_u32(&r);
    s->nlink = rd_u32(&r);
    s->size = rd_u64(&r);
    s->ino = rd_u64(&r);
    s->dev = rd_u64(&r);
    s->rdev = rd_u64(&r);
    s->blocks = rd_u64(&r);
    s->blksize = rd_u32(&r);
    s->atime_s = (int64_t)rd_u64(&r);
    s->mtime_s = (int64_t)rd_u64(&r);
    s->ctime_s = (int64_t)rd_u64(&r);
    s->atime_ns = rd_u32(&r);
    s->mtime_ns = rd_u32(&r);
    s->ctime_ns = rd_u32(&r);
}

static int stat_ok(const struct tp_stat *s)
{
    return s->atime_ns < 1000000000u && s->mtime_ns < 1000000000u && s->ctime_ns < 1000000000u &&
           (s->mode & ~0177777u) == 0;
}

int tp_enc_reply(uint8_t req_type, uint8_t io_op, const struct tp_reply *r, uint8_t *out, size_t cap)
{
    struct wr w = { out, cap, 0, 0 };
    wr_u32(&w, (uint32_t)r->status);
    if (r->status < 0) {
        return wr_end(&w);
    }
    switch (req_type) {
    case TP_HELLO:
        if (!name_ok((const char *)r->data, r->data_len)) {
            return TP_ERR_FIELD;
        }
        wr_u16(&w, (uint16_t)r->data_len);
        wr_bytes(&w, r->data, r->data_len);
        break;
    case TP_OPEN:
        if (r->handle == 0 || ((uint32_t)r->status & ~TP_OPEN_FLAGS) != 0) {
            return TP_ERR_FIELD;
        }
        wr_u32(&w, r->handle);
        break;
    case TP_CLOSE:
        break;
    case TP_DEVCTL:
        if (r->data_len > TP_MAX_DEVCTL) {
            return TP_ERR_FIELD;
        }
        wr_u32(&w, (uint32_t)r->ret_val);
        wr_u32(&w, r->data_len);
        wr_bytes(&w, r->data, r->data_len);
        break;
    case TP_IO:
        switch (io_op) {
        case TP_IO_READ:
        case TP_IO_PREAD:
        case TP_IO_READDIR:
            if (r->data_len > TP_MAX_DATA) {
                return TP_ERR_FIELD;
            }
            wr_u32(&w, r->data_len);
            wr_bytes(&w, r->data, r->data_len);
            break;
        case TP_IO_WRITE:
            break;
        case TP_IO_POLL:
            if (((uint32_t)r->status & ~TP_POLL_ALL) != 0) {
                return TP_ERR_FIELD;
            }
            break;
        case TP_IO_LSEEK:
            wr_u64(&w, (uint64_t)r->offset);
            break;
        case TP_IO_FSTAT:
        case TP_IO_STATPATH:
            if (!stat_ok(&r->st)) {
                return TP_ERR_FIELD;
            }
            if (wr_need(&w, TP_STAT_LEN)) {
                tp_stat_put(&r->st, w.p + w.pos);
                w.pos += TP_STAT_LEN;
            }
            break;
        default:
            return TP_ERR_TYPE;
        }
        break;
    default:
        return TP_ERR_TYPE;
    }
    return wr_end(&w);
}

/* ---------- decoders ---------- */

int tp_dec_payload(struct tp_msg *m, const uint8_t *p, size_t n)
{
    struct rd r = { p, n, 0, 0 };
    if (n != m->h.len) {
        return TP_ERR_SHORT;
    }
    switch (m->h.type) {
    case TP_HELLO: {
        struct tp_hello *x = &m->u.hello;
        x->proto_min = rd_u16(&r);
        x->proto_max = rd_u16(&r);
        x->name_len = rd_u16(&r);
        if (r.err == 0 && x->name_len > TP_MAX_NAME) {
            return TP_ERR_TOOBIG;
        }
        x->name = (const char *)rd_bytes(&r, x->name_len);
        if (r.err == 0 && (!name_ok(x->name, x->name_len) || x->proto_min > x->proto_max)) {
            return TP_ERR_FIELD;
        }
        break;
    }
    case TP_OPEN: {
        struct tp_open *x = &m->u.open;
        x->oflag = rd_u32(&r);
        x->mode = rd_u32(&r);
        x->path_len = rd_u16(&r);
        if (r.err == 0 && x->path_len > TP_MAX_PATH) {
            return TP_ERR_TOOBIG;
        }
        x->path = (const char *)rd_bytes(&r, x->path_len);
        if (r.err != 0) {
            break;
        }
        if ((x->oflag & ~TP_O_ALL) != 0 || (x->oflag & TP_O_ACCMODE) == 3u || x->mode > 07777u) {
            return TP_ERR_FIELD;
        }
        if (!tp_path_ok(x->path, x->path_len)) {
            return TP_ERR_PATH;
        }
        break;
    }
    case TP_IO: {
        struct tp_io *x = &m->u.io;
        x->handle = rd_u32(&r);
        x->op = rd_u8(&r);
        x->whence = rd_u8(&r);
        uint16_t rsv = rd_u16(&r);
        x->count = rd_u32(&r);
        x->offset = (int64_t)rd_u64(&r);
        x->data_len = rd_u32(&r);
        if (r.err != 0) {
            break;
        }
        if (x->op < TP_IO_READ || x->op > TP_IO_PREAD) {
            return TP_ERR_TYPE;
        }
        if (x->data_len > TP_MAX_DATA) {
            return TP_ERR_TOOBIG;
        }
        x->data = rd_bytes(&r, x->data_len);
        if (r.err != 0) {
            break;
        }
        if (x->op == TP_IO_STATPATH && !tp_path_ok((const char *)x->data, x->data_len)) {
            return TP_ERR_PATH;
        }
        if (rsv != 0 || !io_check(x) || (x->op != TP_IO_LSEEK && x->whence != 0) ||
            (x->op != TP_IO_LSEEK && x->op != TP_IO_PREAD && x->offset != 0)) {
            return TP_ERR_FIELD;
        }
        break;
    }
    case TP_DEVCTL: {
        struct tp_devctl *x = &m->u.devctl;
        x->handle = rd_u32(&r);
        x->dcmd = rd_u32(&r);
        x->out_max = rd_u32(&r);
        x->data_len = rd_u32(&r);
        if (r.err != 0) {
            break;
        }
        if (x->out_max > TP_MAX_DEVCTL || x->data_len > TP_MAX_DEVCTL) {
            return TP_ERR_TOOBIG;
        }
        x->data = rd_bytes(&r, x->data_len);
        if (r.err == 0 && x->handle == 0) {
            return TP_ERR_FIELD;
        }
        break;
    }
    case TP_CLOSE:
        m->u.close_handle = rd_u32(&r);
        if (r.err == 0 && m->u.close_handle == 0) {
            return TP_ERR_FIELD;
        }
        break;
    case TP_CANCEL:
        m->u.cancel_id = rd_u32(&r);
        break;
    case TP_PING:
    case TP_PONG:
        m->u.ping_stamp = rd_u64(&r);
        break;
    case TP_ERROR: {
        struct tp_error *x = &m->u.error;
        x->err = (int32_t)rd_u32(&r);
        x->text_len = rd_u16(&r);
        if (r.err == 0 && x->text_len > TP_MAX_TEXT) {
            return TP_ERR_TOOBIG;
        }
        x->text = (const char *)rd_bytes(&r, x->text_len);
        if (r.err == 0 && (x->err <= 0 || !text_ok(x->text, x->text_len))) {
            return TP_ERR_FIELD;
        }
        break;
    }
    case TP_REPLY:
        return TP_ERR_TYPE; /* use tp_dec_reply(): the layout depends on the request */
    default:
        return TP_ERR_TYPE;
    }
    return rd_end(&r);
}

int tp_dec_reply(uint8_t req_type, uint8_t io_op, const uint8_t *p, size_t n, struct tp_reply *out)
{
    struct rd r = { p, n, 0, 0 };
    memset(out, 0, sizeof(*out));
    out->status = (int32_t)rd_u32(&r);
    if (r.err != 0) {
        return r.err;
    }
    if (out->status < 0) {
        return rd_end(&r);
    }
    switch (req_type) {
    case TP_HELLO:
        out->data_len = rd_u16(&r);
        if (r.err == 0 && out->data_len > TP_MAX_NAME) {
            return TP_ERR_TOOBIG;
        }
        out->data = rd_bytes(&r, out->data_len);
        if (r.err == 0 && !name_ok((const char *)out->data, out->data_len)) {
            return TP_ERR_FIELD;
        }
        break;
    case TP_OPEN:
        out->handle = rd_u32(&r);
        if (r.err == 0 && (out->handle == 0 || ((uint32_t)out->status & ~TP_OPEN_FLAGS) != 0)) {
            return TP_ERR_FIELD;
        }
        break;
    case TP_CLOSE:
        break;
    case TP_DEVCTL:
        out->ret_val = (int32_t)rd_u32(&r);
        out->data_len = rd_u32(&r);
        if (r.err == 0 && out->data_len > TP_MAX_DEVCTL) {
            return TP_ERR_TOOBIG;
        }
        out->data = rd_bytes(&r, out->data_len);
        break;
    case TP_IO:
        switch (io_op) {
        case TP_IO_READ:
        case TP_IO_PREAD:
        case TP_IO_READDIR:
            out->data_len = rd_u32(&r);
            if (r.err == 0 && out->data_len > TP_MAX_DATA) {
                return TP_ERR_TOOBIG;
            }
            out->data = rd_bytes(&r, out->data_len);
            if (r.err == 0 && io_op != TP_IO_READDIR && (uint32_t)out->status != out->data_len) {
                return TP_ERR_FIELD; /* a read's status is the byte count */
            }
            break;
        case TP_IO_WRITE:
            break;
        case TP_IO_POLL:
            if (((uint32_t)out->status & ~TP_POLL_ALL) != 0) {
                return TP_ERR_FIELD; /* a poll's status is the set of conditions met */
            }
            break;
        case TP_IO_LSEEK:
            out->offset = (int64_t)rd_u64(&r);
            break;
        case TP_IO_FSTAT:
        case TP_IO_STATPATH: {
            const uint8_t *s = rd_bytes(&r, TP_STAT_LEN);
            if (s != NULL) {
                tp_stat_get(s, &out->st);
                if (!stat_ok(&out->st)) {
                    return TP_ERR_FIELD;
                }
            }
            break;
        }
        default:
            return TP_ERR_TYPE;
        }
        break;
    default:
        return TP_ERR_TYPE;
    }
    return rd_end(&r);
}

/* ---------- readdir entries ---------- */

int tp_dirent_put(uint8_t *out, size_t cap, size_t used, uint64_t ino, const char *name, size_t name_len)
{
    if (name_len == 0 || name_len > 255 || memchr(name, '\0', name_len) != NULL || memchr(name, '/', name_len) != NULL) {
        return TP_ERR_FIELD;
    }
    if (used > cap) {
        return TP_ERR_SPACE;
    }
    struct wr w = { out + used, cap - used, 0, 0 };
    wr_u64(&w, ino);
    wr_u16(&w, (uint16_t)name_len);
    wr_bytes(&w, name, name_len);
    if (w.err != 0) {
        return w.err;
    }
    if (used + w.pos > (size_t)TP_MAX_DATA) {
        return TP_ERR_SPACE;
    }
    return (int)(used + w.pos);
}

int tp_dirent_next(const uint8_t *p, size_t n, size_t *pos, uint64_t *ino, const char **name, uint16_t *name_len)
{
    if (*pos == n) {
        return 0;
    }
    if (*pos > n) {
        return TP_ERR_SHORT;
    }
    struct rd r = { p, n, *pos, 0 };
    *ino = rd_u64(&r);
    *name_len = rd_u16(&r);
    if (r.err == 0 && (*name_len == 0 || *name_len > 255)) {
        return TP_ERR_FIELD;
    }
    *name = (const char *)rd_bytes(&r, *name_len);
    if (r.err != 0) {
        return r.err;
    }
    if (memchr(*name, '\0', *name_len) != NULL || memchr(*name, '/', *name_len) != NULL) {
        return TP_ERR_FIELD;
    }
    *pos = r.pos;
    return 1;
}

/* ---------- errno, flags, modes ---------- */

static const struct {
    int32_t wire;
    int     local;
} errmap[] = {
    { TP_EPERM, EPERM }, { TP_ENOENT, ENOENT }, { TP_EINTR, EINTR }, { TP_EIO, EIO },
    { TP_ENXIO, ENXIO }, { TP_E2BIG, E2BIG }, { TP_EBADF, EBADF }, { TP_EAGAIN, EAGAIN },
    { TP_ENOMEM, ENOMEM }, { TP_EACCES, EACCES }, { TP_EFAULT, EFAULT }, { TP_EBUSY, EBUSY },
    { TP_EEXIST, EEXIST }, { TP_ENODEV, ENODEV }, { TP_ENOTDIR, ENOTDIR }, { TP_EISDIR, EISDIR },
    { TP_EINVAL, EINVAL }, { TP_ENFILE, ENFILE }, { TP_EMFILE, EMFILE }, { TP_ENOTTY, ENOTTY },
    { TP_ENOSPC, ENOSPC }, { TP_ESPIPE, ESPIPE }, { TP_EROFS, EROFS }, { TP_EPIPE, EPIPE },
    { TP_ERANGE, ERANGE }, { TP_ENAMETOOLONG, ENAMETOOLONG }, { TP_ENOSYS, ENOSYS },
    { TP_ENOTEMPTY, ENOTEMPTY }, { TP_ELOOP, ELOOP }, { TP_EOVERFLOW, EOVERFLOW },
    { TP_EBADMSG, EBADMSG }, { TP_EPROTO, EPROTO }, { TP_EMSGSIZE, EMSGSIZE },
    { TP_ENOTSUP, ENOTSUP }, { TP_ECONNRESET, ECONNRESET }, { TP_ENOTCONN, ENOTCONN },
    { TP_ETIMEDOUT, ETIMEDOUT }, { TP_ECONNREFUSED, ECONNREFUSED }, { TP_EHOSTDOWN, EHOSTDOWN },
    { TP_EHOSTUNREACH, EHOSTUNREACH }, { TP_ECANCELED, ECANCELED },
};

int32_t tp_errno_to_wire(int e)
{
    for (size_t i = 0; i < sizeof(errmap) / sizeof(errmap[0]); i++) {
        if (errmap[i].local == e) {
            return errmap[i].wire;
        }
    }
    if (e == EWOULDBLOCK) {
        return TP_EAGAIN;
    }
    return TP_EIO;
}

int tp_errno_from_wire(int32_t w)
{
    for (size_t i = 0; i < sizeof(errmap) / sizeof(errmap[0]); i++) {
        if (errmap[i].wire == w) {
            return errmap[i].local;
        }
    }
    return EIO;
}

static const struct {
    uint32_t wire;
    int      local;
} flagmap[] = {
    { TP_O_APPEND, O_APPEND }, { TP_O_NONBLOCK, O_NONBLOCK }, { TP_O_CREAT, O_CREAT },
    { TP_O_TRUNC, O_TRUNC }, { TP_O_EXCL, O_EXCL }, { TP_O_NOCTTY, O_NOCTTY },
    { TP_O_SYNC, O_SYNC }, { TP_O_DSYNC, O_DSYNC }, { TP_O_DIRECTORY, O_DIRECTORY },
};

uint32_t tp_oflag_to_wire(int oflag)
{
    uint32_t w;
    switch (oflag & O_ACCMODE) {
    case O_WRONLY: w = 1; break;
    case O_RDWR: w = 2; break;
    default: w = 0; break;
    }
    for (size_t i = 0; i < sizeof(flagmap) / sizeof(flagmap[0]); i++) {
        /* O_SYNC includes the O_DSYNC bit on some systems: require every bit of the flag. */
        if ((oflag & flagmap[i].local) == flagmap[i].local) {
            w |= flagmap[i].wire;
        }
    }
    return w;
}

int tp_oflag_from_wire(uint32_t w)
{
    int f;
    switch (w & TP_O_ACCMODE) {
    case 1: f = O_WRONLY; break;
    case 2: f = O_RDWR; break;
    default: f = O_RDONLY; break;
    }
    for (size_t i = 0; i < sizeof(flagmap) / sizeof(flagmap[0]); i++) {
        if ((w & flagmap[i].wire) != 0) {
            f |= flagmap[i].local;
        }
    }
    return f;
}

#define W_IFMT  0170000u
#define W_IFIFO 0010000u
#define W_IFCHR 0020000u
#define W_IFDIR 0040000u
#define W_IFBLK 0060000u
#define W_IFREG 0100000u
#define W_IFLNK 0120000u
#define W_IFSOCK 0140000u

uint32_t tp_mode_to_wire(unsigned m)
{
    uint32_t t = 0;
    mode_t mm = (mode_t)m;
    if (S_ISREG(mm)) t = W_IFREG;
    else if (S_ISDIR(mm)) t = W_IFDIR;
    else if (S_ISCHR(mm)) t = W_IFCHR;
    else if (S_ISBLK(mm)) t = W_IFBLK;
    else if (S_ISFIFO(mm)) t = W_IFIFO;
    else if (S_ISLNK(mm)) t = W_IFLNK;
    else if (S_ISSOCK(mm)) t = W_IFSOCK;
    return t | (uint32_t)(m & 07777u);
}

unsigned tp_mode_from_wire(uint32_t w)
{
    unsigned t = 0;
    switch (w & W_IFMT) {
    case W_IFREG: t = S_IFREG; break;
    case W_IFDIR: t = S_IFDIR; break;
    case W_IFCHR: t = S_IFCHR; break;
    case W_IFBLK: t = S_IFBLK; break;
    case W_IFIFO: t = S_IFIFO; break;
    case W_IFLNK: t = S_IFLNK; break;
    case W_IFSOCK: t = S_IFSOCK; break;
    default: t = 0; break;
    }
    return t | (unsigned)(w & 07777u);
}

const char *tp_type_name(uint8_t t)
{
    static const char *const names[] = { "?", "HELLO", "OPEN", "IO", "DEVCTL", "CLOSE",
                                         "CANCEL", "REPLY", "ERROR", "PING", "PONG" };
    return (t <= TP_PONG) ? names[t] : "?";
}

const char *tp_err_name(int e)
{
    switch (e) {
    case TP_OK: return "ok";
    case TP_ERR_SHORT: return "truncated message";
    case TP_ERR_MAGIC: return "bad magic";
    case TP_ERR_VERSION: return "unsupported protocol version";
    case TP_ERR_TYPE: return "unknown message type or operation";
    case TP_ERR_TOOBIG: return "length over the limit";
    case TP_ERR_TRAILING: return "trailing bytes after the message";
    case TP_ERR_PATH: return "illegal path";
    case TP_ERR_FIELD: return "illegal field value";
    case TP_ERR_SPACE: return "output buffer too small";
    default: return "unknown error";
    }
}
