/* SPDX-License-Identifier: Apache-2.0 */
/*
 * M0 spike: test client. Ordinary POSIX/QNX calls only: it does not know about the proxy.
 *
 *   demo_client PATH stats              devctl DCMD_DEMO_GET_STATS
 *   demo_client PATH rate N             devctl DCMD_DEMO_SET_RATE
 *   demo_client PATH echo TEXT          devctl DCMD_DEMO_ECHO (DIOTF round trip)
 *   demo_client PATH fstat              open + fstat (prints mode, size, mtime)
 *   demo_client PATH read               one read
 *   demo_client PATH timeout-read MS    TimerTimeout(MS) on a read, prints elapsed time and errno
 *   demo_client PATH signal-read MS     SIGALRM after MS during a read (no SA_RESTART)
 *   demo_client PATH timeout-open MS    TimerTimeout(MS) on open()'s first blocking kernel call
 *   demo_client PATH signal-open MS     SIGALRM after MS during open() (no SA_RESTART)
 *   demo_client PATH rtt N              N open+read+close round trips, prints p50/p99/max in us
 *   demo_client PATH bigdevctl          devctl with a 20000-byte payload (must be refused)
 */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/neutrino.h>
#include <sys/stat.h>

#include "demo.h"

static double now_ms(void)
{
    struct timespec ts;
    (void)clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

static void on_alarm(int sig)
{
    (void)sig;
}

/* Deliver SIGALRM after ms, with a handler installed without SA_RESTART. */
static int alarm_in(long ms)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_alarm;
    if (sigaction(SIGALRM, &sa, NULL) != 0) {
        return -1;
    }
    timer_t tid;
    struct sigevent ev;
    SIGEV_SIGNAL_INIT(&ev, SIGALRM);
    struct itimerspec its = { .it_value = { ms / 1000, (ms % 1000) * 1000000L } };
    if (timer_create(CLOCK_MONOTONIC, &ev, &tid) != 0 || timer_settime(tid, 0, &its, NULL) != 0) {
        return -1;
    }
    return 0;
}

static int cmp_d(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static int open_or_die(const char *path, int flags)
{
    int fd = open(path, flags);
    if (fd < 0) {
        (void)printf("open %s: %s\n", path, strerror(errno));
        exit(1);
    }
    return fd;
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        (void)fprintf(stderr, "usage: demo_client PATH stats|rate N|echo TEXT|read|timeout-read MS|"
                              "signal-read MS|timeout-open MS|rtt N|bigdevctl\n");
        return 2;
    }
    const char *path = argv[1];
    const char *cmd = argv[2];
    const char *arg = (argc > 3) ? argv[3] : "0";
    char buf[256];

    if (strcmp(cmd, "timeout-open") == 0) {
        uint64_t ns = strtoull(arg, NULL, 10) * 1000000ull;
        double t0 = now_ms();
        /* Arms the timeout for open()'s first blocking kernel call (path resolution). */
        (void)TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, NULL, &ns, NULL);
        int fd = open(path, O_RDONLY);
        int e = errno;
        (void)printf("timeout-open: fd=%d errno=%d (%s) elapsed_ms=%.1f\n", fd, fd < 0 ? e : 0,
                     fd < 0 ? strerror(e) : "ok", now_ms() - t0);
        if (fd >= 0) {
            (void)close(fd);
        }
        return 0;
    }

    if (strcmp(cmd, "signal-open") == 0) {
        long ms = strtol(arg, NULL, 10);
        if (alarm_in(ms) != 0) {
            perror("timer");
            return 1;
        }
        double t0 = now_ms();
        int fd = open(path, O_RDONLY);
        int e = errno;
        (void)printf("signal-open %ld ms: fd=%d errno=%d (%s) elapsed_ms=%.1f\n", ms, fd, fd < 0 ? e : 0,
                     fd < 0 ? strerror(e) : "ok", now_ms() - t0);
        if (fd >= 0) {
            (void)close(fd);
        }
        return 0;
    }

    int fd = open_or_die(path, O_RDWR);
    int ret = 0, e;

    if (strcmp(cmd, "stats") == 0) {
        struct demo_stats st;
        e = devctl(fd, DCMD_DEMO_GET_STATS, &st, sizeof(st), &ret);
        if (e != EOK) {
            (void)printf("devctl GET_STATS: %s\n", strerror(e));
            return 1;
        }
        (void)printf("stats: reads=%u devctls=%u rate_hz=%u last=%u\n", st.reads, st.devctls, st.rate_hz,
                     st.last_value);
    } else if (strcmp(cmd, "rate") == 0) {
        uint32_t r = (uint32_t)strtoul(arg, NULL, 10);
        e = devctl(fd, DCMD_DEMO_SET_RATE, &r, sizeof(r), &ret);
        (void)printf("devctl SET_RATE %u: %s\n", r, e == EOK ? "ok" : strerror(e));
        return e == EOK ? 0 : 1;
    } else if (strcmp(cmd, "echo") == 0) {
        struct demo_echo ec;
        memset(&ec, 0, sizeof(ec));
        (void)snprintf(ec.text, sizeof(ec.text), "%s", arg);
        e = devctl(fd, DCMD_DEMO_ECHO, &ec, sizeof(ec), &ret);
        if (e != EOK) {
            (void)printf("devctl ECHO: %s\n", strerror(e));
            return 1;
        }
        (void)printf("echo: sent='%s' got='%s' ret_val=%d\n", arg, ec.text, ret);
    } else if (strcmp(cmd, "fstat") == 0) {
        struct stat st;
        if (fstat(fd, &st) != 0) {
            (void)printf("fstat: %s\n", strerror(errno));
            return 1;
        }
        (void)printf("fstat: mode=%o size=%lld mtime=%lld uid=%d\n", (unsigned)st.st_mode, (long long)st.st_size,
                     (long long)st.st_mtime, (int)st.st_uid);
    } else if (strcmp(cmd, "read") == 0) {
        ssize_t n = read(fd, buf, sizeof(buf) - 1);
        if (n < 0) {
            (void)printf("read: %s\n", strerror(errno));
            return 1;
        }
        buf[n] = '\0';
        (void)printf("read %zd bytes: %s", n, buf);
    } else if (strcmp(cmd, "timeout-read") == 0 || strcmp(cmd, "signal-read") == 0) {
        long ms = strtol(arg, NULL, 10);
        if (cmd[0] == 't') {
            uint64_t ns = (uint64_t)ms * 1000000ull;
            (void)TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, NULL, &ns, NULL);
        } else if (alarm_in(ms) != 0) {
            perror("timer");
            return 1;
        }
        double t0 = now_ms();
        ssize_t n = read(fd, buf, sizeof(buf) - 1);
        e = errno;
        (void)printf("%s %ld ms: n=%zd errno=%d (%s) elapsed_ms=%.1f\n", cmd, ms, n, n < 0 ? e : 0,
                     n < 0 ? strerror(e) : "ok", now_ms() - t0);
    } else if (strcmp(cmd, "rtt") == 0) {
        int count = atoi(arg);
        if (count <= 0 || count > 100000) {
            return 2;
        }
        (void)close(fd);
        fd = -1;
        double *v = calloc((size_t)count, sizeof(double));
        if (v == NULL) {
            return 1;
        }
        for (int i = 0; i < count; i++) {
            double t0 = now_ms();
            int f = open_or_die(path, O_RDONLY);
            if (read(f, buf, sizeof(buf)) < 0) {
                (void)printf("read: %s\n", strerror(errno));
                return 1;
            }
            (void)close(f);
            v[i] = (now_ms() - t0) * 1000.0;
        }
        qsort(v, (size_t)count, sizeof(double), cmp_d);
        (void)printf("rtt open+read+close n=%d p50_us=%.0f p99_us=%.0f max_us=%.0f\n", count,
                     v[count / 2], v[(count * 99) / 100], v[count - 1]);
        free(v);
    } else if (strcmp(cmd, "bigdevctl") == 0) {
        static char big[20000];
        e = devctl(fd, DCMD_DEMO_ECHO, big, sizeof(big), &ret);
        (void)printf("devctl 20000 bytes: %s\n", e == EOK ? "accepted" : strerror(e));
    } else {
        (void)fprintf(stderr, "unknown command %s\n", cmd);
        return 2;
    }
    if (fd >= 0) {
        (void)close(fd);
    }
    return 0;
}
