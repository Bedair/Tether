/* SPDX-License-Identifier: Apache-2.0 */
/*
 * M0.6 probe: TLS 1.3 with mutual certificate authentication and per-peer SHA-256 fingerprint pinning,
 * built with qcc against the OpenSSL shipped in QNX SDP 8.0.
 *
 *   tls_probe server PORT CERT KEY PEER_FINGERPRINT
 *   tls_probe client HOST PORT CERT KEY PEER_FINGERPRINT [tls12]
 *   tls_probe fingerprint CERT
 *
 * Peer verification: the presented leaf certificate must be inside its validity period and its SHA-256
 * fingerprint must equal the pinned value. No other certificate is accepted (no CA, no hostname trust).
 * "tls12" makes the client offer TLS 1.2 only, to show the server refuses it.
 * Never prints key material.
 */
#include <errno.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>

static char pinned[3 * EVP_MAX_MD_SIZE + 8];

static void print_errors(const char *what)
{
    unsigned long e;
    (void)fprintf(stderr, "%s failed\n", what);
    while ((e = ERR_get_error()) != 0) {
        char buf[256];
        ERR_error_string_n(e, buf, sizeof(buf));
        (void)fprintf(stderr, "  %s\n", buf);
    }
}

/* "sha256:AB:CD:..." of a certificate. */
static int fingerprint(X509 *x, char *out, size_t cap)
{
    unsigned char md[EVP_MAX_MD_SIZE];
    unsigned int n = 0;
    if (X509_digest(x, EVP_sha256(), md, &n) != 1 || cap < 8 + 3u * n) {
        return -1;
    }
    size_t pos = (size_t)snprintf(out, cap, "sha256:");
    for (unsigned int i = 0; i < n; i++) {
        pos += (size_t)snprintf(out + pos, cap - pos, "%02X%s", md[i], (i + 1 < n) ? ":" : "");
    }
    return 0;
}

/* Replaces chain building: accept exactly the pinned leaf certificate, and only while it is valid. */
static int verify_pinned(X509_STORE_CTX *sctx, void *arg)
{
    (void)arg;
    X509 *leaf = X509_STORE_CTX_get0_cert(sctx);
    char fp[sizeof(pinned)];
    if (leaf == NULL || fingerprint(leaf, fp, sizeof(fp)) != 0) {
        X509_STORE_CTX_set_error(sctx, X509_V_ERR_UNSPECIFIED);
        return 0;
    }
    if (X509_cmp_current_time(X509_get0_notBefore(leaf)) >= 0) {
        (void)fprintf(stderr, "peer certificate not yet valid\n");
        X509_STORE_CTX_set_error(sctx, X509_V_ERR_CERT_NOT_YET_VALID);
        return 0;
    }
    if (X509_cmp_current_time(X509_get0_notAfter(leaf)) <= 0) {
        (void)fprintf(stderr, "peer certificate expired\n");
        X509_STORE_CTX_set_error(sctx, X509_V_ERR_CERT_HAS_EXPIRED);
        return 0;
    }
    if (strcmp(fp, pinned) != 0) {
        (void)fprintf(stderr, "peer certificate REJECTED: fingerprint %s is not the pinned %s\n", fp, pinned);
        X509_STORE_CTX_set_error(sctx, X509_V_ERR_CERT_REJECTED);
        return 0;
    }
    return 1;
}

static SSL_CTX *make_ctx(int server, const char *cert, const char *key, int tls12_only)
{
    SSL_CTX *ctx = SSL_CTX_new(server ? TLS_server_method() : TLS_client_method());
    if (ctx == NULL) {
        print_errors("SSL_CTX_new");
        return NULL;
    }
    int minv = tls12_only ? TLS1_2_VERSION : TLS1_3_VERSION;
    int maxv = tls12_only ? TLS1_2_VERSION : TLS1_3_VERSION;
    if (SSL_CTX_set_min_proto_version(ctx, minv) != 1 || SSL_CTX_set_max_proto_version(ctx, maxv) != 1 ||
        SSL_CTX_use_certificate_file(ctx, cert, SSL_FILETYPE_PEM) != 1 ||
        SSL_CTX_use_PrivateKey_file(ctx, key, SSL_FILETYPE_PEM) != 1 || SSL_CTX_check_private_key(ctx) != 1) {
        print_errors("loading certificate/key or setting TLS version");
        SSL_CTX_free(ctx);
        return NULL;
    }
    SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT, NULL);
    SSL_CTX_set_cert_verify_callback(ctx, verify_pinned, NULL);
    return ctx;
}

static void report(SSL *ssl, const char *role)
{
    X509 *peer = SSL_get1_peer_certificate(ssl);
    char fp[sizeof(pinned)] = "(none)";
    char cn[128] = "?";
    if (peer != NULL) {
        (void)fingerprint(peer, fp, sizeof(fp));
        (void)X509_NAME_get_text_by_NID(X509_get_subject_name(peer), NID_commonName, cn, sizeof(cn));
        X509_free(peer);
    }
    (void)printf("%s: handshake OK, %s, cipher %s, peer CN=%s %s, verify=%s\n", role, SSL_get_version(ssl),
                 SSL_get_cipher_name(ssl), cn, fp, X509_verify_cert_error_string(SSL_get_verify_result(ssl)));
}

int main(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "fingerprint") == 0) {
        FILE *f = fopen(argv[2], "r");
        X509 *x = (f != NULL) ? PEM_read_X509(f, NULL, NULL, NULL) : NULL;
        char fp[sizeof(pinned)];
        if (f != NULL) {
            (void)fclose(f);
        }
        if (x == NULL || fingerprint(x, fp, sizeof(fp)) != 0) {
            (void)fprintf(stderr, "cannot read certificate %s\n", argv[2]);
            return 1;
        }
        (void)printf("%s\n", fp);
        X509_free(x);
        return 0;
    }
    int server = (argc == 6 && strcmp(argv[1], "server") == 0);
    int client = ((argc == 7 || argc == 8) && strcmp(argv[1], "client") == 0);
    if (!server && !client) {
        (void)fprintf(stderr, "usage: tls_probe server PORT CERT KEY PEER_FP | client HOST PORT CERT KEY PEER_FP [tls12]"
                              " | fingerprint CERT\n");
        return 2;
    }
    (void)printf("OpenSSL runtime: %s (built with headers %s)\n", OpenSSL_version(OPENSSL_VERSION),
                 OPENSSL_VERSION_TEXT);
    const char *cert = argv[server ? 3 : 4], *key = argv[server ? 4 : 5], *fp = argv[server ? 5 : 6];
    if (strlen(fp) >= sizeof(pinned)) {
        return 2;
    }
    (void)snprintf(pinned, sizeof(pinned), "%s", fp);
    SSL_CTX *ctx = make_ctx(server, cert, key, client && argc == 8);
    if (ctx == NULL) {
        return 1;
    }
    int fd;
    if (server) {
        int ls = socket(AF_INET, SOCK_STREAM, 0);
        int one = 1;
        struct sockaddr_in sa = { .sin_family = AF_INET, .sin_port = htons((uint16_t)atoi(argv[2])) };
        (void)setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        if (ls < 0 || bind(ls, (struct sockaddr *)&sa, sizeof(sa)) != 0 || listen(ls, 1) != 0) {
            perror("listen");
            return 1;
        }
        (void)printf("server: listening on %s\n", argv[2]);
        (void)fflush(stdout);
        fd = accept(ls, NULL, NULL);
        (void)close(ls);
    } else {
        struct addrinfo hints = { .ai_family = AF_INET, .ai_socktype = SOCK_STREAM }, *ai;
        if (getaddrinfo(argv[2], argv[3], &hints, &ai) != 0) {
            (void)fprintf(stderr, "cannot resolve %s\n", argv[2]);
            return 1;
        }
        fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd >= 0 && connect(fd, ai->ai_addr, ai->ai_addrlen) != 0) {
            perror("connect");
            return 1;
        }
        freeaddrinfo(ai);
    }
    if (fd < 0) {
        perror("socket");
        return 1;
    }
    struct timeval tv = { .tv_sec = 5 };
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    SSL *ssl = SSL_new(ctx);
    if (ssl == NULL || SSL_set_fd(ssl, fd) != 1) {
        print_errors("SSL_new");
        return 1;
    }
    int r = server ? SSL_accept(ssl) : SSL_connect(ssl);
    if (r != 1) {
        print_errors(server ? "server: TLS handshake" : "client: TLS handshake");
        (void)printf("%s: handshake REFUSED\n", server ? "server" : "client");
        return 3;
    }
    report(ssl, server ? "server" : "client");
    /* One application round trip proves the channel works in both directions. */
    char buf[128];
    if (client) {
        const char msg[] = "ping over mutual TLS";
        if (SSL_write(ssl, msg, (int)sizeof(msg) - 1) <= 0) {
            print_errors("SSL_write");
            return 1;
        }
        int n = SSL_read(ssl, buf, (int)sizeof(buf) - 1);
        if (n <= 0) {
            /* TLS 1.3: the server's verdict on our certificate arrives with the first read. */
            print_errors("client: first read (server verdict on our certificate)");
            (void)printf("client: REFUSED by server after handshake\n");
            return 3;
        }
        buf[n] = '\0';
        (void)printf("client: received '%s'\n", buf);
    } else {
        int n = SSL_read(ssl, buf, (int)sizeof(buf) - 1);
        if (n <= 0) {
            print_errors("server: read");
            return 1;
        }
        buf[n] = '\0';
        char reply[192];
        int m = snprintf(reply, sizeof(reply), "pong: %s", buf);
        if (SSL_write(ssl, reply, m) <= 0) {
            print_errors("SSL_write");
            return 1;
        }
        (void)printf("server: echoed '%s'\n", buf);
    }
    (void)SSL_shutdown(ssl);
    SSL_free(ssl);
    (void)close(fd);
    SSL_CTX_free(ctx);
    return 0;
}
