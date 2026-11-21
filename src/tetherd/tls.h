/* SPDX-License-Identifier: Apache-2.0 */
/*
 * TLS 1.3 with mutual certificate authentication and SHA-256 fingerprint pinning (OpenSSL 3 as shipped
 * with QNX SDP 8.0; the same code builds on the host for tests). No CA, no hostname trust: a peer is
 * accepted only if its leaf certificate is within its validity period and its fingerprint is pinned.
 * Never logs key material.
 */
#ifndef TETHER_TLS_H
#define TETHER_TLS_H

#include <stddef.h>
#include <stdint.h>

#include <openssl/ssl.h>

/* Pinned fingerprints a context accepts (server: every peer with map_user; client: the one peer). */
struct tls_pins {
    int     n;
    uint8_t fp[16][32];
};

/* Create a TLS 1.3-only context with this node's certificate and key. Returns NULL and a message in err. */
SSL_CTX *tls_ctx_new(int server, const char *cert, const char *key, const struct tls_pins *pins, char *err,
                     size_t errcap);
void tls_ctx_free(SSL_CTX *ctx);

/* Handshake on a connected socket within timeout_ms (the socket is left non-blocking).
 * On success returns the SSL and the peer fingerprint; on failure NULL and a message. */
SSL *tls_handshake(SSL_CTX *ctx, int fd, int server, uint32_t timeout_ms, uint8_t peer_fp[32], char *err,
                   size_t errcap);

/* SHA-256 fingerprint of a PEM certificate file. Returns 0 or -1. */
int tls_cert_fingerprint(const char *cert_path, uint8_t fp[32]);

/* tether keygen: new Ed25519 key and self-signed certificate (CN = node name), notBefore backdated
 * 24 h (the QEMU nodes run no NTP), valid `days`. The key file is created with mode 0600 and never
 * overwritten. Returns 0 or -1 with a message. */
int tls_keygen(const char *node, const char *cert_path, const char *key_path, int days, uint8_t fp[32],
               char *err, size_t errcap);

/* Collect the OpenSSL error queue into buf (for messages). */
void tls_errors(char *buf, size_t cap);

#endif
