/* SPDX-License-Identifier: Apache-2.0 */
/*
 * tether-bench: latency and throughput of ordinary file operations, run on a QNX node against a local
 * path or a /net/<node>/... path (it knows nothing about Tether).
 *   tether-bench lat OP N PATH OUTFILE   N timed operations; one sample per line (microseconds) in
 *                                        OUTFILE; prints "lat op=.. n=.. p50=.. p99=.. p99.9=.. max=.. errors=.."
 *     OP: open (open+close)  read64 / read4k (read on a held fd, PATH must not hit end of file, e.g.
 *         /dev/zero)  write64 (write on a held fd, e.g. /dev/null)  lseek (lseek(0) on a held fd)
 *         stat (stat(PATH))  readdir (opendir+readdir all+closedir)  devctl (DCMD_DEMO_GET_STATS on a
 *         held fd of a demo sensor)
 *   tether-bench thru BS MIB PATH        read MIB MiB from PATH in BS-byte reads (rewinding at end of
 *                                        file); prints "thru bs=.. mib=.. seconds=.. mib_per_s=.. errors=.."
 * Exit 0 when every operation succeeded, 1 otherwise, 2 on bad usage.
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifdef __QNX__
#include <devctl.h>
#endif

#include "demo_sensor.h"

#define BENCH_MAX_N 100000

static double now_us(void)
{
    struct timespec ts;
    (void)clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e6 + (double)ts.tv_nsec / 1e3;
}

static int cmp_d(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static double pct(const double *s, long n, double p)
{
    long i = (long)(p / 100.0 * (double)n);
    return s[i >= n ? n - 1 : i];
}

static int one(const char *op, int fd, const char *path, char *buf)
{
    if (strcmp(op, "open") == 0) {
        int f = open(path, O_RDONLY);
        return (f >= 0 && close(f) == 0) ? 0 : -1;
    }
    if (strcmp(op, "read64") == 0) {
        return read(fd, buf, 64) == 64 ? 0 : -1;
    }
    if (strcmp(op, "read4k") == 0) {
        return read(fd, buf, 4096) == 4096 ? 0 : -1;
    }
    if (strcmp(op, "write64") == 0) {
        return write(fd, buf, 64) == 64 ? 0 : -1;
    }
    if (strcmp(op, "lseek") == 0) {
        return lseek(fd, 0, SEEK_SET) == 0 ? 0 : -1;
    }
    if (strcmp(op, "stat") == 0) {
        struct stat st;
        return stat(path, &st);
    }
    if (strcmp(op, "readdir") == 0) {
        DIR *d = opendir(path);
        if (d == NULL) {
            return -1;
        }
        errno = 0;
        while (readdir(d) != NULL) {
        }
        int e = errno;
        return (closedir(d) == 0 && e == 0) ? 0 : -1;
    }
#ifdef __QNX__
    if (strcmp(op, "devctl") == 0) {
        struct demo_sensor_stats st;
        return devctl(fd, (int)DCMD_DEMO_GET_STATS, &st, sizeof(st), NULL) == EOK ? 0 : -1;
    }
#endif
    errno = EINVAL;
    return -2;
}

static int lat(const char *op, long n, const char *path, const char *outfile)
{
    static double s[BENCH_MAX_N];
    static char buf[4096];
    int held = !(strcmp(op, "open") == 0 || strcmp(op, "stat") == 0 || strcmp(op, "readdir") == 0);
    int fd = -1;
    if (held) {
        fd = open(path, strcmp(op, "write64") == 0 ? O_WRONLY : O_RDONLY);
        if (fd < 0) {
            (void)fprintf(stderr, "tether-bench: open %s: %s\n", path, strerror(errno));
            return 1;
        }
    }
    long ok = 0, errors = 0;
    int first_err = 0;
    for (long i = 0; i < n; i++) {
        double t = now_us();
        int r = one(op, fd, path, buf);
        double d = now_us() - t;
        if (r == -2) {
            (void)fprintf(stderr, "tether-bench: unknown op %s\n", op);
            return 2;
        }
        if (r == 0) {
            s[ok++] = d;
        } else {
            if (errors++ == 0) {
                first_err = errno;
            }
        }
    }
    if (fd >= 0) {
        (void)close(fd);
    }
    FILE *f = fopen(outfile, "w");
    if (f == NULL) {
        (void)fprintf(stderr, "tether-bench: cannot write %s: %s\n", outfile, strerror(errno));
        return 1;
    }
    for (long i = 0; i < ok; i++) {
        (void)fprintf(f, "%.1f\n", s[i]);
    }
    if (fclose(f) != 0) {
        return 1;
    }
    qsort(s, (size_t)ok, sizeof(s[0]), cmp_d);
    if (ok == 0) {
        (void)printf("lat op=%s n=%ld errors=%ld first_error=%s\n", op, n, errors, strerror(first_err));
        return 1;
    }
    (void)printf("lat op=%s n=%ld p50=%.0f p99=%.0f p99.9=%.0f max=%.0f errors=%ld%s%s\n", op, n, pct(s, ok, 50),
                 pct(s, ok, 99), pct(s, ok, 99.9), s[ok - 1], errors, errors ? " first_error=" : "",
                 errors ? strerror(first_err) : "");
    return errors == 0 ? 0 : 1;
}

static int thru(long bs, long mib, const char *path)
{
    static char buf[1 << 20];
    if (bs < 1 || bs > (long)sizeof(buf) || mib < 1 || mib > 4096) {
        (void)fprintf(stderr, "tether-bench: BS 1..%zu, MIB 1..4096\n", sizeof(buf));
        return 2;
    }
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        (void)fprintf(stderr, "tether-bench: open %s: %s\n", path, strerror(errno));
        return 1;
    }
    long long want = (long long)mib << 20, got = 0;
    long errors = 0;
    double t = now_us();
    while (got < want) {
        ssize_t r = read(fd, buf, (size_t)bs);
        if (r < 0) {
            errors++;
            break;
        }
        if (r == 0) {
            if (lseek(fd, 0, SEEK_SET) != 0) {
                errors++;
                break;
            }
            continue;
        }
        got += r;
    }
    double secs = (now_us() - t) / 1e6;
    (void)close(fd);
    (void)printf("thru bs=%ld mib=%ld seconds=%.3f mib_per_s=%.1f errors=%ld\n", bs, mib, secs,
                 secs > 0 ? ((double)got / 1048576.0) / secs : 0.0, errors);
    return errors == 0 ? 0 : 1;
}

int main(int argc, char **argv)
{
    if (argc == 6 && strcmp(argv[1], "lat") == 0) {
        long n = strtol(argv[3], NULL, 10);
        if (n < 1 || n > BENCH_MAX_N) {
            (void)fprintf(stderr, "tether-bench: N must be 1..%d\n", BENCH_MAX_N);
            return 2;
        }
        return lat(argv[2], n, argv[4], argv[5]);
    }
    if (argc == 5 && strcmp(argv[1], "thru") == 0) {
        return thru(strtol(argv[2], NULL, 10), strtol(argv[3], NULL, 10), argv[4]);
    }
    (void)fprintf(stderr, "usage: tether-bench lat OP N PATH OUTFILE | tether-bench thru BS MIB PATH\n");
    return 2;
}
