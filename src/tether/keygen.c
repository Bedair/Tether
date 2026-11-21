/* SPDX-License-Identifier: Apache-2.0 */
/*
 * tether keygen <node-name> <dir> [days]: create <dir>/node.key (Ed25519, mode 0600, never overwritten) and
 * <dir>/node.crt (self-signed, CN = node name, notBefore 24 h in the past because the QEMU nodes run no NTP),
 * then print the SHA-256 fingerprint to put into the other nodes' policies.
 * tether fingerprint <cert>: print a certificate's fingerprint.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "cli.h"
#include "policy.h"
#include "tls.h"

int cmd_keygen(int argc, char **argv)
{
    if (argc < 3 || argc > 4) {
        (void)fprintf(stderr, "usage: tether keygen <node-name> <dir> [days, default 825]\n");
        return 2;
    }
    int days = (argc == 4) ? atoi(argv[3]) : 825;
    if (days < 1 || days > 3650) {
        (void)fprintf(stderr, "tether: days must be 1..3650\n");
        return 2;
    }
    char cert[1024], key[1024];
    (void)snprintf(cert, sizeof(cert), "%s/node.crt", argv[2]);
    (void)snprintf(key, sizeof(key), "%s/node.key", argv[2]);
    (void)mkdir(argv[2], 0700);
    uint8_t fp[32];
    char err[512];
    if (tls_keygen(argv[1], cert, key, days, fp, err, sizeof(err)) != 0) {
        (void)fprintf(stderr, "tether: keygen failed: %s\n", err);
        return 1;
    }
    char f[72];
    pol_format_fingerprint(fp, f);
    (void)printf("key:  %s (mode 0600, keep it on this node)\ncert: %s\nfingerprint: %s\n", key, cert, f);
    return 0;
}

int cmd_fingerprint(int argc, char **argv)
{
    if (argc != 2) {
        (void)fprintf(stderr, "usage: tether fingerprint <cert.pem>\n");
        return 2;
    }
    uint8_t fp[32];
    if (tls_cert_fingerprint(argv[1], fp) != 0) {
        (void)fprintf(stderr, "tether: cannot read certificate %s\n", argv[1]);
        return 1;
    }
    char f[72];
    pol_format_fingerprint(fp, f);
    (void)printf("%s\n", f);
    return 0;
}
