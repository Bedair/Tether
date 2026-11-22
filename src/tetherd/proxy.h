/* SPDX-License-Identifier: Apache-2.0 */
/* Proxy role of tetherd: /net/<peer> resource managers forwarding to peers (see proxy.c). */
#ifndef TETHER_PROXY_H
#define TETHER_PROXY_H

#include <openssl/ssl.h>

#include "policy.h"
#include "tls.h"

int proxy_count_peers(const struct tether_policy *pol); /* peers with an address */
/* Read-ahead on regular files (M9.2), on by default; call before proxy_start(). */
void proxy_set_readahead(int on);
/* Attach /net/<peer> for every such peer and start the connectors. Returns 0 or -1 (logged). */
int proxy_start(const struct tether_policy *pol, SSL_CTX *ctx);
/* Serve client requests forever (thread pool). */
int proxy_run(void);

#endif
