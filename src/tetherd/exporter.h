/* SPDX-License-Identifier: Apache-2.0 */
/* Exporter role of tetherd: serve this node's exports to authenticated peers (see exporter.c). */
#ifndef TETHER_EXPORTER_H
#define TETHER_EXPORTER_H

#include <openssl/ssl.h>

#include "policy.h"
#include "tls.h"

/* Accept connections forever (forks a worker per connection). Returns only on a fatal error. */
int exporter_run(const struct tether_policy *pol, SSL_CTX *ctx);

#endif
