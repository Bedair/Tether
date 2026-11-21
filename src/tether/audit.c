/* SPDX-License-Identifier: Apache-2.0 */
/*
 * tether audit [-c policy.yaml] [--tail N] [--denied] [--peer NAME] [--follow]
 * Print the last N records (default 20, at most 500) of the audit file named in the policy, optionally
 * only denials or only one peer; --follow then prints new records as they arrive (every 200 ms) until
 * interrupted, and starts again from the top if the file is truncated. Reads at most the last 1 MiB, so
 * a large file never costs more than that. Exit 0, 1 (cannot read), 2 (usage).
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "cli.h"
#include "policy.h"

#define AUD_LINE_MAX 2048
#define AUD_TAIL_MAX 500
#define AUD_WINDOW   (1024L * 1024L)

struct filter {
    int         denied_only;
    const char *peer;
};

static int wanted(const struct filter *f, const char *line)
{
    if (f->denied_only && strstr(line, " result=DENIED:") == NULL) {
        return 0;
    }
    if (f->peer != NULL) {
        char key[POL_NAME_MAX + 8];
        (void)snprintf(key, sizeof(key), " peer=%s ", f->peer);
        if (strstr(line, key) == NULL) {
            return 0;
        }
    }
    return 1;
}

/* Line assembler: collects bytes into complete lines (over-long lines are cut, never overflow). */
struct lines {
    char   cur[AUD_LINE_MAX];
    size_t n;
    int    skip_first; /* the first line of a window that starts mid-file is partial */
};

typedef void (*line_fn)(void *arg, const char *line);

static void feed(struct lines *L, const char *buf, size_t len, line_fn fn, void *arg)
{
    for (size_t i = 0; i < len; i++) {
        if (buf[i] != '\n') {
            if (L->n < sizeof(L->cur) - 1) {
                L->cur[L->n++] = buf[i];
            }
            continue;
        }
        L->cur[L->n] = '\0';
        if (L->skip_first) {
            L->skip_first = 0;
        } else {
            fn(arg, L->cur);
        }
        L->n = 0;
    }
}

struct ring {
    const struct filter *f;
    char               (*line)[AUD_LINE_MAX];
    int                  cap, count, next;
};

static void ring_add(void *arg, const char *line)
{
    struct ring *r = arg;
    if (!wanted(r->f, line)) {
        return;
    }
    (void)snprintf(r->line[r->next], AUD_LINE_MAX, "%s", line);
    r->next = (r->next + 1) % r->cap;
    if (r->count < r->cap) {
        r->count++;
    }
}

static void print_line(void *arg, const char *line)
{
    if (wanted(arg, line)) {
        (void)printf("%s\n", line);
    }
}

int cmd_audit(int argc, char **argv)
{
    const char *policy = "/etc/tether/policy.yaml";
    long tail = 20;
    int follow = 0;
    struct filter f = { 0, NULL };
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-c") == 0 && i + 1 < argc) {
            policy = argv[++i];
        } else if (strcmp(argv[i], "--tail") == 0 && i + 1 < argc) {
            char *end = NULL;
            tail = strtol(argv[++i], &end, 10);
            if (end == NULL || *end != '\0' || tail < 1 || tail > AUD_TAIL_MAX) {
                (void)fprintf(stderr, "tether: --tail needs a number from 1 to %d\n", AUD_TAIL_MAX);
                return 2;
            }
        } else if (strcmp(argv[i], "--denied") == 0) {
            f.denied_only = 1;
        } else if (strcmp(argv[i], "--peer") == 0 && i + 1 < argc) {
            f.peer = argv[++i];
        } else if (strcmp(argv[i], "--follow") == 0 || strcmp(argv[i], "-f") == 0) {
            follow = 1;
        } else {
            (void)fprintf(stderr, "usage: tether audit [-c policy.yaml] [--tail N] [--denied] [--peer NAME] [--follow]\n");
            return 2;
        }
    }
    static struct tether_policy p;
    char err[POL_ERR_MAX];
    if (pol_load_file(policy, &p, err, sizeof(err)) != 0) {
        (void)fprintf(stderr, "tether: cannot use policy: %s\n", err);
        return 1;
    }
    if (p.audit_file[0] == '\0') {
        (void)fprintf(stderr, "tether: %s has no audit.file, so there is no audit file to read. fix: add audit: { file: /data/tether/audit.log }\n",
                      policy);
        return 1;
    }
    int fd = open(p.audit_file, O_RDONLY);
    if (fd < 0) {
        (void)fprintf(stderr, "tether: cannot read %s: %s. fix: run as root or as the tetherd user (the file is mode 0640)\n",
                      p.audit_file, strerror(errno));
        return 1;
    }
    struct stat st;
    if (fstat(fd, &st) != 0) {
        (void)fprintf(stderr, "tether: fstat %s: %s\n", p.audit_file, strerror(errno));
        (void)close(fd);
        return 1;
    }
    static struct lines L;
    static char ringbuf[AUD_TAIL_MAX][AUD_LINE_MAX];
    struct ring r = { &f, ringbuf, (int)tail, 0, 0 };
    off_t start = (st.st_size > AUD_WINDOW) ? st.st_size - AUD_WINDOW : 0;
    L.skip_first = (start > 0);
    if (lseek(fd, start, SEEK_SET) < 0) {
        (void)fprintf(stderr, "tether: lseek %s: %s\n", p.audit_file, strerror(errno));
        (void)close(fd);
        return 1;
    }
    char buf[8192];
    off_t pos = start;
    for (;;) {
        ssize_t n = read(fd, buf, sizeof(buf));
        if (n < 0) {
            (void)fprintf(stderr, "tether: read %s: %s\n", p.audit_file, strerror(errno));
            (void)close(fd);
            return 1;
        }
        if (n == 0) {
            break;
        }
        pos += n;
        feed(&L, buf, (size_t)n, ring_add, &r);
    }
    int first = (r.count < r.cap) ? 0 : r.next;
    for (int i = 0; i < r.count; i++) {
        (void)printf("%s\n", ringbuf[(first + i) % r.cap]);
    }
    (void)fflush(stdout);
    if (!follow) {
        (void)close(fd);
        return 0;
    }
    /* Keep a partial last line: it is completed by the next write. */
    for (;;) {
        struct timespec ts = { 0, 200 * 1000 * 1000 };
        (void)nanosleep(&ts, NULL);
        if (fstat(fd, &st) != 0) {
            break;
        }
        if (st.st_size < pos) { /* truncated or rotated in place: start again from the top */
            pos = 0;
            L.n = 0;
            L.skip_first = 0;
            if (lseek(fd, 0, SEEK_SET) < 0) {
                break;
            }
        }
        while (pos < st.st_size) {
            ssize_t n = read(fd, buf, sizeof(buf));
            if (n <= 0) {
                break;
            }
            pos += n;
            feed(&L, buf, (size_t)n, print_line, &f);
        }
        (void)fflush(stdout);
    }
    (void)close(fd);
    return 1;
}
