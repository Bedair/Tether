/* SPDX-License-Identifier: Apache-2.0 */
/*
 * TLS layer (see tls.h). Based on the M0.6 probe (spike/tls_probe.c), which was verified on QNX 8.0.
 */
#include "tls.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>

static int pins_index = -1; /* SSL_CTX ex_data slot holding the struct tls_pins copy */

void tls_errors(char *buf, size_t cap)
{
    size_t used = 0;
    unsigned long e;
    buf[0] = '\0';
    while ((e = ERR_get_error()) != 0) {
        char one[200];
        ERR_error_string_n(e, one, sizeof(one));
        int k = snprintf(buf + used, cap - used, "%s%s", used > 0 ? "; " : "", one);
        if (k < 0 || (size_t)k >= cap - used) {
            break;
        }
        used += (size_t)k;
    }
    if (used == 0) {
        (void)snprintf(buf, cap, "no OpenSSL detail");
    }
}

static int x509_fp(X509 *x, uint8_t fp[32])
{
    unsigned char md[EVP_MAX_MD_SIZE];
    unsigned int n = 0;
    if (X509_digest(x, EVP_sha256(), md, &n) != 1 || n != 32) {
        return -1;
    }
    memcpy(fp, md, 32);
    return 0;
}

/* Replaces chain building: accept exactly a pinned leaf certificate, and only while it is valid. */
static int verify_pinned(X509_STORE_CTX *sctx, void *arg)
{
    const struct tls_pins *pins = arg;
    X509 *leaf = X509_STORE_CTX_get0_cert(sctx);
    uint8_t fp[32];
    if (leaf == NULL || x509_fp(leaf, fp) != 0) {
        X509_STORE_CTX_set_error(sctx, X509_V_ERR_UNSPECIFIED);
        return 0;
    }
    if (X509_cmp_current_time(X509_get0_notBefore(leaf)) >= 0) {
        X509_STORE_CTX_set_error(sctx, X509_V_ERR_CERT_NOT_YET_VALID);
        return 0;
    }
    if (X509_cmp_current_time(X509_get0_notAfter(leaf)) <= 0) {
        X509_STORE_CTX_set_error(sctx, X509_V_ERR_CERT_HAS_EXPIRED);
        return 0;
    }
    for (int i = 0; i < pins->n; i++) {
        if (memcmp(pins->fp[i], fp, 32) == 0) {
            return 1;
        }
    }
    X509_STORE_CTX_set_error(sctx, X509_V_ERR_CERT_REJECTED);
    return 0;
}

static void pins_free(void *parent, void *ptr, CRYPTO_EX_DATA *ad, int idx, long argl, void *argp)
{
    (void)parent;
    (void)ad;
    (void)idx;
    (void)argl;
    (void)argp;
    OPENSSL_free(ptr);
}

SSL_CTX *tls_ctx_new(int server, const char *cert, const char *key, const struct tls_pins *pins, char *err,
                     size_t errcap)
{
    if (pins_index < 0) {
        pins_index = SSL_CTX_get_ex_new_index(0, NULL, NULL, NULL, pins_free);
    }
    SSL_CTX *ctx = SSL_CTX_new(server ? TLS_server_method() : TLS_client_method());
    struct tls_pins *copy = OPENSSL_malloc(sizeof(*copy));
    if (ctx == NULL || copy == NULL || pins_index < 0) {
        tls_errors(err, errcap);
        SSL_CTX_free(ctx);
        OPENSSL_free(copy);
        return NULL;
    }
    memcpy(copy, pins, sizeof(*copy));
    if (SSL_CTX_set_ex_data(ctx, pins_index, copy) != 1) {
        OPENSSL_free(copy);
        SSL_CTX_free(ctx);
        (void)snprintf(err, errcap, "SSL_CTX_set_ex_data failed");
        return NULL;
    }
    if (SSL_CTX_set_min_proto_version(ctx, TLS1_3_VERSION) != 1 ||
        SSL_CTX_set_max_proto_version(ctx, TLS1_3_VERSION) != 1) {
        tls_errors(err, errcap);
        SSL_CTX_free(ctx);
        return NULL;
    }
    if (SSL_CTX_use_certificate_file(ctx, cert, SSL_FILETYPE_PEM) != 1) {
        char d[256];
        tls_errors(d, sizeof(d));
        (void)snprintf(err, errcap, "cannot load certificate %s (%s). fix: run 'tether keygen' or correct identity.cert", cert, d);
        SSL_CTX_free(ctx);
        return NULL;
    }
    if (SSL_CTX_use_PrivateKey_file(ctx, key, SSL_FILETYPE_PEM) != 1 || SSL_CTX_check_private_key(ctx) != 1) {
        char d[256];
        tls_errors(d, sizeof(d));
        (void)snprintf(err, errcap, "cannot load private key %s or it does not match the certificate (%s). fix: check identity.key and its permissions",
                       key, d);
        SSL_CTX_free(ctx);
        return NULL;
    }
    SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT, NULL);
    SSL_CTX_set_cert_verify_callback(ctx, verify_pinned, copy);
    /* No session tickets or resumption: every connection authenticates with certificates. */
    SSL_CTX_set_options(ctx, SSL_OP_NO_TICKET);
    SSL_CTX_set_session_cache_mode(ctx, SSL_SESS_CACHE_OFF);
    if (server) {
        (void)SSL_CTX_set_num_tickets(ctx, 0);
    }
    return ctx;
}

void tls_ctx_free(SSL_CTX *ctx)
{
    SSL_CTX_free(ctx);
}

static uint64_t now_ms(void)
{
    struct timespec ts;
    (void)clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

SSL *tls_handshake(SSL_CTX *ctx, int fd, int server, uint32_t timeout_ms, uint8_t peer_fp[32], char *err,
                   size_t errcap)
{
    int fl = fcntl(fd, F_GETFL);
    if (fl < 0 || fcntl(fd, F_SETFL, fl | O_NONBLOCK) != 0) {
        (void)snprintf(err, errcap, "fcntl: %s", strerror(errno));
        return NULL;
    }
    SSL *ssl = SSL_new(ctx);
    if (ssl == NULL || SSL_set_fd(ssl, fd) != 1) {
        tls_errors(err, errcap);
        SSL_free(ssl);
        return NULL;
    }
    uint64_t deadline = now_ms() + timeout_ms;
    for (;;) {
        ERR_clear_error();
        int r = server ? SSL_accept(ssl) : SSL_connect(ssl);
        if (r == 1) {
            break;
        }
        int e = SSL_get_error(ssl, r);
        uint64_t t = now_ms();
        if ((e == SSL_ERROR_WANT_READ || e == SSL_ERROR_WANT_WRITE) && t < deadline) {
            struct pollfd pf = { fd, (short)(e == SSL_ERROR_WANT_READ ? POLLIN : POLLOUT), 0 };
            (void)poll(&pf, 1, (int)(deadline - t));
            continue;
        }
        if (t >= deadline) {
            (void)snprintf(err, errcap, "TLS handshake timed out after %u ms", timeout_ms);
        } else {
            long v = SSL_get_verify_result(ssl);
            char d[256];
            tls_errors(d, sizeof(d));
            if (v == X509_V_ERR_CERT_REJECTED) {
                (void)snprintf(err, errcap, "peer certificate refused: its fingerprint is not pinned in the policy. "
                                            "fix: compare cert_fingerprint with 'tether fingerprint' on the peer");
            } else if (v != X509_V_OK) {
                (void)snprintf(err, errcap, "peer certificate refused: %s", X509_verify_cert_error_string(v));
            } else {
                (void)snprintf(err, errcap, "TLS handshake failed: %s", d);
            }
        }
        SSL_free(ssl);
        return NULL;
    }
    X509 *peer = SSL_get1_peer_certificate(ssl);
    int ok = (peer != NULL && x509_fp(peer, peer_fp) == 0 && SSL_get_verify_result(ssl) == X509_V_OK &&
              SSL_version(ssl) == TLS1_3_VERSION);
    X509_free(peer);
    if (!ok) {
        (void)snprintf(err, errcap, "peer presented no verified certificate");
        SSL_free(ssl);
        return NULL;
    }
    return ssl;
}

int tls_cert_fingerprint(const char *cert_path, uint8_t fp[32])
{
    FILE *f = fopen(cert_path, "r");
    if (f == NULL) {
        return -1;
    }
    X509 *x = PEM_read_X509(f, NULL, NULL, NULL);
    (void)fclose(f);
    if (x == NULL) {
        return -1;
    }
    int r = x509_fp(x, fp);
    X509_free(x);
    return r;
}

int tls_keygen(const char *node, const char *cert_path, const char *key_path, int days, uint8_t fp[32],
               char *err, size_t errcap)
{
    int rc = -1;
    EVP_PKEY *pk = NULL;
    X509 *x = NULL;
    FILE *kf = NULL, *cf = NULL;
    int kfd = open(key_path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (kfd < 0) {
        (void)snprintf(err, errcap, "cannot create %s: %s. fix: keygen never overwrites a key; remove it first if you mean to replace it",
                       key_path, strerror(errno));
        return -1;
    }
    pk = EVP_PKEY_Q_keygen(NULL, NULL, "ED25519");
    x = X509_new();
    if (pk == NULL || x == NULL) {
        tls_errors(err, errcap);
        goto out;
    }
    X509_NAME *nm = X509_get_subject_name(x);
    if (X509_set_version(x, 2) != 1 || ASN1_INTEGER_set(X509_get_serialNumber(x), (long)time(NULL)) != 1 ||
        X509_gmtime_adj(X509_getm_notBefore(x), -24L * 3600L) == NULL ||
        X509_gmtime_adj(X509_getm_notAfter(x), (long)days * 24L * 3600L) == NULL ||
        X509_NAME_add_entry_by_txt(nm, "CN", MBSTRING_ASC, (const unsigned char *)node, -1, -1, 0) != 1 ||
        X509_set_issuer_name(x, nm) != 1 || X509_set_pubkey(x, pk) != 1 || X509_sign(x, pk, NULL) <= 0) {
        tls_errors(err, errcap);
        goto out;
    }
    kf = fdopen(kfd, "w");
    if (kf == NULL) {
        (void)snprintf(err, errcap, "fdopen: %s", strerror(errno));
        goto out;
    }
    kfd = -1;
    if (PEM_write_PrivateKey(kf, pk, NULL, NULL, 0, NULL, NULL) != 1 || fflush(kf) != 0) {
        tls_errors(err, errcap);
        goto out;
    }
    cf = fopen(cert_path, "w");
    if (cf == NULL) {
        (void)snprintf(err, errcap, "cannot create %s: %s", cert_path, strerror(errno));
        goto out;
    }
    if (PEM_write_X509(cf, x) != 1 || fflush(cf) != 0 || x509_fp(x, fp) != 0) {
        tls_errors(err, errcap);
        goto out;
    }
    rc = 0;
out:
    if (kfd >= 0) {
        (void)close(kfd);
    }
    if (kf != NULL && fclose(kf) != 0) {
        rc = -1;
    }
    if (cf != NULL && fclose(cf) != 0) {
        rc = -1;
    }
    if (rc != 0) {
        (void)unlink(key_path); /* never leave a half-written key behind */
    }
    X509_free(x);
    EVP_PKEY_free(pk);
    return rc;
}
