/* SPDX-License-Identifier: Apache-2.0 */
/*
 * libFuzzer target for the policy parser (src/tetherd/policy.c): any input must either parse into a
 * policy that satisfies the validator's invariants or fail with a "file:line: ... fix: ..." message.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "policy.h"
#include "proto.h"

static struct tether_policy pol;

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    char err[POL_ERR_MAX];
    int rc = pol_parse((const char *)data, size, "f.yaml", &pol, err, sizeof(err));
    if (strlen(err) >= sizeof(err)) {
        abort();
    }
    if (rc != 0) {
        if (strncmp(err, "f.yaml:", 7) != 0) {
            abort();
        }
        return 0;
    }
    /* Invariants of an accepted policy. */
    if (pol.npeers > POL_MAX_PEERS || pol.nexports > POL_MAX_EXPORTS || pol.node[0] == '\0') {
        abort();
    }
    for (int i = 0; i < pol.npeers; i++) {
        if (strcmp(pol.peers[i].map_user, "root") == 0 || (!pol.peers[i].has_address && !pol.peers[i].has_map_user)) {
            abort();
        }
    }
    for (int i = 0; i < pol.nexports; i++) {
        const struct pol_export *e = &pol.exports[i];
        if (!tp_path_ok(e->path, e->path_len) || e->path_len == 1 || e->peer_mask == 0 || e->ops == 0 ||
            e->prio_min > e->prio_max || ((e->ops & POL_OP_DEVCTL) != 0 && e->ndevctl == 0)) {
            abort();
        }
        if (pol_match(&pol, e->path, e->path_len) != e) {
            abort();
        }
    }
    return 0;
}
