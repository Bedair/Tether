/* SPDX-License-Identifier: Apache-2.0 */
/*
 * libFuzzer target for the v1 protocol decoder (src/tetherd/proto.c).
 * Input: byte 0 selects the mode, the rest is fed to the decoders.
 *   even: a whole frame (header + payload) as a peer would send it
 *   odd : a REPLY payload, decoded for the request type/op chosen by byte 1
 * Property checked besides memory safety: whatever the decoder accepts re-encodes to the same bytes.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "proto.h"

static uint8_t out[TP_MAX_PAYLOAD + 64];

static void roundtrip_msg(const struct tp_msg *m, const uint8_t *p, size_t n)
{
    int k;
    switch (m->h.type) {
    case TP_HELLO: k = tp_enc_hello(&m->u.hello, out, sizeof(out)); break;
    case TP_OPEN: k = tp_enc_open(&m->u.open, out, sizeof(out)); break;
    case TP_IO: k = tp_enc_io(&m->u.io, out, sizeof(out)); break;
    case TP_DEVCTL: k = tp_enc_devctl(&m->u.devctl, out, sizeof(out)); break;
    case TP_CLOSE: k = tp_enc_u32(m->u.close_handle, out, sizeof(out)); break;
    case TP_CANCEL: k = tp_enc_u32(m->u.cancel_id, out, sizeof(out)); break;
    case TP_PING:
    case TP_PONG: k = tp_enc_u64(m->u.ping_stamp, out, sizeof(out)); break;
    case TP_ERROR: k = tp_enc_error(&m->u.error, out, sizeof(out)); break;
    default: abort(); /* the decoder accepted a type it should reject */
    }
    if (k < 0 || (size_t)k != n || memcmp(out, p, n) != 0) {
        abort();
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 1) {
        return 0;
    }
    uint8_t mode = data[0];
    data++;
    size--;
    if ((mode & 1u) == 0) {
        struct tp_msg m;
        memset(&m, 0, sizeof(m));
        if (tp_hdr_decode(data, size, TP_MAX_PAYLOAD, &m.h) != TP_OK) {
            return 0;
        }
        uint8_t hdr[TP_HDR_LEN];
        if (tp_hdr_encode(&m.h, hdr) != (int)TP_HDR_LEN || memcmp(hdr, data, TP_HDR_LEN) != 0) {
            abort();
        }
        size_t avail = size - TP_HDR_LEN;
        if (avail < m.h.len) {
            return 0; /* the transport waits for the rest */
        }
        if (m.h.type == TP_REPLY) {
            return 0;
        }
        if (tp_dec_payload(&m, data + TP_HDR_LEN, m.h.len) == TP_OK) {
            roundtrip_msg(&m, data + TP_HDR_LEN, m.h.len);
        }
        return 0;
    }
    if (size < 1) {
        return 0;
    }
    static const uint8_t kinds[][2] = {
        { TP_HELLO, 0 }, { TP_OPEN, 0 }, { TP_CLOSE, 0 }, { TP_DEVCTL, 0 },
        { TP_IO, TP_IO_READ }, { TP_IO, TP_IO_WRITE }, { TP_IO, TP_IO_LSEEK }, { TP_IO, TP_IO_FSTAT },
        { TP_IO, TP_IO_READDIR }, { TP_IO, TP_IO_STATPATH }, { TP_IO, TP_IO_POLL }, { TP_IO, TP_IO_PREAD },
    };
    const uint8_t *kd = kinds[data[0] % (sizeof(kinds) / sizeof(kinds[0]))];
    data++;
    size--;
    struct tp_reply r;
    if (tp_dec_reply(kd[0], kd[1], data, size, &r) != TP_OK) {
        return 0;
    }
    int k = tp_enc_reply(kd[0], kd[1], &r, out, sizeof(out));
    if (k < 0 || (size_t)k != size || memcmp(out, data, size) != 0) {
        abort();
    }
    if (kd[1] == TP_IO_READDIR) {
        size_t pos = 0;
        uint64_t ino;
        const char *name;
        uint16_t nl;
        while (tp_dirent_next(r.data, r.data_len, &pos, &ino, &name, &nl) == 1) {
        }
    }
    return 0;
}
