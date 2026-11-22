/* SPDX-License-Identifier: Apache-2.0 */
/*
 * tetherd: Tether daemon. One binary, two roles chosen by the policy:
 *   proxy    (peers with an address): attach /net/<peer> and forward requests over TLS
 *   exporter (exports + listen):      serve this node's exports to authenticated peers
 * Usage: tetherd [-c policy.yaml] [-v] [-f]
 *   -c  policy file (default /etc/tether/policy.yaml)
 *   -v  verbose (debug log)
 *   -f  stay in the foreground (default; tetherd never daemonises itself: start it with & or from a
 *       boot script, so failures stay visible)
 * Privileges: the proxy needs the path-space ability (sudo on -u tether -A nonroot,allow,pathspace ...);
 * the exporter needs to switch to the mapped users (root, or the setuid/setgid abilities).
 */
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "exporter.h"
#include "log.h"
#include "policy.h"
#include "proxy.h"
#include "tls.h"

#define TETHER_VERSION "0.1.0"

static struct tether_policy pol;

static SSL_CTX *make_ctx(int server)
{
    struct tls_pins pins;
    memset(&pins, 0, sizeof(pins));
    for (int i = 0; i < pol.npeers && pins.n < 16; i++) {
        if (server ? pol.peers[i].has_map_user : pol.peers[i].has_address) {
            memcpy(pins.fp[pins.n++], pol.peers[i].fingerprint, 32);
        }
    }
    char err[512];
    SSL_CTX *ctx = tls_ctx_new(server, pol.cert, pol.key, &pins, err, sizeof(err));
    if (ctx == NULL) {
        tlog(LOG_ERR, "%s", err);
    }
    return ctx;
}

int main(int argc, char **argv)
{
    const char *path = "/etc/tether/policy.yaml";
    int verbose = 0, readahead = 1, opt;
    while ((opt = getopt(argc, argv, "c:vfVR")) != -1) {
        switch (opt) {
        case 'c': path = optarg; break;
        case 'R': readahead = 0; break;
        case 'v': verbose = 1; break;
        case 'f': break;
        case 'V': (void)printf("tetherd %s (protocol %u)\n", TETHER_VERSION, 1u); return 0;
        default:
            (void)fprintf(stderr, "usage: tetherd [-c policy.yaml] [-v] [-f] [-V] [-R (no read-ahead)]\n");
            return 2;
        }
    }
    log_init("tetherd", verbose);
    char err[POL_ERR_MAX];
    if (pol_load_file(path, &pol, err, sizeof(err)) != 0) {
        tlog(LOG_ERR, "policy: %s", err);
        return 1;
    }
    int nproxy = proxy_count_peers(&pol);
    int nexport = pol.nexports > 0 && pol.has_listen;
    if (nproxy == 0 && !nexport) {
        tlog(LOG_ERR, "the policy %s gives this node nothing to do: no peer has an address and nothing is exported. fix: see docs/POLICY.md",
             path);
        return 1;
    }
    (void)signal(SIGPIPE, SIG_IGN);
    if (pol.audit_file[0] != '\0' && audit_open(pol.audit_file) != 0) {
        return 1;
    }
    tlog(LOG_INFO, "tetherd %s starting as node %s (uid %d): %d proxy peer(s), exporter %s", TETHER_VERSION, pol.node,
         (int)getuid(), nproxy, nexport ? "on" : "off");

    pid_t exporter_pid = -1;
    if (nexport) {
        SSL_CTX *sctx = make_ctx(1);
        if (sctx == NULL) {
            return 1;
        }
        /* Fork the listener before any thread exists, so its per-connection fork() is safe. */
        exporter_pid = (nproxy > 0) ? fork() : 0;
        if (exporter_pid < 0) {
            tlog(LOG_ERR, "fork: %s", strerror(errno));
            return 1;
        }
        if (exporter_pid == 0) {
            if (nproxy > 0) {
                log_after_fork(); /* a forked child needs its own slog2 buffer set */
            }
            log_set_tag("tetherd-exporter");
            return exporter_run(&pol, sctx);
        }
        tls_ctx_free(sctx);
    }
    SSL_CTX *cctx = make_ctx(0);
    proxy_set_readahead(readahead);
    if (cctx == NULL || proxy_start(&pol, cctx) != 0) {
        if (exporter_pid > 0) {
            (void)kill(exporter_pid, SIGTERM);
        }
        return 1;
    }
    /* The proxy was attached with the privileges tetherd started with; it needs no more after that. */
    int r = proxy_run();
    if (exporter_pid > 0) {
        (void)kill(exporter_pid, SIGTERM);
        (void)waitpid(exporter_pid, NULL, 0);
    }
    return r == 0 ? 0 : 1;
}
