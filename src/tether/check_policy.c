/* SPDX-License-Identifier: Apache-2.0 */
/*
 * tether check-policy <file>: parse and validate a policy, print what it allows.
 * Exit 0 = valid, 1 = invalid (one error with line number and fix), 2 = usage.
 */
#include <stdio.h>
#include <string.h>

#include "cli.h"
#include "policy.h"

static void print_ops(uint32_t ops)
{
    const char *sep = "";
    for (uint32_t b = 1; b <= POL_OP_READDIR; b <<= 1) {
        if ((ops & b) != 0) {
            (void)printf("%s%s", sep, pol_op_name(b));
            sep = ",";
        }
    }
}

int cmd_check_policy(int argc, char **argv)
{
    if (argc != 2) {
        (void)fprintf(stderr, "usage: tether check-policy <policy.yaml>\n");
        return 2;
    }
    static struct tether_policy p;
    char err[POL_ERR_MAX];
    if (pol_load_file(argv[1], &p, err, sizeof(err)) != 0) {
        (void)fprintf(stderr, "tether: policy INVALID: %s\n", err);
        return 1;
    }
    (void)printf("policy OK: %s\n", argv[1]);
    (void)printf("  node %s", p.node);
    if (p.has_listen) {
        (void)printf(", listening on %s:%u", p.listen_host, p.listen_port);
    }
    (void)printf("\n  heartbeat %u ms, down after %u missed\n", p.heartbeat_ms, p.heartbeat_misses);
    (void)printf("  limits per peer: %u open, %u in flight, %u bytes per message, %u requests/s\n",
                 p.limits.max_open_per_peer, p.limits.max_inflight_per_peer, p.limits.max_msg_bytes,
                 p.limits.rate_per_s);
    for (int i = 0; i < p.npeers; i++) {
        const struct pol_peer *pp = &p.peers[i];
        char fp[72];
        pol_format_fingerprint(pp->fingerprint, fp);
        (void)printf("  peer %s %s", pp->name, fp);
        if (pp->has_address) {
            (void)printf(", this node uses it at %s:%u as /net/%s (deadline %u ms, at most %u requests at once)", pp->host,
                         pp->port, pp->name, pp->timeout_ms, pp->max_inflight);
        }
        if (pp->has_map_user) {
            (void)printf(", its requests run here as user %s", pp->map_user);
        }
        (void)printf("\n");
    }
    for (int i = 0; i < p.nexports; i++) {
        const struct pol_export *e = &p.exports[i];
        (void)printf("  export %s ops=", e->path);
        print_ops(e->ops);
        if (e->ndevctl > 0) {
            (void)printf(" devctl=");
            for (int k = 0; k < e->ndevctl; k++) {
                (void)printf("%s0x%08x", k > 0 ? "," : "", e->devctl[k]);
            }
        }
        (void)printf(" peers=");
        const char *sep = "";
        for (int k = 0; k < p.npeers; k++) {
            if ((e->peer_mask & (1u << k)) != 0) {
                (void)printf("%s%s", sep, p.peers[k].name);
                sep = ",";
            }
        }
        (void)printf(" timeout=%ums reopen=%s priority=%u-%u\n", e->timeout_ms,
                     e->reopen_stateless ? "stateless" : "never", e->prio_min, e->prio_max);
    }
    if (p.nexports == 0) {
        (void)printf("  exports: none (this node exports nothing)\n");
    }
    return 0;
}
