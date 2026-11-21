/* SPDX-License-Identifier: Apache-2.0 */
/*
 * tether: command-line tool for Tether nodes.
 *   tether check-policy <file>         validate a policy and show what it allows
 *   tether keygen <node> <dir> [days]  create this node's key and certificate, print the fingerprint
 *   tether fingerprint <cert>          print a certificate's SHA-256 fingerprint
 *   tether audit [-c policy] [--tail N] [--denied] [--peer NAME] [--follow]   show the audit log
 *   tether status [node]               link state of each peer (from /net/<node>/.status)
 *   tether ls <node>                   the exports of <node> this node may use
 *   tether ping <node> [n]             round trips through Tether to <node>
 */
#include <stdio.h>
#include <string.h>

#include "cli.h"

static const struct {
    const char *name;
    int (*fn)(int, char **);
    const char *help;
} cmds[] = {
    { "status", cmd_status, "status [node]               link state of each peer (state, RTT, errors)" },
    { "ls", cmd_ls, "ls <node>                   the exports of <node> this node may use" },
    { "ping", cmd_ping, "ping <node> [n]             n round trips through Tether to <node>" },
    { "check-policy", cmd_check_policy, "check-policy <file>         validate a policy and show what it allows" },
    { "keygen", cmd_keygen, "keygen <node> <dir> [days]  create this node's key and certificate" },
    { "fingerprint", cmd_fingerprint, "fingerprint <cert>          print a certificate's SHA-256 fingerprint" },
    { "audit", cmd_audit, "audit [-c policy] [--tail N] [--denied] [--peer NAME] [--follow]  show the audit log" },
};

static int usage(void)
{
    (void)fprintf(stderr, "usage: tether <command> [args]\ncommands:\n");
    for (size_t i = 0; i < sizeof(cmds) / sizeof(cmds[0]); i++) {
        (void)fprintf(stderr, "  %s\n", cmds[i].help);
    }
    return 2;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        return usage();
    }
    for (size_t i = 0; i < sizeof(cmds) / sizeof(cmds[0]); i++) {
        if (strcmp(argv[1], cmds[i].name) == 0) {
            return cmds[i].fn(argc - 1, argv + 1);
        }
    }
    (void)fprintf(stderr, "tether: unknown command '%s'\n", argv[1]);
    return usage();
}
