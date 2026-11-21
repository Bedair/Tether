/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Logging and audit. Log lines go to stderr and, on QNX, to slog2 (buffer set "tetherd", buffer "log");
 * audit records go to the policy's audit file (one line per request: time, peer, operation, path, result,
 * duration), to slog2 (buffer "audit") and, for denials, also to the log. Never log key material or request data.
 */
#ifndef TETHER_LOG_H
#define TETHER_LOG_H

#include <stddef.h>
#include <stdint.h>

enum { LOG_ERR = 0, LOG_WARN = 1, LOG_INFO = 2, LOG_DEBUG = 3 };

void log_init(const char *tag, int verbose);
void log_set_tag(const char *tag);
/* Call in a forked child before logging: gives the child its own slog2 buffer set (QNX). */
void log_after_fork(void);
void tlog(int level, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

/* QNX security policy type of this process (M7.2): returns 1 and writes its name to buf if the process
 * runs with a type (`on -T`), 0 if it has none (or no policy is loaded). Used to name the policy rule to
 * add when a call is refused. */
int  sec_type_name(char *buf, size_t cap);

/* Open the audit file (append). Returns 0 or -1 (message logged). NULL or "" disables the file. */
int  audit_open(const char *path);
/* result: 0 = ok, else a local errno. denied = refused by policy or limits. */
void audit(const char *peer, const char *op, const char *path, int result, int denied, uint64_t dur_us,
           const char *detail);

#endif
