/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Wire-format layout independence (M7.1). The bytes of every message type are written out by hand from
 * docs/PROTOCOL.md, not produced by this machine, and the test checks that:
 *   1. the encoder produces exactly those bytes even when the C structs it reads are filled with junk
 *      first (padding and unused fields never reach the wire);
 *   2. the decoder reads them back to the same field values from every start offset 0..7, so it makes
 *      no alignment assumption (built with UBSan on the host, which traps misaligned loads);
 *   3. sizes are the documented ones (header 20, stat 96, ...), not sizeof() of any struct.
 * Because the expected bytes are fixed big-endian constants, a node of any word size or byte order
 * that passes this test speaks the same protocol. Built for the host (gcc, x86_64), and with qcc for
 * QNX x86_64 (run on node A) and QNX aarch64 (compiled and linked: no aarch64 target, QEMU only).
 */
#include "proto.h"
#include "unit.h"

#include <stdint.h>
#include <string.h>

#define JUNK 0xa5

/* Copy g into a buffer at offset off (0..7) and return a pointer to it. */
static uint8_t pool[512 + 8];
static const uint8_t *at(const uint8_t *g, size_t n, size_t off)
{
    memset(pool, JUNK, sizeof(pool));
    memcpy(pool + off, g, n);
    return pool + off;
}

static int same(const uint8_t *a, int n, const uint8_t *g, size_t gn)
{
    return n == (int)gn && memcmp(a, g, gn) == 0;
}

/* ---- header ---- */
static const uint8_t g_hdr[] = {
    0x54, 0x45, 0x54, 0x48,  /* magic "TETH" */
    0x01, 0x03, 0x01, 0x3f,  /* version 1, type IO, flags NONBLOCK, prio 63 */
    0xde, 0xad, 0xbe, 0xef,  /* id */
    0x00, 0x00, 0x07, 0xd0,  /* deadline 2000 ms */
    0x00, 0x00, 0x00, 0x18   /* len 24 */
};

static void test_header(void)
{
    struct tp_hdr h;
    memset(&h, JUNK, sizeof(h));
    h.version = 1;
    h.type = TP_IO;
    h.flags = TP_F_NONBLOCK;
    h.prio = 63;
    h.id = 0xdeadbeefu;
    h.deadline_ms = 2000;
    h.len = 24;
    uint8_t out[TP_HDR_LEN];
    CHECK_EQ(TP_HDR_LEN, sizeof(g_hdr));
    CHECK_EQ(tp_hdr_encode(&h, out), (int)sizeof(g_hdr));
    CHECK(memcmp(out, g_hdr, sizeof(g_hdr)) == 0);
    for (size_t off = 0; off < 8; off++) {
        struct tp_hdr d;
        memset(&d, 0, sizeof(d));
        CHECK_EQ(tp_hdr_decode(at(g_hdr, sizeof(g_hdr), off), sizeof(g_hdr), TP_MAX_PAYLOAD, &d), TP_OK);
        CHECK(d.version == 1 && d.type == TP_IO && d.flags == TP_F_NONBLOCK && d.prio == 63);
        CHECK(d.id == 0xdeadbeefu && d.deadline_ms == 2000 && d.len == 24);
    }
}

/* Decode payload g of the given type at every offset; the caller checks the fields in m. */
static int dec_at(uint8_t type, const uint8_t *g, size_t n, size_t off, struct tp_msg *m)
{
    memset(m, 0, sizeof(*m));
    m->h.version = 1;
    m->h.type = type;
    m->h.len = (uint32_t)n;
    return tp_dec_payload(m, at(g, n, off), n);
}

/* ---- requests and control messages ---- */
static const uint8_t g_hello[] = { 0x00, 0x01, 0x00, 0x01, 0x00, 0x06, 'n', 'o', 'd', 'e', '-', 'b' };
static const uint8_t g_open[] = {
    0x00, 0x00, 0x01, 0x02,  /* oflag RDWR | CREAT */
    0x00, 0x00, 0x01, 0xa4,  /* mode 0644 */
    0x00, 0x06, '/', 'd', 'e', 'v', '/', 'x'
};
static const uint8_t g_read[] = {
    0x01, 0x02, 0x03, 0x04,  /* handle */
    0x01, 0x00, 0x00, 0x00,  /* op READ, whence 0, reserved */
    0x00, 0x01, 0x00, 0x00,  /* count 65536 */
    0, 0, 0, 0, 0, 0, 0, 0,  /* offset 0 */
    0x00, 0x00, 0x00, 0x00   /* data_len 0 */
};
static const uint8_t g_lseek[] = {
    0x00, 0x00, 0x00, 0x07, 0x03, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xfe,  /* offset -2 (two's complement) */
    0x00, 0x00, 0x00, 0x00
};
static const uint8_t g_write[] = {
    0x00, 0x00, 0x00, 0x07, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0, 0, 0, 0, 0, 0, 0, 0,
    0x00, 0x00, 0x00, 0x03, 'a', 'b', 'c'
};
static const uint8_t g_statpath[] = {
    0x00, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0, 0, 0, 0, 0, 0, 0, 0,
    0x00, 0x00, 0x00, 0x02, '/', 'd'
};
static const uint8_t g_poll[] = {
    0x00, 0x00, 0x00, 0x04, 0x07, 0x00, 0x00, 0x00,  /* handle 4, op POLL, whence, reserved */
    0x00, 0x00, 0x00, 0x03,                          /* count: IN | OUT wanted */
    0, 0, 0, 0, 0, 0, 0, 0,                          /* offset */
    0x00, 0x00, 0x00, 0x00                           /* no data */
};
static const uint8_t g_pread[] = {
    0x00, 0x00, 0x00, 0x05, 0x08, 0x00, 0x00, 0x00,  /* handle 5, op PREAD, whence, reserved */
    0x00, 0x01, 0x00, 0x00,                          /* count 65536 */
    0x00, 0x00, 0x00, 0x01, 0x00, 0x02, 0x00, 0x00,  /* offset 0x100020000 (past 4 GiB) */
    0x00, 0x00, 0x00, 0x00                           /* no data */
};
static const uint8_t g_devctl[] = {
    0x00, 0x00, 0x00, 0x09,  /* handle */
    0xc0, 0x08, 0x04, 0x01,  /* dcmd */
    0x00, 0x00, 0x00, 0x08,  /* out_max */
    0x00, 0x00, 0x00, 0x02, 0xaa, 0xbb
};
static const uint8_t g_u32[] = { 0x0a, 0x0b, 0x0c, 0x0d };
static const uint8_t g_ping[] = { 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08 };
static const uint8_t g_error[] = { 0x00, 0x00, 0x00, 0x6e, 0x00, 0x04, 'b', 'u', 's', 'y' };

static void test_requests(void)
{
    uint8_t out[256];
    struct tp_msg m;

    struct tp_hello he;
    memset(&he, JUNK, sizeof(he));
    he.proto_min = 1;
    he.proto_max = 1;
    he.name_len = 6;
    he.name = "node-b";
    CHECK(same(out, tp_enc_hello(&he, out, sizeof(out)), g_hello, sizeof(g_hello)));

    struct tp_open op;
    memset(&op, JUNK, sizeof(op));
    op.oflag = 0x0102;
    op.mode = 0644;
    op.path_len = 6;
    op.path = "/dev/x";
    CHECK(same(out, tp_enc_open(&op, out, sizeof(out)), g_open, sizeof(g_open)));

    struct tp_io io;
    memset(&io, JUNK, sizeof(io));
    io.handle = 0x01020304u;
    io.op = TP_IO_READ;
    io.whence = 0;
    io.count = 65536;
    io.offset = 0;
    io.data_len = 0;
    io.data = NULL;
    CHECK(same(out, tp_enc_io(&io, out, sizeof(out)), g_read, sizeof(g_read)));

    memset(&io, JUNK, sizeof(io));
    io.handle = 7;
    io.op = TP_IO_LSEEK;
    io.whence = 2;
    io.count = 0;
    io.offset = -2;
    io.data_len = 0;
    io.data = NULL;
    CHECK(same(out, tp_enc_io(&io, out, sizeof(out)), g_lseek, sizeof(g_lseek)));

    memset(&io, JUNK, sizeof(io));
    io.handle = 7;
    io.op = TP_IO_WRITE;
    io.whence = 0;
    io.count = 0;
    io.offset = 0;
    io.data_len = 3;
    io.data = (const uint8_t *)"abc";
    CHECK(same(out, tp_enc_io(&io, out, sizeof(out)), g_write, sizeof(g_write)));

    memset(&io, JUNK, sizeof(io));
    io.handle = 0;
    io.op = TP_IO_STATPATH;
    io.whence = 0;
    io.count = 0;
    io.offset = 0;
    io.data_len = 2;
    io.data = (const uint8_t *)"/d";
    CHECK(same(out, tp_enc_io(&io, out, sizeof(out)), g_statpath, sizeof(g_statpath)));

    memset(&io, JUNK, sizeof(io));
    io.handle = 4;
    io.op = TP_IO_POLL;
    io.whence = 0;
    io.count = TP_POLL_IN | TP_POLL_OUT;
    io.offset = 0;
    io.data_len = 0;
    CHECK(same(out, tp_enc_io(&io, out, sizeof(out)), g_poll, sizeof(g_poll)));

    memset(&io, JUNK, sizeof(io));
    io.handle = 5;
    io.op = TP_IO_PREAD;
    io.whence = 0;
    io.count = 65536;
    io.offset = 0x100020000LL;
    io.data_len = 0;
    CHECK(same(out, tp_enc_io(&io, out, sizeof(out)), g_pread, sizeof(g_pread)));

    struct tp_devctl dc;
    memset(&dc, JUNK, sizeof(dc));
    dc.handle = 9;
    dc.dcmd = 0xc0080401u;
    dc.out_max = 8;
    dc.data_len = 2;
    dc.data = (const uint8_t *)"\xaa\xbb";
    CHECK(same(out, tp_enc_devctl(&dc, out, sizeof(out)), g_devctl, sizeof(g_devctl)));

    CHECK(same(out, tp_enc_u32(0x0a0b0c0du, out, sizeof(out)), g_u32, sizeof(g_u32)));
    CHECK(same(out, tp_enc_u64(0x0102030405060708ull, out, sizeof(out)), g_ping, sizeof(g_ping)));

    struct tp_error er;
    memset(&er, JUNK, sizeof(er));
    er.err = 110;
    er.text_len = 4;
    er.text = "busy";
    CHECK(same(out, tp_enc_error(&er, out, sizeof(out)), g_error, sizeof(g_error)));

    for (size_t off = 0; off < 8; off++) {
        CHECK_EQ(dec_at(TP_HELLO, g_hello, sizeof(g_hello), off, &m), TP_OK);
        CHECK(m.u.hello.proto_min == 1 && m.u.hello.proto_max == 1 && m.u.hello.name_len == 6 &&
              memcmp(m.u.hello.name, "node-b", 6) == 0);
        CHECK_EQ(dec_at(TP_OPEN, g_open, sizeof(g_open), off, &m), TP_OK);
        CHECK(m.u.open.oflag == 0x0102 && m.u.open.mode == 0644 && m.u.open.path_len == 6 &&
              memcmp(m.u.open.path, "/dev/x", 6) == 0);
        CHECK_EQ(dec_at(TP_IO, g_read, sizeof(g_read), off, &m), TP_OK);
        CHECK(m.u.io.handle == 0x01020304u && m.u.io.op == TP_IO_READ && m.u.io.count == 65536 &&
              m.u.io.offset == 0 && m.u.io.data_len == 0);
        CHECK_EQ(dec_at(TP_IO, g_lseek, sizeof(g_lseek), off, &m), TP_OK);
        CHECK(m.u.io.handle == 7 && m.u.io.op == TP_IO_LSEEK && m.u.io.whence == 2 && m.u.io.offset == -2);
        CHECK_EQ(dec_at(TP_IO, g_write, sizeof(g_write), off, &m), TP_OK);
        CHECK(m.u.io.op == TP_IO_WRITE && m.u.io.data_len == 3 && memcmp(m.u.io.data, "abc", 3) == 0);
        CHECK_EQ(dec_at(TP_IO, g_statpath, sizeof(g_statpath), off, &m), TP_OK);
        CHECK(m.u.io.handle == 0 && m.u.io.op == TP_IO_STATPATH && m.u.io.data_len == 2 &&
              memcmp(m.u.io.data, "/d", 2) == 0);
        CHECK_EQ(dec_at(TP_IO, g_poll, sizeof(g_poll), off, &m), TP_OK);
        CHECK(m.u.io.handle == 4 && m.u.io.op == TP_IO_POLL && m.u.io.count == 3 && m.u.io.data_len == 0);
        CHECK_EQ(dec_at(TP_IO, g_pread, sizeof(g_pread), off, &m), TP_OK);
        CHECK(m.u.io.handle == 5 && m.u.io.op == TP_IO_PREAD && m.u.io.count == 65536 &&
              m.u.io.offset == 0x100020000LL && m.u.io.data_len == 0);
        CHECK_EQ(dec_at(TP_DEVCTL, g_devctl, sizeof(g_devctl), off, &m), TP_OK);
        CHECK(m.u.devctl.handle == 9 && m.u.devctl.dcmd == 0xc0080401u && m.u.devctl.out_max == 8 &&
              m.u.devctl.data_len == 2 && m.u.devctl.data[0] == 0xaa && m.u.devctl.data[1] == 0xbb);
        CHECK_EQ(dec_at(TP_CLOSE, g_u32, sizeof(g_u32), off, &m), TP_OK);
        CHECK(m.u.close_handle == 0x0a0b0c0du);
        CHECK_EQ(dec_at(TP_CANCEL, g_u32, sizeof(g_u32), off, &m), TP_OK);
        CHECK(m.u.cancel_id == 0x0a0b0c0du);
        CHECK_EQ(dec_at(TP_PING, g_ping, sizeof(g_ping), off, &m), TP_OK);
        CHECK(m.u.ping_stamp == 0x0102030405060708ull);
        CHECK_EQ(dec_at(TP_PONG, g_ping, sizeof(g_ping), off, &m), TP_OK);
        CHECK(m.u.ping_stamp == 0x0102030405060708ull);
        CHECK_EQ(dec_at(TP_ERROR, g_error, sizeof(g_error), off, &m), TP_OK);
        CHECK(m.u.error.err == 110 && m.u.error.text_len == 4 && memcmp(m.u.error.text, "busy", 4) == 0);
    }
}

/* ---- REPLY bodies ---- */
static const uint8_t g_r_hello[] = { 0x00, 0x00, 0x00, 0x01, 0x00, 0x06, 'n', 'o', 'd', 'e', '-', 'b' };
static const uint8_t g_r_open[] = { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05 };
static const uint8_t g_r_read[] = { 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x03, 'x', 'y', 'z' };
static const uint8_t g_r_lseek[] = { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00 };
static const uint8_t g_r_devctl[] = { 0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0x01, 0x7f };
static const uint8_t g_r_poll[] = { 0x00, 0x00, 0x00, 0x11 }; /* IN | HUP met, empty body */
static const uint8_t g_r_fail[] = { 0xff, 0xff, 0xff, 0x92 }; /* status -110 (ETIMEDOUT), empty body */
static const uint8_t g_r_readdir[] = {
    0x00, 0x00, 0x00, 0x01,                          /* status: 1 entry */
    0x00, 0x00, 0x00, 0x0c,                          /* data_len 12 */
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10,  /* ino 16 */
    0x00, 0x02, 'a', 'b'
};
static const uint8_t g_r_fstat[4 + TP_STAT_LEN] = {
    0x00, 0x00, 0x00, 0x00,                          /* status 0 */
    0x00, 0x00, 0x21, 0xb6,                          /* mode 0020666: character device, rw-rw-rw- */
    0x00, 0x00, 0x03, 0x84,                          /* uid 900 */
    0x00, 0x00, 0x03, 0x85,                          /* gid 901 */
    0x00, 0x00, 0x00, 0x01,                          /* nlink 1 */
    0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,  /* size */
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02,  /* ino */
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03,  /* dev */
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04,  /* rdev */
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05,  /* blocks */
    0x00, 0x00, 0x10, 0x00,                          /* blksize 4096 */
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,  /* atime -1 */
    0x00, 0x00, 0x00, 0x00, 0x05, 0xf5, 0xe1, 0x00,  /* mtime 100000000 */
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x07,  /* ctime 7 */
    0x3b, 0x9a, 0xc9, 0xff,                          /* atime_ns 999999999 */
    0x00, 0x00, 0x00, 0x00,                          /* mtime_ns 0 */
    0x00, 0x00, 0x00, 0x01                           /* ctime_ns 1 */
};

static void junk_reply(struct tp_reply *r)
{
    memset(r, JUNK, sizeof(*r));
    r->data = NULL;
    r->data_len = 0;
}

static void test_replies(void)
{
    uint8_t out[256];
    struct tp_reply r;

    junk_reply(&r);
    r.status = 1;
    r.data = (const uint8_t *)"node-b";
    r.data_len = 6;
    CHECK(same(out, tp_enc_reply(TP_HELLO, 0, &r, out, sizeof(out)), g_r_hello, sizeof(g_r_hello)));

    junk_reply(&r);
    r.status = 0;
    r.handle = 5;
    CHECK(same(out, tp_enc_reply(TP_OPEN, 0, &r, out, sizeof(out)), g_r_open, sizeof(g_r_open)));

    junk_reply(&r);
    r.status = 3;
    r.data = (const uint8_t *)"xyz";
    r.data_len = 3;
    CHECK(same(out, tp_enc_reply(TP_IO, TP_IO_READ, &r, out, sizeof(out)), g_r_read, sizeof(g_r_read)));

    junk_reply(&r);
    r.status = 0;
    r.offset = 0x100000000ll;
    CHECK(same(out, tp_enc_reply(TP_IO, TP_IO_LSEEK, &r, out, sizeof(out)), g_r_lseek, sizeof(g_r_lseek)));

    junk_reply(&r);
    r.status = TP_POLL_IN | TP_POLL_HUP;
    CHECK(same(out, tp_enc_reply(TP_IO, TP_IO_POLL, &r, out, sizeof(out)), g_r_poll, sizeof(g_r_poll)));
    CHECK_EQ(tp_dec_reply(TP_IO, TP_IO_POLL, g_r_poll, sizeof(g_r_poll), &r), TP_OK);
    CHECK_EQ(r.status, 0x11);

    junk_reply(&r);
    r.status = 0;
    r.ret_val = -1;
    r.data = (const uint8_t *)"\x7f";
    r.data_len = 1;
    CHECK(same(out, tp_enc_reply(TP_DEVCTL, 0, &r, out, sizeof(out)), g_r_devctl, sizeof(g_r_devctl)));

    junk_reply(&r);
    r.status = -110;
    CHECK(same(out, tp_enc_reply(TP_IO, TP_IO_READ, &r, out, sizeof(out)), g_r_fail, sizeof(g_r_fail)));

    uint8_t ents[32];
    int used = tp_dirent_put(ents, sizeof(ents), 0, 16, "ab", 2);
    CHECK(used == 12 && memcmp(ents, g_r_readdir + 8, 12) == 0);
    junk_reply(&r);
    r.status = 1;
    r.data = ents;
    r.data_len = 12;
    CHECK(same(out, tp_enc_reply(TP_IO, TP_IO_READDIR, &r, out, sizeof(out)), g_r_readdir, sizeof(g_r_readdir)));

    junk_reply(&r);
    r.status = 0;
    r.st.mode = 0020666;
    r.st.uid = 900;
    r.st.gid = 901;
    r.st.nlink = 1;
    r.st.size = 0x0102030405060708ull;
    r.st.ino = 2;
    r.st.dev = 3;
    r.st.rdev = 4;
    r.st.blocks = 5;
    r.st.blksize = 4096;
    r.st.atime_s = -1;
    r.st.mtime_s = 100000000;
    r.st.ctime_s = 7;
    r.st.atime_ns = 999999999u;
    r.st.mtime_ns = 0;
    r.st.ctime_ns = 1;
    CHECK(same(out, tp_enc_reply(TP_IO, TP_IO_FSTAT, &r, out, sizeof(out)), g_r_fstat, sizeof(g_r_fstat)));
    CHECK(same(out, tp_enc_reply(TP_IO, TP_IO_STATPATH, &r, out, sizeof(out)), g_r_fstat, sizeof(g_r_fstat)));

    for (size_t off = 0; off < 8; off++) {
        struct tp_reply d;
        CHECK_EQ(tp_dec_reply(TP_HELLO, 0, at(g_r_hello, sizeof(g_r_hello), off), sizeof(g_r_hello), &d), TP_OK);
        CHECK(d.status == 1 && d.data_len == 6 && memcmp(d.data, "node-b", 6) == 0);
        CHECK_EQ(tp_dec_reply(TP_OPEN, 0, at(g_r_open, sizeof(g_r_open), off), sizeof(g_r_open), &d), TP_OK);
        CHECK(d.status == 0 && d.handle == 5);
        CHECK_EQ(tp_dec_reply(TP_IO, TP_IO_READ, at(g_r_read, sizeof(g_r_read), off), sizeof(g_r_read), &d), TP_OK);
        CHECK(d.status == 3 && d.data_len == 3 && memcmp(d.data, "xyz", 3) == 0);
        CHECK_EQ(tp_dec_reply(TP_IO, TP_IO_LSEEK, at(g_r_lseek, sizeof(g_r_lseek), off), sizeof(g_r_lseek), &d), TP_OK);
        CHECK(d.status == 0 && d.offset == 0x100000000ll);
        CHECK_EQ(tp_dec_reply(TP_DEVCTL, 0, at(g_r_devctl, sizeof(g_r_devctl), off), sizeof(g_r_devctl), &d), TP_OK);
        CHECK(d.status == 0 && d.ret_val == -1 && d.data_len == 1 && d.data[0] == 0x7f);
        CHECK_EQ(tp_dec_reply(TP_IO, TP_IO_READ, at(g_r_fail, sizeof(g_r_fail), off), sizeof(g_r_fail), &d), TP_OK);
        CHECK(d.status == -110 && d.data_len == 0);
        CHECK_EQ(tp_dec_reply(TP_IO, TP_IO_READDIR, at(g_r_readdir, sizeof(g_r_readdir), off), sizeof(g_r_readdir), &d),
                 TP_OK);
        CHECK(d.status == 1 && d.data_len == 12);
        if (d.data_len == 12) {
            size_t pos = 0;
            uint64_t ino = 0;
            const char *name = NULL;
            uint16_t nl = 0;
            CHECK_EQ(tp_dirent_next(d.data, d.data_len, &pos, &ino, &name, &nl), 1);
            CHECK(ino == 16 && nl == 2 && name != NULL && memcmp(name, "ab", 2) == 0);
            CHECK_EQ(tp_dirent_next(d.data, d.data_len, &pos, &ino, &name, &nl), 0);
        }
        CHECK_EQ(tp_dec_reply(TP_IO, TP_IO_FSTAT, at(g_r_fstat, sizeof(g_r_fstat), off), sizeof(g_r_fstat), &d), TP_OK);
        CHECK(d.status == 0 && d.st.mode == 0020666 && d.st.uid == 900 && d.st.gid == 901 && d.st.nlink == 1);
        CHECK(d.st.size == 0x0102030405060708ull && d.st.ino == 2 && d.st.dev == 3 && d.st.rdev == 4 && d.st.blocks == 5);
        CHECK(d.st.blksize == 4096 && d.st.atime_s == -1 && d.st.mtime_s == 100000000 && d.st.ctime_s == 7);
        CHECK(d.st.atime_ns == 999999999u && d.st.mtime_ns == 0 && d.st.ctime_ns == 1);
    }

    /* tp_stat_put / tp_stat_get on their own: the same 96 bytes, from any offset. */
    uint8_t sb[TP_STAT_LEN];
    tp_stat_put(&r.st, sb);
    CHECK(memcmp(sb, g_r_fstat + 4, TP_STAT_LEN) == 0);
    for (size_t off = 0; off < 8; off++) {
        struct tp_stat s;
        memset(&s, 0, sizeof(s));
        tp_stat_get(at(g_r_fstat + 4, TP_STAT_LEN, off), &s);
        CHECK(s.mode == r.st.mode && s.uid == 900 && s.gid == 901 && s.nlink == 1 && s.size == r.st.size);
        CHECK(s.ino == 2 && s.dev == 3 && s.rdev == 4 && s.blocks == 5 && s.blksize == 4096);
        CHECK(s.atime_s == -1 && s.mtime_s == 100000000 && s.ctime_s == 7);
        CHECK(s.atime_ns == 999999999u && s.mtime_ns == 0 && s.ctime_ns == 1);
    }
}

int main(void)
{
    (void)printf("wire layout: sizeof(void *)=%zu sizeof(long)=%zu alignof(uint64_t)=%zu sizeof(struct tp_stat)=%zu\n",
                 sizeof(void *), sizeof(long), _Alignof(uint64_t), sizeof(struct tp_stat));
    test_header();
    test_requests();
    test_replies();
    return unit_done("test_wire_layout");
}
