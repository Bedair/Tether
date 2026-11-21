/* SPDX-License-Identifier: Apache-2.0 */
/*
 * tether status [node]       one line per peer from /net/<node>/.status (or the whole file for one node)
 * tether ls <node>           the exports of <node> that this node may use: walks /net/<node>; folders the
 *                            exporter synthesises (ancestors of exports, inode 0, see docs/PROTOCOL.md)
 *                            are descended, anything else is an export and is printed with its type
 * tether ping <node> [n]     n (default 4, at most 100) stat() requests, 200 ms apart, on the first entry
 *                            of /net/<node> (the proxy answers the mount point itself locally, so that
 *                            would not cross the link): the time of each round trip, then min/avg/max
 * They use only ordinary file calls on /net, like any unchanged program. Exit 0 = ok, 1 = error, 2 = usage.
 */
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "cli.h"

#define NET_ROOT      "/net"
#define LS_MAX_DEPTH  16
#define LS_MAX_ITEMS  512
#define NODE_NAME_MAX 64

static int node_ok(const char *n)
{
    size_t l = strlen(n);
    if (l == 0 || l > NODE_NAME_MAX || strcmp(n, ".") == 0 || strcmp(n, "..") == 0) {
        return 0;
    }
    return strchr(n, '/') == NULL;
}

/* Value of "key: value" in a .status text, or "-". */
static void field(const char *text, const char *key, char *out, size_t cap)
{
    size_t kl = strlen(key);
    for (const char *l = text; l != NULL && *l != '\0'; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL) {
        if (strncmp(l, key, kl) == 0 && l[kl] == ':' && l[kl + 1] == ' ') {
            const char *v = l + kl + 2;
            size_t n = strcspn(v, "\n");
            (void)snprintf(out, cap, "%.*s", (int)n, v);
            return;
        }
    }
    (void)snprintf(out, cap, "-");
}

static int read_status(const char *node, char *buf, size_t cap)
{
    char p[NODE_NAME_MAX + 32];
    (void)snprintf(p, sizeof(p), NET_ROOT "/%s/.status", node);
    FILE *f = fopen(p, "r");
    if (f == NULL) {
        return -1;
    }
    size_t n = fread(buf, 1, cap - 1, f);
    buf[n] = '\0';
    (void)fclose(f);
    return 0;
}

int cmd_status(int argc, char **argv)
{
    static char st[4096];
    if (argc == 2) {
        if (!node_ok(argv[1]) || read_status(argv[1], st, sizeof(st)) != 0) {
            (void)fprintf(stderr, "tether: no status for '%s' (%s). fix: is tetherd running here with this peer in its policy? see 'tether status'\n",
                          argv[1], strerror(errno));
            return 1;
        }
        (void)fputs(st, stdout);
        return 0;
    }
    if (argc != 1) {
        (void)fprintf(stderr, "usage: tether status [node]\n");
        return 2;
    }
    DIR *d = opendir(NET_ROOT);
    if (d == NULL) {
        (void)fprintf(stderr, "tether: cannot read %s: %s. fix: start tetherd with peers that have an address\n", NET_ROOT,
                      strerror(errno));
        return 1;
    }
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (!node_ok(e->d_name) || read_status(e->d_name, st, sizeof(st)) != 0) {
            continue;
        }
        if (n++ == 0) {
            (void)printf("%-16s %-10s %10s %10s %7s %9s %8s  %s\n", "PEER", "STATE", "FOR_MS", "RTT_US", "LOSSES", "IN_FLIGHT",
                         "WAITING", "LAST_ERROR");
        }
        char state[32], for_ms[32], rtt[96], losses[32], infl[32], win[128], err[256];
        field(st, "state", state, sizeof(state));
        field(st, "state_for_ms", for_ms, sizeof(for_ms));
        field(st, "rtt_us", rtt, sizeof(rtt));
        field(st, "link_losses", losses, sizeof(losses));
        field(st, "in_flight", infl, sizeof(infl));
        field(st, "window", win, sizeof(win));
        field(st, "last_error", err, sizeof(err));
        const char *avg = strstr(rtt, "avg=");
        char a[32] = "-";
        if (avg != NULL) {
            (void)snprintf(a, sizeof(a), "%.*s", (int)strcspn(avg + 4, " "), avg + 4);
        }
        const char *w = strstr(win, "waiting=");
        char wv[32] = "-";
        if (w != NULL) {
            (void)snprintf(wv, sizeof(wv), "%.*s", (int)strcspn(w + 8, " "), w + 8);
        }
        (void)printf("%-16s %-10s %10s %10s %7s %9s %8s  %s\n", e->d_name, state, for_ms, a, losses, infl, wv, err);
    }
    (void)closedir(d);
    if (n == 0) {
        (void)fprintf(stderr, "tether: no peers under %s. fix: start tetherd with peers that have an address\n", NET_ROOT);
        return 1;
    }
    return 0;
}

static int is_synthetic(const struct stat *st)
{
    return S_ISDIR(st->st_mode) && st->st_ino == 0 && (st->st_mode & 07777) == 0555;
}

static const char *kind(mode_t m)
{
    return S_ISDIR(m) ? "directory" : S_ISCHR(m) ? "char device" : S_ISBLK(m) ? "block device" : S_ISFIFO(m) ? "fifo"
         : S_ISREG(m) ? "file" : "other";
}

static int walk(const char *base, const char *rel, int depth, int *items)
{
    char full[1024];
    (void)snprintf(full, sizeof(full), "%s%s", base, rel[0] != '\0' ? rel : "/");
    struct stat st;
    if (stat(full, &st) != 0) {
        (void)printf("  %-32s (stat failed: %s)\n", rel[0] != '\0' ? rel : "/", strerror(errno));
        return -1;
    }
    if (!is_synthetic(&st)) {
        if (++*items > LS_MAX_ITEMS) {
            return -1;
        }
        (void)printf("  %-32s %-12s mode %04o uid %u\n", rel[0] != '\0' ? rel : "/", kind(st.st_mode),
                     (unsigned)(st.st_mode & 07777), (unsigned)st.st_uid);
        return 0;
    }
    if (depth >= LS_MAX_DEPTH) {
        return -1;
    }
    DIR *d = opendir(full);
    if (d == NULL) {
        (void)printf("  %-32s (cannot list: %s)\n", rel[0] != '\0' ? rel : "/", strerror(errno));
        return -1;
    }
    int rc = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL && *items <= LS_MAX_ITEMS) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0 || (depth == 0 && strcmp(e->d_name, ".status") == 0)) {
            continue;
        }
        char next[1024];
        int k = snprintf(next, sizeof(next), "%s/%s", rel, e->d_name);
        if (k < 0 || (size_t)k >= sizeof(next)) {
            continue;
        }
        if (walk(base, next, depth + 1, items) != 0) {
            rc = -1;
        }
    }
    (void)closedir(d);
    return rc;
}

int cmd_ls(int argc, char **argv)
{
    if (argc != 2 || !node_ok(argv[1])) {
        (void)fprintf(stderr, "usage: tether ls <node>\n");
        return 2;
    }
    char base[NODE_NAME_MAX + 8];
    (void)snprintf(base, sizeof(base), NET_ROOT "/%s", argv[1]);
    struct stat st;
    if (stat(base, &st) != 0) {
        (void)fprintf(stderr, "tether: %s: %s. fix: check 'tether status' (is the peer configured and up?)\n", base, strerror(errno));
        return 1;
    }
    (void)printf("exports of %s that this node may use (the operations allowed are in %s's policy):\n", argv[1], argv[1]);
    int items = 0;
    int rc = walk(base, "", 0, &items);
    if (items == 0) {
        (void)printf("  (none)\n");
    }
    if (items > LS_MAX_ITEMS) {
        (void)printf("  (stopped after %d entries)\n", LS_MAX_ITEMS);
    }
    return rc == 0 ? 0 : 1;
}

static double now_ms(void)
{
    struct timespec ts;
    (void)clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e3 + (double)ts.tv_nsec / 1e6;
}

int cmd_ping(int argc, char **argv)
{
    if (argc < 2 || argc > 3 || !node_ok(argv[1])) {
        (void)fprintf(stderr, "usage: tether ping <node> [count, default 4, at most 100]\n");
        return 2;
    }
    long n = (argc == 3) ? strtol(argv[2], NULL, 10) : 4;
    if (n < 1 || n > 100) {
        (void)fprintf(stderr, "tether: count must be 1..100\n");
        return 2;
    }
    char base[NODE_NAME_MAX + 8], p[NODE_NAME_MAX + 8 + 260];
    (void)snprintf(base, sizeof(base), NET_ROOT "/%s", argv[1]);
    double t0 = now_ms();
    DIR *dir = opendir(base);
    if (dir == NULL) {
        (void)printf("no reply from %s: %s after %.2f ms (listing %s). fix: check 'tether status %s'\n", argv[1], strerror(errno),
                     now_ms() - t0, base, argv[1]);
        return 1;
    }
    p[0] = '\0';
    struct dirent *e;
    while ((e = readdir(dir)) != NULL) {
        if (strcmp(e->d_name, ".") != 0 && strcmp(e->d_name, "..") != 0 && strcmp(e->d_name, ".status") != 0) {
            (void)snprintf(p, sizeof(p), "%s/%s", base, e->d_name);
            break;
        }
    }
    (void)closedir(dir);
    if (p[0] == '\0') {
        (void)fprintf(stderr, "tether: %s exports nothing to this node, so there is nothing to ping. fix: see 'tether ls %s'\n", argv[1],
                      argv[1]);
        return 1;
    }
    (void)printf("PING %s (stat %s)\n", argv[1], p);
    double mn = 0, mx = 0, sum = 0;
    long ok = 0;
    for (long i = 0; i < n; i++) {
        struct stat st;
        double t = now_ms();
        int r = stat(p, &st);
        double d = now_ms() - t;
        if (r == 0) {
            (void)printf("reply from %s: request %ld time=%.2f ms\n", argv[1], i + 1, d);
            mn = (ok == 0 || d < mn) ? d : mn;
            mx = (ok == 0 || d > mx) ? d : mx;
            sum += d;
            ok++;
        } else {
            (void)printf("no reply from %s: request %ld %s after %.2f ms\n", argv[1], i + 1, strerror(errno), d);
        }
        if (i + 1 < n) {
            struct timespec ts = { 0, 200 * 1000 * 1000 };
            (void)nanosleep(&ts, NULL);
        }
    }
    (void)printf("%ld requests, %ld replies", n, ok);
    if (ok > 0) {
        (void)printf(", time min/avg/max = %.2f/%.2f/%.2f ms", mn, sum / (double)ok, mx);
    }
    (void)printf("\n");
    return ok > 0 ? 0 : 1;
}
