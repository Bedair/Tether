/* SPDX-License-Identifier: Apache-2.0 */
/* Reproduce the EBUSY from QNX's pipe manager without Tether (M5.2 investigation, BLOCKERS.md).
 *   fifo_busy FIFO N MODE
 * Starts N threads that block in open(FIFO, O_RDONLY). After 1 s it releases them all at once, then
 * starts N more threads that open the FIFO while the first ones are being released.
 *   MODE signal: release by SIGUSR2 to every blocked thread (what Tether's deadline does)
 *   MODE interleave: like signal, but each interrupted thread is followed at once by one new opener
 *        (what Tether's request window does: a freed slot is used by the next waiting request)
 *   MODE writer: release by opening a writer (O_WRONLY), held until the end
 * Prints one line per result (errno name or ok) with a count, for each batch. Bounded: an opener still
 * blocked 3 s after the release is reported as "still blocked" (seen once on B: 2 of 32 stayed blocked in
 * the pipe manager with a writer open) and the process exits, which ends it. Exit 0. */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define MAXT 128
static const char *path;
static int res[2][MAXT];
static int done[2][MAXT]; /* set with __atomic_store_n by the opener when its open() returned */
struct arg { int batch; int idx; };
static pthread_t th[2][MAXT];
static struct arg args[2][MAXT];

static void on_usr2(int s) { (void)s; }

static void *opener(void *p)
{
    struct arg *a = p;
    int fd = open(path, O_RDONLY);
    res[a->batch][a->idx] = fd >= 0 ? 0 : errno;
    __atomic_store_n(&done[a->batch][a->idx], 1, __ATOMIC_RELEASE);
    if (fd >= 0) {
        (void)close(fd);
    }
    return NULL;
}

static void sleep_ms(long ms)
{
    struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };
    (void)nanosleep(&ts, NULL);
}

static void report(int b, int n)
{
    int seen[256] = { 0 };
    int blocked = 0;
    for (int i = 0; i < n; i++) {
        if (__atomic_load_n(&done[b][i], __ATOMIC_ACQUIRE)) {
            seen[res[b][i] & 255]++;
        } else {
            blocked++;
        }
    }
    if (blocked != 0) {
        printf("batch=%d result=still blocked after 3 s count=%d\n", b + 1, blocked);
    }
    for (int e = 0; e < 256; e++) {
        if (seen[e] != 0) {
            printf("batch=%d result=%s count=%d\n", b + 1, e == 0 ? "ok" : strerror(e), seen[e]);
        }
    }
}

int main(int argc, char **argv)
{
    if (argc != 4) {
        fprintf(stderr, "usage: fifo_busy FIFO N signal|writer\n");
        return 2;
    }
    path = argv[1];
    int n = atoi(argv[2]);
    if (n < 1 || n > MAXT) {
        fprintf(stderr, "fifo_busy: N must be 1..%d\n", MAXT);
        return 2;
    }
    int inter = strcmp(argv[3], "interleave") == 0;
    int sig = inter || strcmp(argv[3], "signal") == 0;
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_usr2; /* no SA_RESTART: the blocked open() returns EINTR */
    if (sigaction(SIGUSR2, &sa, NULL) != 0) {
        perror("sigaction");
        return 1;
    }
    for (int i = 0; i < n; i++) {
        args[0][i] = (struct arg){ 0, i };
        if (pthread_create(&th[0][i], NULL, opener, &args[0][i]) != 0) {
            perror("pthread_create");
            return 1;
        }
    }
    sleep_ms(1000);
    int wfd = -1;
    if (inter) {
        for (int i = 0; i < n; i++) {
            (void)pthread_kill(th[0][i], SIGUSR2);
            args[1][i] = (struct arg){ 1, i };
            if (pthread_create(&th[1][i], NULL, opener, &args[1][i]) != 0) {
                perror("pthread_create");
                return 1;
            }
        }
    } else if (sig) {
        for (int i = 0; i < n; i++) {
            (void)pthread_kill(th[0][i], SIGUSR2);
        }
    } else {
        wfd = open(path, O_WRONLY);
        if (wfd < 0) {
            perror("open writer");
            return 1;
        }
    }
    for (int i = 0; i < n && !inter; i++) {
        args[1][i] = (struct arg){ 1, i };
        if (pthread_create(&th[1][i], NULL, opener, &args[1][i]) != 0) {
            perror("pthread_create");
            return 1;
        }
    }
    if (sig) {
        sleep_ms(1000);
        wfd = open(path, O_WRONLY | O_NONBLOCK); /* a writer for the second batch, if a reader waits */
        if (wfd < 0) {
            int rd = open(path, O_RDWR); /* nobody waiting: release whatever is left */
            if (rd >= 0) {
                sleep_ms(200);
                (void)close(rd);
            }
        }
    }
    /* Wait at most 3 s for every opener; never join a thread that may stay blocked. */
    for (int t = 0; t < 300; t++) {
        int left = 0;
        for (int b = 0; b < 2; b++) {
            for (int i = 0; i < n; i++) {
                left += !__atomic_load_n(&done[b][i], __ATOMIC_ACQUIRE);
            }
        }
        if (left == 0) {
            break;
        }
        sleep_ms(10);
    }
    if (wfd >= 0) {
        (void)close(wfd);
    }
    report(0, n);
    report(1, n);
    return 0;
}
