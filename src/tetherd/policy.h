/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Tether policy: parser and validator for /etc/tether/policy.yaml. Portable C17 (host tests and qcc).
 * The file format is a strict YAML subset, documented in docs/POLICY.md. Nothing is exported unless
 * listed; every error names the file, the line, the setting and how to fix it.
 */
#ifndef TETHER_POLICY_H
#define TETHER_POLICY_H

#include <stddef.h>
#include <stdint.h>

#define POL_MAX_FILE     65536
#define POL_MAX_PEERS    16
#define POL_MAX_EXPORTS  64
#define POL_MAX_DEVCTL   32
#define POL_NAME_MAX     63
#define POL_PATH_MAX     1023
#define POL_HOST_MAX     63
#define POL_USER_MAX     31
#define POL_ERR_MAX      512

/* Operation bits (export ops). close is always allowed on an open handle. */
enum {
    POL_OP_OPEN    = 1u << 0,
    POL_OP_READ    = 1u << 1,
    POL_OP_WRITE   = 1u << 2,
    POL_OP_LSEEK   = 1u << 3,
    POL_OP_DEVCTL  = 1u << 4,
    POL_OP_STAT    = 1u << 5,
    POL_OP_READDIR = 1u << 6
};

struct pol_peer {
    char     name[POL_NAME_MAX + 1];
    uint8_t  fingerprint[32];          /* SHA-256 of the peer's DER certificate */
    int      has_address;              /* proxy role: connect to this peer, attach /net/<name> */
    char     host[POL_HOST_MAX + 1];
    uint16_t port;
    int      has_map_user;             /* exporter role: accept this peer, serve it as map_user */
    char     map_user[POL_USER_MAX + 1];
    uint32_t timeout_ms;               /* proxy: default per-request deadline for this peer */
    uint32_t max_inflight;             /* proxy: requests sent to this peer at once; more wait locally */
};

struct pol_export {
    char     path[POL_PATH_MAX + 1];
    size_t   path_len;
    uint32_t ops;                      /* POL_OP_* */
    uint32_t devctl[POL_MAX_DEVCTL];
    int      ndevctl;
    uint32_t peer_mask;                /* bit i = peers[i] may use this export */
    uint32_t timeout_ms;
    int      reopen_stateless;
    uint8_t  prio_min, prio_max;       /* priority clamp for requests on this export */
    int      line;
};

struct pol_limits {
    uint32_t max_open_per_peer;
    uint32_t max_inflight_per_peer;
    uint32_t max_msg_bytes;
    uint32_t rate_per_s;
};

struct tether_policy {
    char              node[POL_NAME_MAX + 1];
    int               has_listen;
    char              listen_host[POL_HOST_MAX + 1];
    uint16_t          listen_port;
    char              cert[POL_PATH_MAX + 1];
    char              key[POL_PATH_MAX + 1];
    char              audit_file[POL_PATH_MAX + 1];
    uint32_t          heartbeat_ms;
    uint32_t          heartbeat_misses;
    struct pol_limits limits;
    struct pol_peer   peers[POL_MAX_PEERS];
    int               npeers;
    struct pol_export exports[POL_MAX_EXPORTS];
    int               nexports;
};

/* Parse and validate. Returns 0, or -1 with a message "file:line: setting: problem. fix: ..." in err. */
int pol_parse(const char *text, size_t len, const char *fname, struct tether_policy *p, char *err, size_t errcap);
int pol_load_file(const char *path, struct tether_policy *p, char *err, size_t errcap);

/* Export that governs path (longest matching export path: equal, or a prefix followed by '/'), or NULL. */
const struct pol_export *pol_match(const struct tether_policy *p, const char *path, size_t len);
/* 1 if peer index `peer` may perform `op` (POL_OP_*) on export e. */
int pol_allows(const struct pol_export *e, int peer, uint32_t op);
int pol_devctl_allowed(const struct pol_export *e, uint32_t dcmd);
/* Index of the peer with this certificate fingerprint, or -1. */
int pol_peer_by_fingerprint(const struct tether_policy *p, const uint8_t fp[32]);
int pol_peer_by_name(const struct tether_policy *p, const char *name);
/* Clamp a client priority to the export's range (0 = not given -> prio_min). */
uint8_t pol_clamp_prio(const struct pol_export *e, uint8_t prio);

/* Parse "sha256:<hex>" or colon-separated hex (openssl -fingerprint style). Returns 0 or -1. */
int pol_parse_fingerprint(const char *s, uint8_t out[32]);
void pol_format_fingerprint(const uint8_t fp[32], char out[72]); /* "sha256:" + 64 hex */
/* Named devctl commands known to the parser (demo sensor). Returns 0 and the value, or -1. */
int pol_devctl_by_name(const char *name, uint32_t *value);
const char *pol_op_name(uint32_t op_bit);

#endif
