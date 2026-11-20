/*
 * Logging and audit. Log lines go to stderr (and slog2 on QNX); audit records go to the policy's audit
 * file (one line per request: time, peer, operation, path, result, duration) and, for denials, also to
 * the log. Never log key material or request data.
 */
#ifndef TETHER_LOG_H
#define TETHER_LOG_H

#include <stdint.h>

enum { LOG_ERR = 0, LOG_WARN = 1, LOG_INFO = 2, LOG_DEBUG = 3 };

void log_init(const char *tag, int verbose);
void log_set_tag(const char *tag);
void tlog(int level, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

/* Open the audit file (append). Returns 0 or -1 (message logged). NULL or "" disables the file. */
int  audit_open(const char *path);
/* result: 0 = ok, else a local errno. denied = refused by policy or limits. */
void audit(const char *peer, const char *op, const char *path, int result, int denied, uint64_t dur_us,
           const char *detail);

#endif
