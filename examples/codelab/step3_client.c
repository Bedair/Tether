/* SPDX-License-Identifier: Apache-2.0 */
/* Codelab step 3 client: one read, and how it ended (docs/CODELAB.md).
 *
 *   step3_client PATH          read once; wait as long as the server lets us
 *   step3_client -t MS PATH    read once, but give up after MS milliseconds with TimerTimeout()
 *
 * Prints the result and the time taken, rounded to tenths of a second.
 * Build: qcc -Vgcc_ntox86_64 -std=gnu17 -Wall -Wextra -Werror -o step3_client step3_client.c
 */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/neutrino.h>

static double now_s(void)
{
    struct timespec ts;
    (void)clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

int main(int argc, char **argv)
{
    uint64_t timeout_ms = 0;
    int a = 1;
    if (argc == 4 && strcmp(argv[1], "-t") == 0) {
        timeout_ms = strtoull(argv[2], NULL, 10);
        a = 3;
    }
    if (a != argc - 1 || (a == 3 && timeout_ms == 0)) {
        fprintf(stderr, "usage: step3_client [-t MS] PATH\n");
        return 2;
    }
    int fd = open(argv[a], O_RDONLY);
    if (fd == -1) {
        printf("open %s: %s\n", argv[a], strerror(errno));
        return 1;
    }
    char buf[256];
    double t0 = now_s();
    if (timeout_ms > 0) {
        /* Bound our next blocking kernel call: the read's message to the server and its reply. */
        uint64_t ns = timeout_ms * 1000000u;
        (void)TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, NULL, &ns, NULL);
    }
    ssize_t n = read(fd, buf, sizeof(buf));
    int e = errno;
    /* Whole tenths, cut not rounded: "2.0 s" means at least 2.0 and under 2.1 s, so a deadline that fires a
     * few milliseconds late (normal on a loaded QEMU node) still prints the deadline it kept. */
    long tenths = (long)((now_s() - t0) * 10.0);
    if (n >= 0) {
        printf("read %zd bytes after %ld.%ld s\n", n, tenths / 10, tenths % 10);
    } else {
        printf("read failed after %ld.%ld s: %s (%s)\n", tenths / 10, tenths % 10, strerror(e),
               e == ETIMEDOUT ? "ETIMEDOUT" : e == EINTR ? "EINTR" : "other");
    }
    (void)close(fd);
    return n >= 0 ? 0 : 1;
}
