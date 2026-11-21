/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Logging and audit (see log.h). On QNX every log line and every audit record also goes to slogger2:
 * buffer set "tetherd" with a buffer "log" and a buffer "audit" (read with `slog2info -b tetherd`).
 * Each process registers its own buffer set; a forked child calls log_after_fork(), which releases the
 * parent's slog2 state (slog2_reset) and registers again. Writes use SLOG2_LIMIT_RETRIES so a busy
 * buffer can never block a caller without bound.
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

#ifdef __QNX__
#include <secpol/secpol.h>
#include <sys/slog2.h>
static slog2_buffer_t g_slog[2]; /* 0: log, 1: audit */
static int g_slog_ok;
#endif

static char g_tag[48] = "tetherd";
static int g_verbose;
static int g_audit_fd = -1;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static void slog_open(void)
{
#ifdef __QNX__
    if (g_slog_ok) {
        g_slog_ok = 0;
        (void)slog2_reset();
    }
    slog2_buffer_set_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.num_buffers = 2;
    cfg.buffer_set_name = "tetherd";
    cfg.verbosity_level = SLOG2_DEBUG1;
    cfg.buffer_config[0].buffer_name = "log";
    cfg.buffer_config[0].num_pages = 4;
    cfg.buffer_config[1].buffer_name = "audit";
    cfg.buffer_config[1].num_pages = 8;
    cfg.max_retries = 64;
    if (slog2_register(&cfg, g_slog, SLOG2_LIMIT_RETRIES | SLOG2_QUIET) == 0) {
        g_slog_ok = 1;
    } else {
        (void)fprintf(stderr, "tetherd: warning: slog2_register failed (%s); logging to stderr and the audit file only. "
                              "fix: check that slogger2 is running\n", strerror(errno));
    }
#endif
}

void log_init(const char *tag, int verbose)
{
    log_set_tag(tag);
    g_verbose = verbose;
    slog_open();
}

void log_after_fork(void)
{
    slog_open();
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
#ifdef __QNX__
    if (g_slog_ok) {
        static const uint8_t sev[] = { SLOG2_ERROR, SLOG2_WARNING, SLOG2_INFO, SLOG2_DEBUG1 };
        (void)slog2f(g_slog[0], 0, sev[level < 0 ? 0 : level > 3 ? 3 : level], "%s: %s", g_tag, msg);
    }
#endif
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
#ifdef __QNX__
    if (g_slog_ok) {
        (void)slog2f(g_slog[1], 0, denied ? SLOG2_WARNING : SLOG2_INFO, "%.*s", (int)(len > 0 ? len - 1 : 0), line);
    }
#endif
    if (denied) {
        line[len > 0 ? len - 1 : 0] = '\0';
        tlog(LOG_WARN, "audit: %s", line);
    }
}

int sec_type_name(char *buf, size_t cap)
{
    if (cap == 0) {
        return 0;
    }
    buf[0] = '\0';
#ifdef __QNX__
    uint32_t id = secpol_type_id();
    if (id == 0) {
        return 0; /* no type (type 0 is "default") */
    }
    /* The docs allow a NULL handle here, but on QNX 8.0 secpol_get_type_name(NULL, ...) fails with EINVAL
     * (measured, docs/DECISIONS.md): open the default policy file explicitly. */
    secpol_file_t *h = secpol_open(NULL, 0);
    const char *name = (h != NULL) ? secpol_get_type_name(h, id) : NULL;
    if (name != NULL) {
        (void)snprintf(buf, cap, "%s", name);
    } else {
        (void)snprintf(buf, cap, "type id %u", (unsigned)id);
    }
    if (h != NULL) {
        secpol_close(h);
    }
    return 1;
#else
    return 0;
#endif
}
