/* SPDX-License-Identifier: Apache-2.0 */
/* Unit tests for the v1 wire protocol (src/tetherd/proto.c). */
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>

#include "proto.h"
#include "unit.h"

static uint8_t buf[TP_MAX_PAYLOAD + 64];

/* Every strict prefix of a valid payload must be rejected, and so must one extra byte. */
static void check_truncations(uint8_t type, const uint8_t *p, size_t n)
{
    struct tp_msg m;
    for (size_t k = 0; k < n; k++) {
        memset(&m, 0, sizeof(m));
        m.h.type = type;
        m.h.len = (uint32_t)k;
        CHECK(tp_dec_payload(&m, p, k) != TP_OK);
    }
    uint8_t *q = malloc(n + 1);
    CHECK(q != NULL);
    if (q == NULL) {
        return;
    }
    memcpy(q, p, n);
    q[n] = 0;
    memset(&m, 0, sizeof(m));
    m.h.type = type;
    m.h.len = (uint32_t)(n + 1);
    CHECK_EQ(tp_dec_payload(&m, q, n + 1), TP_ERR_TRAILING);
    free(q);
}

static int decode(uint8_t type, const uint8_t *p, size_t n, struct tp_msg *m)
{
    memset(m, 0, sizeof(*m));
    m->h.type = type;
    m->h.len = (uint32_t)n;
    return tp_dec_payload(m, p, n);
}

static void test_header(void)
{
    struct tp_hdr h = { TP_VERSION, TP_OPEN, TP_F_NONBLOCK, 10, 0x01020304u, 2000, 0x00000506u };
    uint8_t out[TP_HDR_LEN];
    CHECK_EQ(tp_hdr_encode(&h, out), TP_HDR_LEN);
    /* Golden bytes: big-endian, independent of the host layout. */
    static const uint8_t golden[TP_HDR_LEN] = { 'T', 'E', 'T', 'H', 1, 2, 1, 10, 1, 2, 3, 4,
                                                0, 0, 0x07, 0xd0, 0, 0, 5, 6 };
    CHECK(memcmp(out, golden, TP_HDR_LEN) == 0);
    struct tp_hdr d;
    CHECK_EQ(tp_hdr_decode(out, TP_HDR_LEN, TP_MAX_PAYLOAD, &d), TP_OK);
    CHECK(d.type == TP_OPEN && d.flags == TP_F_NONBLOCK && d.prio == 10 && d.id == 0x01020304u &&
          d.deadline_ms == 2000 && d.len == 0x506);
    CHECK_EQ(tp_hdr_decode(out, TP_HDR_LEN - 1, TP_MAX_PAYLOAD, &d), TP_ERR_SHORT);
    /* The policy limit is enforced by the header decoder. */
    CHECK_EQ(tp_hdr_decode(out, TP_HDR_LEN, 0x505, &d), TP_ERR_TOOBIG);
    uint8_t bad[TP_HDR_LEN];
    memcpy(bad, out, sizeof(bad));
    bad[0] = 'X';
    CHECK_EQ(tp_hdr_decode(bad, TP_HDR_LEN, TP_MAX_PAYLOAD, &d), TP_ERR_MAGIC);
    memcpy(bad, out, sizeof(bad));
    bad[4] = 2;
    CHECK_EQ(tp_hdr_decode(bad, TP_HDR_LEN, TP_MAX_PAYLOAD, &d), TP_ERR_VERSION);
    memcpy(bad, out, sizeof(bad));
    bad[5] = 0;
    CHECK_EQ(tp_hdr_decode(bad, TP_HDR_LEN, TP_MAX_PAYLOAD, &d), TP_ERR_TYPE);
    bad[5] = 11;
    CHECK_EQ(tp_hdr_decode(bad, TP_HDR_LEN, TP_MAX_PAYLOAD, &d), TP_ERR_TYPE);
    memcpy(bad, out, sizeof(bad));
    bad[6] = 0x80;
    CHECK_EQ(tp_hdr_decode(bad, TP_HDR_LEN, TP_MAX_PAYLOAD, &d), TP_ERR_FIELD);
    /* Length 0xffffffff must not wrap anything: rejected against the absolute maximum. */
    memcpy(bad, out, sizeof(bad));
    bad[16] = bad[17] = bad[18] = bad[19] = 0xff;
    CHECK_EQ(tp_hdr_decode(bad, TP_HDR_LEN, 0xffffffffu, &d), TP_ERR_TOOBIG);
    h.type = 0;
    CHECK_EQ(tp_hdr_encode(&h, out), TP_ERR_FIELD);
}

static void test_paths(void)
{
    CHECK(tp_path_ok("/", 1));
    CHECK(tp_path_ok("/dev/ser1", 9));
    CHECK(tp_path_ok("/a/.hidden/..x", 14));
    CHECK(!tp_path_ok("", 0));
    CHECK(!tp_path_ok("dev/ser1", 8));
    CHECK(!tp_path_ok("/dev/", 5));
    CHECK(!tp_path_ok("/dev//ser1", 10));
    CHECK(!tp_path_ok("/dev/./ser1", 11));
    CHECK(!tp_path_ok("/dev/../etc/passwd", 18));
    CHECK(!tp_path_ok("/..", 3));
    CHECK(!tp_path_ok("/dev/ser1\0x", 11));
    char longp[TP_MAX_PATH + 2];
    longp[0] = '/';
    memset(longp + 1, 'a', sizeof(longp) - 1);
    CHECK(tp_path_ok(longp, TP_MAX_PATH));
    CHECK(!tp_path_ok(longp, TP_MAX_PATH + 1));
}

static void test_open(void)
{
    struct tp_open o = { TP_O_ACCMODE & 2u, 0644, 9, "/dev/ser1" };
    int n = tp_enc_open(&o, buf, sizeof(buf));
    CHECK_EQ(n, 4 + 4 + 2 + 9);
    static const uint8_t golden[] = { 0, 0, 0, 2, 0, 0, 0x01, 0xa4, 0, 9, '/', 'd', 'e', 'v', '/', 's', 'e', 'r', '1' };
    CHECK(n == (int)sizeof(golden) && memcmp(buf, golden, sizeof(golden)) == 0);
    struct tp_msg m;
    CHECK_EQ(decode(TP_OPEN, buf, (size_t)n, &m), TP_OK);
    CHECK(m.u.open.oflag == 2 && m.u.open.mode == 0644 && m.u.open.path_len == 9 &&
          memcmp(m.u.open.path, "/dev/ser1", 9) == 0);
    check_truncations(TP_OPEN, buf, (size_t)n);
    /* Path that escapes with '..' is rejected by the decoder, before any policy check. */
    uint8_t evil[] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 13, '/', 'd', 'e', 'v', '/', '.', '.', '/', 'e', 't', 'c', '/', 'x' };
    CHECK_EQ(decode(TP_OPEN, evil, sizeof(evil), &m), TP_ERR_PATH);
    /* Access mode 3 and unknown flag bits are refused. */
    uint8_t acc3[sizeof(golden)];
    memcpy(acc3, golden, sizeof(golden));
    acc3[3] = 3;
    CHECK_EQ(decode(TP_OPEN, acc3, sizeof(acc3), &m), TP_ERR_FIELD);
    acc3[3] = 0;
    acc3[1] = 0x01; /* bit 16: not a TP_O_* flag */
    CHECK_EQ(decode(TP_OPEN, acc3, sizeof(acc3), &m), TP_ERR_FIELD);
    /* Mode beyond 07777 refused. */
    uint8_t m2[sizeof(golden)];
    memcpy(m2, golden, sizeof(golden));
    m2[6] = 0x10;
    CHECK_EQ(decode(TP_OPEN, m2, sizeof(m2), &m), TP_ERR_FIELD);
    /* path_len larger than the bytes present: truncated, never read past the end. */
    uint8_t lie[] = { 0, 0, 0, 0, 0, 0, 0, 0, 0x04, 0x00, '/', 'x' }; /* 1024 > TP_MAX_PATH */
    CHECK_EQ(decode(TP_OPEN, lie, sizeof(lie), &m), TP_ERR_TOOBIG);
    lie[8] = 0;
    lie[9] = 200;
    CHECK_EQ(decode(TP_OPEN, lie, sizeof(lie), &m), TP_ERR_SHORT);
    o.path = "relative";
    o.path_len = 8;
    CHECK_EQ(tp_enc_open(&o, buf, sizeof(buf)), TP_ERR_FIELD);
}

static void test_io(void)
{
    struct tp_msg m;
    struct tp_io r = { 7, TP_IO_READ, 0, 4096, 0, 0, NULL };
    int n = tp_enc_io(&r, buf, sizeof(buf));
    CHECK_EQ(n, 24);
    CHECK_EQ(decode(TP_IO, buf, (size_t)n, &m), TP_OK);
    CHECK(m.u.io.handle == 7 && m.u.io.op == TP_IO_READ && m.u.io.count == 4096);
    check_truncations(TP_IO, buf, (size_t)n);

    static const uint8_t data[5] = { 1, 2, 3, 4, 5 };
    struct tp_io w = { 7, TP_IO_WRITE, 0, 0, 0, 5, data };
    n = tp_enc_io(&w, buf, sizeof(buf));
    CHECK_EQ(n, 29);
    CHECK_EQ(decode(TP_IO, buf, (size_t)n, &m), TP_OK);
    CHECK(m.u.io.data_len == 5 && memcmp(m.u.io.data, data, 5) == 0);
    check_truncations(TP_IO, buf, (size_t)n);

    struct tp_io s = { 7, TP_IO_LSEEK, 2, 0, -12345678901LL, 0, NULL };
    n = tp_enc_io(&s, buf, sizeof(buf));
    CHECK_EQ(decode(TP_IO, buf, (size_t)n, &m), TP_OK);
    CHECK(m.u.io.offset == -12345678901LL && m.u.io.whence == 2);
    buf[5] = 3; /* whence 3 */
    CHECK_EQ(decode(TP_IO, buf, (size_t)n, &m), TP_ERR_FIELD);

    struct tp_io sp = { 0, TP_IO_STATPATH, 0, 0, 0, 8, (const uint8_t *)"/dev/zer" };
    n = tp_enc_io(&sp, buf, sizeof(buf));
    CHECK_EQ(decode(TP_IO, buf, (size_t)n, &m), TP_OK);
    buf[3] = 1; /* STATPATH with a handle */
    CHECK_EQ(decode(TP_IO, buf, (size_t)n, &m), TP_ERR_FIELD);

    /* Illegal combinations. */
    struct tp_io bad = { 0, TP_IO_READ, 0, 10, 0, 0, NULL };
    CHECK_EQ(tp_enc_io(&bad, buf, sizeof(buf)), TP_ERR_FIELD); /* handle 0 */
    bad.handle = 1;
    bad.count = TP_MAX_DATA + 1;
    CHECK_EQ(tp_enc_io(&bad, buf, sizeof(buf)), TP_ERR_FIELD);
    bad.count = 0;
    CHECK_EQ(tp_enc_io(&bad, buf, sizeof(buf)), TP_ERR_FIELD);
    bad.op = 9;
    CHECK_EQ(tp_enc_io(&bad, buf, sizeof(buf)), TP_ERR_FIELD);
    /* Unknown op on the wire. */
    n = tp_enc_io(&r, buf, sizeof(buf));
    buf[4] = 0;
    CHECK_EQ(decode(TP_IO, buf, (size_t)n, &m), TP_ERR_TYPE);
    buf[4] = TP_IO_READ;
    buf[6] = 1; /* reserved */
    CHECK_EQ(decode(TP_IO, buf, (size_t)n, &m), TP_ERR_FIELD);
    /* data_len over the limit: rejected before looking at the data. */
    n = tp_enc_io(&w, buf, sizeof(buf));
    buf[20] = 0x7f;
    CHECK_EQ(decode(TP_IO, buf, (size_t)n, &m), TP_ERR_TOOBIG);
    /* Encoder refuses an output buffer that is too small. */
    CHECK_EQ(tp_enc_io(&w, buf, 28), TP_ERR_SPACE);
}

/* PREAD (M9.2): a positional read for read-ahead on regular files: count like READ, offset >= 0, the fd
 * position is not used or moved; the reply is a READ reply (status = byte count). */
static void test_pread(void)
{
    struct tp_msg m;
    struct tp_io r = { 7, TP_IO_PREAD, 0, 65536, 131072, 0, NULL };
    int n = tp_enc_io(&r, buf, sizeof(buf));
    CHECK_EQ(n, 24);
    CHECK_EQ(decode(TP_IO, buf, (size_t)n, &m), TP_OK);
    CHECK(m.u.io.handle == 7 && m.u.io.op == TP_IO_PREAD && m.u.io.count == 65536 && m.u.io.offset == 131072);
    check_truncations(TP_IO, buf, (size_t)n);
    r.offset = 0x7fffffffffffffffLL; /* any offset >= 0 is legal; past EOF the exporter returns 0 bytes */
    CHECK(tp_enc_io(&r, buf, sizeof(buf)) == 24);

    struct tp_io bad = r;
    bad.offset = -1;
    CHECK_EQ(tp_enc_io(&bad, buf, sizeof(buf)), TP_ERR_FIELD);
    bad = r;
    bad.count = 0;
    CHECK_EQ(tp_enc_io(&bad, buf, sizeof(buf)), TP_ERR_FIELD);
    bad.count = TP_MAX_DATA + 1;
    CHECK_EQ(tp_enc_io(&bad, buf, sizeof(buf)), TP_ERR_FIELD);
    bad = r;
    bad.handle = 0;
    CHECK_EQ(tp_enc_io(&bad, buf, sizeof(buf)), TP_ERR_FIELD);
    bad = r;
    bad.whence = 1;
    CHECK_EQ(tp_enc_io(&bad, buf, sizeof(buf)), TP_ERR_FIELD);
    static const uint8_t d1[1] = { 1 };
    bad = r;
    bad.data_len = 1;
    bad.data = d1;
    CHECK_EQ(tp_enc_io(&bad, buf, sizeof(buf)), TP_ERR_FIELD);

    /* On the wire: a negative offset, a whence and data are refused. */
    r.offset = 5;
    n = tp_enc_io(&r, buf, sizeof(buf));
    buf[12] = 0x80; /* offset's top byte: negative */
    CHECK_EQ(decode(TP_IO, buf, (size_t)n, &m), TP_ERR_FIELD);
    n = tp_enc_io(&r, buf, sizeof(buf));
    buf[5] = 1;
    CHECK_EQ(decode(TP_IO, buf, (size_t)n, &m), TP_ERR_FIELD);
    /* The op after PREAD is unknown. */
    n = tp_enc_io(&r, buf, sizeof(buf));
    buf[4] = TP_IO_PREAD + 1;
    CHECK_EQ(decode(TP_IO, buf, (size_t)n, &m), TP_ERR_TYPE);

    /* OPEN reply flags: TP_OPEN_STATELESS (1) and TP_OPEN_REGULAR (2); any other bit is refused. */
    struct tp_reply o, od;
    memset(&o, 0, sizeof(o));
    o.handle = 9;
    o.status = TP_OPEN_STATELESS | TP_OPEN_REGULAR;
    n = tp_enc_reply(TP_OPEN, 0, &o, buf, sizeof(buf));
    CHECK_EQ(tp_dec_reply(TP_OPEN, 0, buf, (size_t)n, &od), TP_OK);
    CHECK(od.status == 3 && od.handle == 9);
    o.status = 4;
    CHECK_EQ(tp_enc_reply(TP_OPEN, 0, &o, buf, sizeof(buf)), TP_ERR_FIELD);
    o.status = 0;
    n = tp_enc_reply(TP_OPEN, 0, &o, buf, sizeof(buf));
    buf[3] = 4;
    CHECK_EQ(tp_dec_reply(TP_OPEN, 0, buf, (size_t)n, &od), TP_ERR_FIELD);

    /* Reply: like READ, the status must equal the data length. */
    struct tp_reply rep, d;
    memset(&rep, 0, sizeof(rep));
    static const uint8_t data[3] = { 'x', 'y', 'z' };
    rep.status = 3;
    rep.data = data;
    rep.data_len = 3;
    n = tp_enc_reply(TP_IO, TP_IO_PREAD, &rep, buf, sizeof(buf));
    CHECK_EQ(tp_dec_reply(TP_IO, TP_IO_PREAD, buf, (size_t)n, &d), TP_OK);
    CHECK(d.data_len == 3 && memcmp(d.data, "xyz", 3) == 0);
    buf[3] = 2;
    CHECK_EQ(tp_dec_reply(TP_IO, TP_IO_PREAD, buf, (size_t)n, &d), TP_ERR_FIELD);
    rep.status = -TP_ESPIPE; /* not a regular file */
    n = tp_enc_reply(TP_IO, TP_IO_PREAD, &rep, buf, sizeof(buf));
    CHECK_EQ(tp_dec_reply(TP_IO, TP_IO_PREAD, buf, (size_t)n, &d), TP_OK);
    CHECK_EQ(d.status, -TP_ESPIPE);
}

/* POLL (M7.3): count = wanted conditions (IN, OUT, PRI), reply status = conditions met (+ ERR, HUP). */
static void test_poll(void)
{
    struct tp_msg m;
    struct tp_io q = { 7, TP_IO_POLL, 0, TP_POLL_IN | TP_POLL_OUT, 0, 0, NULL };
    int n = tp_enc_io(&q, buf, sizeof(buf));
    CHECK_EQ(n, 24);
    CHECK_EQ(decode(TP_IO, buf, (size_t)n, &m), TP_OK);
    CHECK(m.u.io.handle == 7 && m.u.io.op == TP_IO_POLL && m.u.io.count == (TP_POLL_IN | TP_POLL_OUT));
    check_truncations(TP_IO, buf, (size_t)n);
    buf[11] = 0; /* no condition asked for */
    CHECK_EQ(decode(TP_IO, buf, (size_t)n, &m), TP_ERR_FIELD);
    buf[11] = TP_POLL_ERR; /* ERR and HUP are reported, never asked for */
    CHECK_EQ(decode(TP_IO, buf, (size_t)n, &m), TP_ERR_FIELD);
    struct tp_io bad = q;
    bad.handle = 0;
    CHECK_EQ(tp_enc_io(&bad, buf, sizeof(buf)), TP_ERR_FIELD);
    bad = q;
    bad.count = 0x100;
    CHECK_EQ(tp_enc_io(&bad, buf, sizeof(buf)), TP_ERR_FIELD);
    bad = q;
    bad.data_len = 1;
    bad.data = (const uint8_t *)"x";
    CHECK_EQ(tp_enc_io(&bad, buf, sizeof(buf)), TP_ERR_FIELD);

    /* Reply: status only, a subset of the five condition bits (0 = nothing met before the wait ended). */
    struct tp_reply r, d;
    memset(&r, 0, sizeof(r));
    r.status = TP_POLL_IN | TP_POLL_HUP;
    n = tp_enc_reply(TP_IO, TP_IO_POLL, &r, buf, sizeof(buf));
    CHECK_EQ(n, 4);
    CHECK_EQ(tp_dec_reply(TP_IO, TP_IO_POLL, buf, (size_t)n, &d), TP_OK);
    CHECK_EQ(d.status, TP_POLL_IN | TP_POLL_HUP);
    r.status = 0;
    n = tp_enc_reply(TP_IO, TP_IO_POLL, &r, buf, sizeof(buf));
    CHECK_EQ(tp_dec_reply(TP_IO, TP_IO_POLL, buf, (size_t)n, &d), TP_OK);
    CHECK_EQ(d.status, 0);
    r.status = 0x20; /* unknown condition bit */
    CHECK_EQ(tp_enc_reply(TP_IO, TP_IO_POLL, &r, buf, sizeof(buf)), TP_ERR_FIELD);
    buf[3] = 0x20;
    CHECK_EQ(tp_dec_reply(TP_IO, TP_IO_POLL, buf, 4, &d), TP_ERR_FIELD);
    r.status = -TP_EBADF; /* errors as for every request */
    n = tp_enc_reply(TP_IO, TP_IO_POLL, &r, buf, sizeof(buf));
    CHECK_EQ(tp_dec_reply(TP_IO, TP_IO_POLL, buf, (size_t)n, &d), TP_OK);
    CHECK_EQ(d.status, -TP_EBADF);
    buf[n] = 0;
    CHECK_EQ(tp_dec_reply(TP_IO, TP_IO_POLL, buf, (size_t)n + 1, &d), TP_ERR_TRAILING);
}

static void test_devctl_close_cancel_ping_error(void)
{
    struct tp_msg m;
    static const uint8_t in[3] = { 9, 8, 7 };
    struct tp_devctl d = { 3, 0xc0040501u, 128, 3, in };
    int n = tp_enc_devctl(&d, buf, sizeof(buf));
    CHECK_EQ(n, 19);
    CHECK_EQ(decode(TP_DEVCTL, buf, (size_t)n, &m), TP_OK);
    CHECK(m.u.devctl.dcmd == 0xc0040501u && m.u.devctl.out_max == 128 && m.u.devctl.data_len == 3);
    check_truncations(TP_DEVCTL, buf, (size_t)n);
    d.data_len = TP_MAX_DEVCTL + 1;
    CHECK_EQ(tp_enc_devctl(&d, buf, sizeof(buf)), TP_ERR_FIELD);
    d.data_len = 0;
    d.out_max = TP_MAX_DEVCTL + 1;
    CHECK_EQ(tp_enc_devctl(&d, buf, sizeof(buf)), TP_ERR_FIELD);

    n = tp_enc_u32(42, buf, sizeof(buf));
    CHECK_EQ(decode(TP_CLOSE, buf, (size_t)n, &m), TP_OK);
    CHECK_EQ(m.u.close_handle, 42);
    n = tp_enc_u32(0, buf, sizeof(buf));
    CHECK_EQ(decode(TP_CLOSE, buf, (size_t)n, &m), TP_ERR_FIELD);
    CHECK_EQ(decode(TP_CANCEL, buf, (size_t)n, &m), TP_OK);
    n = tp_enc_u64(0x0102030405060708ull, buf, sizeof(buf));
    CHECK_EQ(decode(TP_PING, buf, (size_t)n, &m), TP_OK);
    CHECK(m.u.ping_stamp == 0x0102030405060708ull && buf[0] == 1 && buf[7] == 8);
    check_truncations(TP_PONG, buf, (size_t)n);

    struct tp_error e = { TP_EACCES, 6, "denied" };
    n = tp_enc_error(&e, buf, sizeof(buf));
    CHECK_EQ(decode(TP_ERROR, buf, (size_t)n, &m), TP_OK);
    CHECK(m.u.error.err == TP_EACCES && m.u.error.text_len == 6);
    check_truncations(TP_ERROR, buf, (size_t)n);
    buf[7] = '\0';
    CHECK_EQ(decode(TP_ERROR, buf, (size_t)n, &m), TP_ERR_FIELD);
    CHECK_EQ(decode(TP_REPLY, buf, (size_t)n, &m), TP_ERR_TYPE);
}

static void test_hello(void)
{
    struct tp_msg m;
    struct tp_hello h = { 1, 1, 4, "qnxa" };
    int n = tp_enc_hello(&h, buf, sizeof(buf));
    CHECK_EQ(decode(TP_HELLO, buf, (size_t)n, &m), TP_OK);
    CHECK(m.u.hello.name_len == 4 && memcmp(m.u.hello.name, "qnxa", 4) == 0);
    check_truncations(TP_HELLO, buf, (size_t)n);
    buf[6] = ' ';
    CHECK_EQ(decode(TP_HELLO, buf, (size_t)n, &m), TP_ERR_FIELD);
    h.name = "a/b";
    h.name_len = 3;
    CHECK_EQ(tp_enc_hello(&h, buf, sizeof(buf)), TP_ERR_FIELD);
}

static void test_replies(void)
{
    struct tp_reply r, d;
    memset(&r, 0, sizeof(r));
    r.status = 3; /* TP_OPEN_STATELESS | TP_OPEN_REGULAR */
    r.handle = 77;
    int n = tp_enc_reply(TP_OPEN, 0, &r, buf, sizeof(buf));
    CHECK_EQ(n, 8);
    CHECK_EQ(tp_dec_reply(TP_OPEN, 0, buf, (size_t)n, &d), TP_OK);
    CHECK(d.status == 3 && d.handle == 77);
    CHECK_EQ(tp_dec_reply(TP_OPEN, 0, buf, (size_t)n - 1, &d), TP_ERR_SHORT);

    r.status = -TP_ETIMEDOUT;
    n = tp_enc_reply(TP_OPEN, 0, &r, buf, sizeof(buf));
    CHECK_EQ(n, 4);
    CHECK_EQ(tp_dec_reply(TP_OPEN, 0, buf, (size_t)n, &d), TP_OK);
    CHECK_EQ(d.status, -TP_ETIMEDOUT);

    static const uint8_t data[4] = { 'a', 'b', 'c', 'd' };
    memset(&r, 0, sizeof(r));
    r.status = 4;
    r.data = data;
    r.data_len = 4;
    n = tp_enc_reply(TP_IO, TP_IO_READ, &r, buf, sizeof(buf));
    CHECK_EQ(tp_dec_reply(TP_IO, TP_IO_READ, buf, (size_t)n, &d), TP_OK);
    CHECK(d.data_len == 4 && memcmp(d.data, "abcd", 4) == 0);
    buf[3] = 3; /* status disagrees with data length */
    CHECK_EQ(tp_dec_reply(TP_IO, TP_IO_READ, buf, (size_t)n, &d), TP_ERR_FIELD);

    memset(&r, 0, sizeof(r));
    r.status = 0;
    r.st.mode = 0020666;
    r.st.size = 0x123456789ull;
    r.st.mtime_s = -1;
    r.st.mtime_ns = 999999999;
    r.st.rdev = 0x0106;
    n = tp_enc_reply(TP_IO, TP_IO_FSTAT, &r, buf, sizeof(buf));
    CHECK_EQ(n, 4 + (int)TP_STAT_LEN);
    CHECK_EQ(tp_dec_reply(TP_IO, TP_IO_FSTAT, buf, (size_t)n, &d), TP_OK);
    CHECK(d.st.mode == 0020666 && d.st.size == 0x123456789ull && d.st.mtime_s == -1 &&
          d.st.mtime_ns == 999999999 && d.st.rdev == 0x0106);
    r.st.ctime_ns = 1000000000u;
    CHECK_EQ(tp_enc_reply(TP_IO, TP_IO_FSTAT, &r, buf, sizeof(buf)), TP_ERR_FIELD);

    memset(&r, 0, sizeof(r));
    r.status = 0;
    r.ret_val = -3;
    r.data = data;
    r.data_len = 2;
    n = tp_enc_reply(TP_DEVCTL, 0, &r, buf, sizeof(buf));
    CHECK_EQ(tp_dec_reply(TP_DEVCTL, 0, buf, (size_t)n, &d), TP_OK);
    CHECK(d.ret_val == -3 && d.data_len == 2);
    CHECK_EQ(tp_dec_reply(TP_DEVCTL, 0, buf, (size_t)n + 1, &d), TP_ERR_TRAILING);

    memset(&r, 0, sizeof(r));
    r.status = -1 * TP_EIO;
    r.offset = 99;
    n = tp_enc_reply(TP_IO, TP_IO_LSEEK, &r, buf, sizeof(buf));
    CHECK_EQ(n, 4); /* errors carry no body */
    r.status = 0;
    n = tp_enc_reply(TP_IO, TP_IO_LSEEK, &r, buf, sizeof(buf));
    CHECK_EQ(tp_dec_reply(TP_IO, TP_IO_LSEEK, buf, (size_t)n, &d), TP_OK);
    CHECK_EQ(d.offset, 99);

    memset(&r, 0, sizeof(r));
    r.status = 1;
    r.data = (const uint8_t *)"nodeb";
    r.data_len = 5;
    n = tp_enc_reply(TP_HELLO, 0, &r, buf, sizeof(buf));
    CHECK_EQ(tp_dec_reply(TP_HELLO, 0, buf, (size_t)n, &d), TP_OK);
    CHECK(d.status == 1 && d.data_len == 5);
    CHECK_EQ(tp_dec_reply(TP_PING, 0, buf, (size_t)n, &d), TP_ERR_TYPE);
}

static void test_dirents(void)
{
    uint8_t d[64];
    int used = tp_dirent_put(d, sizeof(d), 0, 5, "zero", 4);
    CHECK_EQ(used, 14);
    used = tp_dirent_put(d, sizeof(d), (size_t)used, 6, "null", 4);
    CHECK_EQ(used, 28);
    CHECK_EQ(tp_dirent_put(d, sizeof(d), (size_t)used, 7, "a/b", 3), TP_ERR_FIELD);
    CHECK_EQ(tp_dirent_put(d, 30, (size_t)used, 7, "abc", 3), TP_ERR_SPACE);
    size_t pos = 0;
    uint64_t ino;
    const char *name;
    uint16_t nl;
    CHECK_EQ(tp_dirent_next(d, (size_t)used, &pos, &ino, &name, &nl), 1);
    CHECK(ino == 5 && nl == 4 && memcmp(name, "zero", 4) == 0);
    CHECK_EQ(tp_dirent_next(d, (size_t)used, &pos, &ino, &name, &nl), 1);
    CHECK_EQ(tp_dirent_next(d, (size_t)used, &pos, &ino, &name, &nl), 0);
    pos = 0;
    CHECK_EQ(tp_dirent_next(d, 20, &pos, &ino, &name, &nl), 1);
    CHECK(tp_dirent_next(d, 20, &pos, &ino, &name, &nl) < 0); /* truncated second entry */
}

static void test_maps(void)
{
    static const int errs[] = { EPERM, ENOENT, EINTR, EIO, EACCES, EAGAIN, ENOSYS, ETIMEDOUT,
                                ENOTCONN, EHOSTDOWN, E2BIG, EISDIR, ENOTDIR, ECONNRESET, EBADF };
    for (size_t i = 0; i < sizeof(errs) / sizeof(errs[0]); i++) {
        CHECK_EQ(tp_errno_from_wire(tp_errno_to_wire(errs[i])), errs[i]);
    }
    CHECK_EQ(tp_errno_to_wire(ETIMEDOUT), TP_ETIMEDOUT); /* fixed wire values, not host errno */
    CHECK_EQ(tp_errno_to_wire(99999), TP_EIO);
    CHECK_EQ(tp_errno_from_wire(9999), EIO);

    static const int flags[] = { O_RDONLY, O_WRONLY, O_RDWR | O_CREAT | O_TRUNC, O_WRONLY | O_APPEND,
                                 O_RDONLY | O_NONBLOCK, O_RDONLY | O_DIRECTORY, O_RDWR | O_EXCL | O_CREAT };
    for (size_t i = 0; i < sizeof(flags) / sizeof(flags[0]); i++) {
        CHECK_EQ(tp_oflag_from_wire(tp_oflag_to_wire(flags[i])), flags[i]);
    }
    CHECK_EQ(tp_oflag_to_wire(O_RDWR | O_CREAT), 2u | TP_O_CREAT);
    CHECK_EQ(tp_mode_to_wire(S_IFCHR | 0666), 0020666u);
    CHECK_EQ(tp_mode_to_wire(S_IFDIR | 0755), 0040755u);
    CHECK_EQ(tp_mode_from_wire(0100644u), (unsigned)(S_IFREG | 0644));
    CHECK_EQ(tp_mode_from_wire(0010600u), (unsigned)(S_IFIFO | 0600));
    CHECK(strcmp(tp_type_name(TP_DEVCTL), "DEVCTL") == 0 && strcmp(tp_type_name(200), "?") == 0);
}

int main(void)
{
    test_header();
    test_paths();
    test_open();
    test_io();
    test_pread();
    test_poll();
    test_devctl_close_cancel_ping_error();
    test_hello();
    test_replies();
    test_dirents();
    test_maps();
    return unit_done("test_proto");
}
