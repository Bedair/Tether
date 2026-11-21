/* SPDX-License-Identifier: Apache-2.0 */
/* Readiness probe for M7.3 (remote select/poll/ionotify), run on node A against paths under /net.
 *   notify-probe MODE COND READ_PATH WRITE_PATH DELAY_MS TIMEOUT_MS
 *     MODE        select | poll | ionotify
 *     COND        in (wait until READ_PATH is readable) | out (until it is writable)
 *     READ_PATH   opened O_RDONLY (COND in) or O_WRONLY (COND out) and waited on
 *     WRITE_PATH  "-" for none, else opened O_RDWR first (so a FIFO has a writer); after DELAY_MS the probe
 *                 writes "tick\n" to it from a second thread (DELAY_MS 0: before waiting; -1: never)
 *   Prints one line:
 *     mode=M cond=C ready=0|1 wait_ms=W [wake_ms=K] [read=N data=D|read_err=E]
 *   wait_ms: from the start of the wait to its end; wake_ms: from the call of write() to the end of the wait
 *   (write over the link to B, B's poll() wakes, the readiness reply back, the event delivered; all on A's
 *   clock). After a readable result the probe reads
 *   once and prints what it got, or the errno name. Exit 0 if the wait ended (ready or timeout), 1 on error.
 */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/neutrino.h>
#include <sys/iomsg.h>
#include <sys/select.h>

static int wfd = -1;
static long delay_ms;
static volatile uint64_t written_us; /* when write() was called; 0 if never */

static uint64_t now_us(void)
{
    struct timespec ts;
    (void)clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

static const char *ename(int e)
{
    switch (e) {
    case ENOTCONN: return "ENOTCONN";
    case EBADF: return "EBADF";
    case EACCES: return "EACCES";
    case EAGAIN: return "EAGAIN";
    case EINTR: return "EINTR";
    case ETIMEDOUT: return "ETIMEDOUT";
    case EHOSTDOWN: return "EHOSTDOWN";
    default: return strerror(e);
    }
}

static void do_write(void)
{
    written_us = now_us();
    if (write(wfd, "tick\n", 5) != 5) {
        (void)fprintf(stderr, "notify-probe: write: %s\n", strerror(errno));
    }
}

static void *writer(void *arg)
{
    (void)arg;
    struct timespec ts = { delay_ms / 1000, (delay_ms % 1000) * 1000000L };
    (void)nanosleep(&ts, NULL);
    do_write();
    return NULL;
}

/* Returns 1 ready, 0 timeout, -1 error. */
static int wait_select(int fd, int out, long timeout_ms)
{
    fd_set s;
    FD_ZERO(&s);
    FD_SET(fd, &s);
    struct timeval tv = { timeout_ms / 1000, (timeout_ms % 1000) * 1000 };
    int n = select(fd + 1, out ? NULL : &s, out ? &s : NULL, NULL, &tv);
    return n < 0 ? -1 : n > 0;
}

static int wait_poll(int fd, int out, long timeout_ms)
{
    struct pollfd pf = { fd, (short)(out ? POLLOUT : POLLIN), 0 };
    int n = poll(&pf, 1, (int)timeout_ms);
    return n < 0 ? -1 : n > 0;
}

static int wait_ionotify(int fd, int out, long timeout_ms)
{
    int chid = ChannelCreate(_NTO_CHF_PRIVATE);
    int coid = chid == -1 ? -1 : ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    if (coid == -1) {
        (void)fprintf(stderr, "notify-probe: channel: %s\n", strerror(errno));
        return -1;
    }
    struct sigevent ev;
    SIGEV_PULSE_INIT(&ev, coid, SIGEV_PULSE_PRIO_INHERIT, _PULSE_CODE_MINAVAIL, 0);
    if (MsgRegisterEvent(&ev, fd) == -1) {
        (void)fprintf(stderr, "notify-probe: MsgRegisterEvent: %s\n", strerror(errno));
        return -1;
    }
    int cond = out ? _NOTIFY_COND_OUTPUT : _NOTIFY_COND_INPUT;
    int r = ionotify(fd, _NOTIFY_ACTION_POLLARM, cond, &ev);
    if (r == -1) {
        (void)fprintf(stderr, "notify-probe: ionotify: %s\n", strerror(errno));
        return -1;
    }
    if (r & cond) {
        return 1; /* already met: nothing armed */
    }
    struct _pulse pulse;
    uint64_t ns = (uint64_t)timeout_ms * 1000000u;
    (void)TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_RECEIVE, NULL, &ns, NULL);
    if (MsgReceivePulse(chid, &pulse, sizeof(pulse), NULL) == -1) {
        return errno == ETIMEDOUT ? 0 : -1;
    }
    return pulse.code == _PULSE_CODE_MINAVAIL;
}

int main(int argc, char **argv)
{
    if (argc != 7) {
        (void)fprintf(stderr, "usage: notify-probe select|poll|ionotify in|out READ_PATH WRITE_PATH|- DELAY_MS TIMEOUT_MS\n");
        return 2;
    }
    const char *mode = argv[1];
    int out = strcmp(argv[2], "out") == 0;
    delay_ms = strtol(argv[5], NULL, 10);
    long timeout_ms = strtol(argv[6], NULL, 10);
    if (strcmp(argv[4], "-") != 0) {
        wfd = open(argv[4], O_RDWR);
        if (wfd == -1) {
            (void)fprintf(stderr, "notify-probe: open %s: %s\n", argv[4], strerror(errno));
            return 1;
        }
    }
    int fd = open(argv[3], out ? O_WRONLY : O_RDONLY);
    if (fd == -1) {
        (void)fprintf(stderr, "notify-probe: open %s: %s\n", argv[3], strerror(errno));
        return 1;
    }
    pthread_t th;
    int have_thread = 0;
    if (wfd != -1 && delay_ms == 0) {
        do_write();
    } else if (wfd != -1 && delay_ms > 0) {
        have_thread = pthread_create(&th, NULL, writer, NULL) == 0;
    }
    uint64_t t0 = now_us();
    int r = strcmp(mode, "select") == 0 ? wait_select(fd, out, timeout_ms)
          : strcmp(mode, "poll") == 0   ? wait_poll(fd, out, timeout_ms)
                                        : wait_ionotify(fd, out, timeout_ms);
    uint64_t t1 = now_us();
    if (r < 0) {
        (void)printf("mode=%s cond=%s error=%s\n", mode, argv[2], ename(errno));
        return 1;
    }
    (void)printf("mode=%s cond=%s ready=%d wait_ms=%.1f", mode, argv[2], r, (double)(t1 - t0) / 1000.0);
    uint64_t w = written_us;
    if (w != 0 && t1 >= w) {
        (void)printf(" wake_ms=%.1f", (double)(t1 - w) / 1000.0);
    }
    if (r == 1 && !out) {
        char buf[64];
        ssize_t n = read(fd, buf, sizeof(buf) - 1);
        if (n < 0) {
            (void)printf(" read_err=%s", ename(errno));
        } else {
            buf[n] = '\0';
            buf[strcspn(buf, "\n")] = '\0';
            (void)printf(" read=%zd data=%s", n, buf);
        }
    }
    (void)printf("\n");
    if (have_thread) {
        (void)pthread_join(th, NULL);
    }
    return 0;
}
