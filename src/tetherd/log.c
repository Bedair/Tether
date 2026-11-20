/*
 * Logging and audit (see log.h).
 */
#include "log.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

static char g_tag[48] = "tetherd";
static int g_verbose;
static int g_audit_fd = -1;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

void log_init(const char *tag, int verbose)
{
    log_set_tag(tag);
    g_verbose = verbose;
}

void log_set_tag(const char *tag)
{
    (void)snprintf(g_tag, sizeof(g_tag), "%s", tag);
}

static void stamp(char *buf, size_t cap)
{
    struct timeval tv;
    (void)gettimeofday(&tv, NULL);
    struct tm tm;
    time_t s = tv.tv_sec;
    if (gmtime_r(&s, &tm) == NULL) {
        (void)snprintf(buf, cap, "?");
        return;
    }
    char base[32];
    (void)strftime(base, sizeof(base), "%Y-%m-%dT%H:%M:%S", &tm);
    (void)snprintf(buf, cap, "%.24s.%03ldZ", base, (long)(tv.tv_usec / 1000) % 1000);
}

void tlog(int level, const char *fmt, ...)
{
    if (level > LOG_INFO + g_verbose) {
        return;
    }
    static const char *const names[] = { "error", "warn", "info", "debug" };
    char msg[768];
    va_list ap;
    va_start(ap, fmt);
    (void)vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    char ts[40];
    stamp(ts, sizeof(ts));
    (void)pthread_mutex_lock(&g_lock);
    (void)fprintf(stderr, "%s %s[%d] %s: %s\n", ts, g_tag, (int)getpid(), names[level < 0 ? 0 : level > 3 ? 3 : level], msg);
    (void)fflush(stderr);
    (void)pthread_mutex_unlock(&g_lock);
}

int audit_open(const char *path)
{
    if (path == NULL || path[0] == '\0') {
        return 0;
    }
    int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0640);
    if (fd < 0) {
        tlog(LOG_ERR, "cannot open audit file %s: %s. fix: create the folder or correct audit.file", path,
             strerror(errno));
        return -1;
    }
    g_audit_fd = fd;
    return 0;
}

void audit(const char *peer, const char *op, const char *path, int result, int denied, uint64_t dur_us,
           const char *detail)
{
    char ts[40];
    stamp(ts, sizeof(ts));
    char line[1600];
    const char *res = (result == 0) ? "ok" : strerror(result);
    int n = snprintf(line, sizeof(line), "%s peer=%s op=%s path=%s result=%s%s dur_us=%llu%s%s\n", ts, peer, op,
                     path != NULL && path[0] != '\0' ? path : "-", denied ? "DENIED:" : "", res,
                     (unsigned long long)dur_us, detail != NULL ? " detail=" : "", detail != NULL ? detail : "");
    if (n < 0) {
        return;
    }
    size_t len = (size_t)n < sizeof(line) ? (size_t)n : sizeof(line) - 1;
    if (g_audit_fd >= 0) {
        ssize_t w = write(g_audit_fd, line, len);
        (void)w; /* audit is best effort: a full disk must not stop service; denials also go to the log */
    }
    if (denied) {
        line[len > 0 ? len - 1 : 0] = '\0';
        tlog(LOG_WARN, "audit: %s", line);
    }
}
