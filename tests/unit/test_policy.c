/* SPDX-License-Identifier: Apache-2.0 */
/* Unit tests for the policy parser and validator (src/tetherd/policy.c).
 * Runs from the repository root: the example policies in config/ must be valid, and every file in
 * tests/policy/invalid must fail with the error text given on its first line: "# expect: <text>". */
#include <dirent.h>
#include <stdio.h>
#include <string.h>

#include "policy.h"
#include "unit.h"

static struct tether_policy pol;
static char err[POL_ERR_MAX];

static int parse_str(const char *s)
{
    return pol_parse(s, strlen(s), "t.yaml", &pol, err, sizeof(err));
}

static void test_examples(void)
{
    CHECK_EQ(pol_load_file("config/policy-node-b.yaml", &pol, err, sizeof(err)), 0);
    if (err[0] != '\0') {
        (void)fprintf(stderr, "policy-node-b: %s\n", err);
    }
    CHECK(strcmp(pol.node, "qnxqemu-b") == 0 && pol.has_listen && pol.listen_port == 7755);
    CHECK_EQ(pol.npeers, 1);
    CHECK(pol.peers[0].has_map_user && strcmp(pol.peers[0].map_user, "tether_a") == 0 && !pol.peers[0].has_address);
    CHECK_EQ(pol.nexports, 2);
    const struct pol_export *e = &pol.exports[0];
    CHECK(strcmp(e->path, "/dev/demo_sensor") == 0 && e->timeout_ms == 500 && e->reopen_stateless);
    CHECK(e->ops == (POL_OP_OPEN | POL_OP_READ | POL_OP_DEVCTL | POL_OP_STAT));
    CHECK(e->ndevctl == 2 && e->devctl[0] == 0x40100562u && e->devctl[1] == 0x80040561u);
    CHECK(e->prio_min == 10 && e->prio_max == 40);
    CHECK(pol.limits.max_inflight_per_peer == 16 && pol.limits.max_msg_bytes == 65600);
    CHECK(pol.heartbeat_ms == 200 && pol.heartbeat_misses == 3);
    CHECK(strcmp(pol.audit_file, "/data/home/qnxuser/tether/audit.log") == 0);

    /* Matching: longest prefix on component boundaries, deny by default. */
    CHECK(pol_match(&pol, "/dev/demo_sensor", 16) == &pol.exports[0]);
    CHECK(pol_match(&pol, "/dev/demo_sensor2", 17) == NULL);
    CHECK(pol_match(&pol, "/dev", 4) == NULL);
    CHECK(pol_match(&pol, "/data/share/a/b.txt", 19) == &pol.exports[1]);
    CHECK(pol_match(&pol, "/data/shared", 12) == NULL);
    CHECK(pol_allows(&pol.exports[0], 0, POL_OP_READ));
    CHECK(!pol_allows(&pol.exports[0], 0, POL_OP_WRITE));
    CHECK(!pol_allows(&pol.exports[0], 1, POL_OP_READ));     /* not listed for peer 1 */
    CHECK(!pol_allows(NULL, 0, POL_OP_READ));
    CHECK(pol_devctl_allowed(&pol.exports[0], 0x40100562u));
    CHECK(!pol_devctl_allowed(&pol.exports[0], 0x80040564u)); /* DCMD_DEMO_CALIBRATE */
    CHECK(!pol_devctl_allowed(&pol.exports[1], 0x40100562u));
    CHECK_EQ(pol_clamp_prio(e, 0), 10);
    CHECK_EQ(pol_clamp_prio(e, 5), 10);
    CHECK_EQ(pol_clamp_prio(e, 30), 30);
    CHECK_EQ(pol_clamp_prio(e, 63), 40);
    CHECK_EQ(pol_peer_by_fingerprint(&pol, pol.peers[0].fingerprint), 0);
    uint8_t other[32] = { 0 };
    CHECK_EQ(pol_peer_by_fingerprint(&pol, other), -1);

    CHECK_EQ(pol_load_file("config/policy-node-a.yaml", &pol, err, sizeof(err)), 0);
    CHECK(pol.npeers == 1 && pol.peers[0].has_address && pol.peers[0].port == 7755 &&
          strcmp(pol.peers[0].host, "192.168.122.147") == 0 && pol.nexports == 0 && !pol.has_listen);
    CHECK_EQ(pol.peers[0].max_inflight, 16); /* default client window */
}

static void test_syntax(void)
{
    /* Block lists, quoted keys and values, comments, document marker. */
    const char *ok = "---\n"
                     "node: \"n1\"   # quoted\n"
                     "listen: 'h-1.local:1'\n"
                     "identity:\n  cert: /c\n  key: /k\n"
                     "peers:\n  p.2:\n    cert_fingerprint: AA:BB:CC:DD:EE:FF:00:11:22:33:44:55:66:77:88:99:AA:BB:CC:DD:EE:FF:00:11:22:33:44:55:66:77:88:99\n"
                     "    map_user: u_1\n"
                     "exports:\n- path: /dev/a#b\n  ops:\n  - open\n  - stat\n  peers: [ p.2 ]\n";
    CHECK_EQ(parse_str(ok), 0);
    if (err[0] != '\0') {
        (void)fprintf(stderr, "syntax: %s\n", err);
    }
    CHECK(strcmp(pol.node, "n1") == 0 && strcmp(pol.listen_host, "h-1.local") == 0 && pol.listen_port == 1);
    CHECK(strcmp(pol.exports[0].path, "/dev/a#b") == 0 && pol.exports[0].ops == (POL_OP_OPEN | POL_OP_STAT));
    CHECK(pol.peers[0].fingerprint[0] == 0xaa && pol.peers[0].fingerprint[31] == 0x99);

    uint8_t fp[32];
    char s[72];
    CHECK_EQ(pol_parse_fingerprint("sha256:000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f", fp), 0);
    pol_format_fingerprint(fp, s);
    CHECK(strcmp(s, "sha256:000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f") == 0);
    CHECK_EQ(pol_parse_fingerprint("sha256:00", fp), -1);
    CHECK_EQ(pol_parse_fingerprint("sha256:000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f00", fp), -1);
    CHECK_EQ(pol_parse_fingerprint("sha256:0g0102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f", fp), -1);

    /* A NUL byte and an oversized file are refused. */
    CHECK_EQ(pol_parse("node: a\0b", 9, "t.yaml", &pol, err, sizeof(err)), -1);
    CHECK(strstr(err, "NUL") != NULL);
    static char big[POL_MAX_FILE + 2];
    memset(big, '#', sizeof(big));
    CHECK_EQ(pol_parse(big, sizeof(big), "t.yaml", &pol, err, sizeof(err)), -1);
    /* A tiny error buffer is never overrun. */
    char tiny[8];
    CHECK_EQ(pol_parse("node: [", 7, "t.yaml", &pol, tiny, sizeof(tiny)), -1);
    CHECK(strlen(tiny) < sizeof(tiny));
}

static void test_invalid_fixtures(void)
{
    const char *dir = "tests/policy/invalid";
    DIR *d = opendir(dir);
    CHECK(d != NULL);
    if (d == NULL) {
        return;
    }
    int count = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        size_t nl = strlen(de->d_name);
        if (nl < 6 || strcmp(de->d_name + nl - 5, ".yaml") != 0) {
            continue;
        }
        char path[512], line[512];
        (void)snprintf(path, sizeof(path), "%s/%s", dir, de->d_name);
        FILE *f = fopen(path, "r");
        CHECK(f != NULL);
        if (f == NULL) {
            continue;
        }
        char *ok = fgets(line, sizeof(line), f);
        (void)fclose(f);
        CHECK(ok != NULL && strncmp(line, "# expect: ", 10) == 0);
        if (ok == NULL) {
            continue;
        }
        line[strcspn(line, "\n")] = '\0';
        const char *want = line + 10;
        int rc = pol_load_file(path, &pol, err, sizeof(err));
        int good = (rc == -1 && strstr(err, want) != NULL && strstr(err, "fix:") != NULL);
        CHECK(good);
        if (!good) {
            (void)fprintf(stderr, "  %s\n    want: %s\n    got : %s\n", de->d_name, want, err);
        }
        count++;
    }
    (void)closedir(d);
    (void)printf("test_policy: %d invalid fixtures checked\n", count);
    CHECK(count >= 20);
}

/* Regression, M2.2 fuzz finding bf9122ba (2026-11-20): 'devctl' in ops with an empty 'devctl_allow: []'
 * was accepted, because only the presence of the key was checked. Deny by default needs at least one
 * listed command, so the policy must be refused with an actionable message. */
static void test_regress_empty_devctl_allow(void)
{
    CHECK_EQ(pol_load_file("fuzz/corpus/policy/regress-empty-devctl-allow-bf9122ba", &pol, err, sizeof(err)), -1);
    CHECK(strstr(err, "devctl_allow: empty list") != NULL && strstr(err, "fix:") != NULL);
    const char *flow = "node: n\nlisten: 0.0.0.0:1\nidentity: { cert: /c, key: /k }\n"
                       "peers:\n  p: { cert_fingerprint: \"sha256:000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f\", map_user: u }\n"
                       "exports:\n  - path: /dev/x\n    ops: [open, devctl]\n    devctl_allow: []\n    peers: [p]\n";
    CHECK_EQ(parse_str(flow), -1);
    CHECK(strstr(err, "t.yaml:9:") != NULL && strstr(err, "devctl_allow: empty list") != NULL);
}

static void test_max_inflight(void)
{
    const char *base = "node: n\nidentity: { cert: /c, key: /k }\npeers:\n  p: { address: \"10.0.0.2:7755\", "
                       "cert_fingerprint: \"sha256:000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f\"%s }\n";
    char text[512];
    (void)snprintf(text, sizeof(text), base, ", max_inflight: 32");
    CHECK_EQ(parse_str(text), 0);
    CHECK_EQ(pol.peers[0].max_inflight, 32);
    (void)snprintf(text, sizeof(text), base, ", max_inflight: 256");
    CHECK_EQ(parse_str(text), 0);
    (void)snprintf(text, sizeof(text), base, ", max_inflight: 257");
    CHECK_EQ(parse_str(text), -1);
    CHECK(strstr(err, "max_inflight") != NULL && strstr(err, "fix:") != NULL);
}

int main(void)
{
    test_examples();
    test_syntax();
    test_invalid_fixtures();
    test_regress_empty_devctl_allow();
    test_max_inflight();
    return unit_done("test_policy");
}
