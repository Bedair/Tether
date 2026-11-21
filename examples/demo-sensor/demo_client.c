/* SPDX-License-Identifier: Apache-2.0 */
/*
 * demo-client: an ordinary QNX program for /dev/demo_sensor. It knows nothing about Tether: point it at
 * /dev/demo_sensor on the sensor's node, or at /net/<node>/dev/demo_sensor from any other node.
 *   demo-client PATH read             one reading
 *   demo-client PATH watch N MS       N readings, MS apart, with the time each one took
 *   demo-client PATH stats            devctl DCMD_DEMO_GET_STATS
 *   demo-client PATH rate HZ          devctl DCMD_DEMO_SET_RATE
 *   demo-client PATH reset            devctl DCMD_DEMO_RESET
 *   demo-client PATH calibrate MILLI  devctl DCMD_DEMO_CALIBRATE
 *   demo-client PATH rtt N            N open+read+close round trips: p50/p99/p99.9/max in microseconds
 * Exit status 0 on success, 1 on an error (printed with its errno name).
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <devctl.h>

#include "demo_sensor.h"

static double now_us(void)
{
    struct timespec ts;
    (void)clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e6 + (double)ts.tv_nsec / 1e3;
}

static int fail(const char *what, int e)
{
    (void)printf("%s: %s (errno %d)\n", what, strerror(e), e);
    return 1;
}

static int one_read(const char *path, char *buf, size_t cap)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        return -errno;
    }
    ssize_t n = read(fd, buf, cap - 1);
    int e = errno;
    (void)close(fd);
    if (n < 0) {
        return -e;
    }
    buf[n] = '\0';
    return (int)n;
}

static int cmp_d(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        (void)fprintf(stderr, "usage: demo-client PATH read|watch N MS|stats|rate HZ|reset|calibrate MILLI|rtt N\n");
        return 2;
    }
    const char *path = argv[1], *cmd = argv[2];
    long arg = (argc > 3) ? strtol(argv[3], NULL, 10) : 0;
    char buf[256];
    if (strcmp(cmd, "read") == 0) {
        int n = one_read(path, buf, sizeof(buf));
        if (n < 0) {
            return fail("read", -n);
        }
        (void)fputs(buf, stdout);
        return 0;
    }
    if (strcmp(cmd, "watch") == 0) {
        long gap = (argc > 4) ? strtol(argv[4], NULL, 10) : 200;
        int bad = 0;
        for (long i = 0; i < (arg > 0 ? arg : 10); i++) {
            double t0 = now_us();
            int n = one_read(path, buf, sizeof(buf));
            double us = now_us() - t0;
            if (n < 0) {
                (void)printf("%ld: %s (errno %d) after %.1f ms\n", i, strerror(-n), -n, us / 1000.0);
                bad = 1;
            } else {
                buf[strcspn(buf, "\n")] = '\0';
                (void)printf("%ld: %s (%.2f ms)\n", i, buf, us / 1000.0);
            }
            (void)fflush(stdout);
            struct timespec ts = { gap / 1000, (gap % 1000) * 1000000L };
            (void)nanosleep(&ts, NULL);
        }
        return bad;
    }
    if (strcmp(cmd, "rtt") == 0) {
        long n = arg > 0 ? arg : 1000;
        double *v = malloc((size_t)n * sizeof(double));
        if (v == NULL) {
            return 1;
        }
        for (long i = 0; i < n; i++) {
            double t0 = now_us();
            int r = one_read(path, buf, sizeof(buf));
            v[i] = now_us() - t0;
            if (r < 0) {
                free(v);
                return fail("rtt read", -r);
            }
        }
        qsort(v, (size_t)n, sizeof(double), cmp_d);
        (void)printf("rtt %s n=%ld open+read+close us: p50=%.0f p99=%.0f p99.9=%.0f max=%.0f\n", path, n,
                     v[n / 2], v[(n * 99) / 100], v[(n * 999) / 1000], v[n - 1]);
        free(v);
        return 0;
    }
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        return fail("open", errno);
    }
    int e = EINVAL;
    if (strcmp(cmd, "stats") == 0) {
        struct demo_sensor_stats st;
        e = devctl(fd, (int)DCMD_DEMO_GET_STATS, &st, sizeof(st), NULL);
        if (e == EOK) {
            (void)printf("stats: reads=%u devctls=%u rate_hz=%u last_temp_c=%d.%03d\n", st.reads, st.devctls,
                         st.rate_hz, st.last_milli_c / 1000, abs(st.last_milli_c % 1000));
        }
    } else if (strcmp(cmd, "rate") == 0) {
        uint32_t r = (uint32_t)arg;
        e = devctl(fd, (int)DCMD_DEMO_SET_RATE, &r, sizeof(r), NULL);
        if (e == EOK) {
            (void)printf("rate set to %u Hz\n", r);
        }
    } else if (strcmp(cmd, "reset") == 0) {
        e = devctl(fd, (int)DCMD_DEMO_RESET, NULL, 0, NULL);
        if (e == EOK) {
            (void)printf("counters reset\n");
        }
    } else if (strcmp(cmd, "calibrate") == 0) {
        int32_t c = (int32_t)arg;
        e = devctl(fd, (int)DCMD_DEMO_CALIBRATE, &c, sizeof(c), NULL);
        if (e == EOK) {
            (void)printf("calibration offset set to %d milli-C\n", c);
        }
    }
    (void)close(fd);
    return (e == EOK) ? 0 : fail(cmd, e);
}
