#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# M7.1 static check: the wire format cannot depend on the machine's struct layout or byte order.
#   1. proto.c/proto.h include only standard C and POSIX headers (no QNX or OS-specific headers);
#   2. proto.c has no packed structs, no host byte-order helpers (htonl ...), no casts of byte pointers
#      to wider integer pointers, and its only memcpy copies raw byte strings (wr_bytes);
#   3. no other module of tetherd or tether shifts integers into bytes itself, so every wire byte goes
#      through proto.c (tests/tools/evil_peer.c writes malformed frames on purpose and is not checked).
# The checks are run on the real sources, then on mutated copies to show each one catches its fault.
set -u
cd "$(dirname "$0")/../.." || exit 1
pass=0
fail=0
ok() { echo "PASS: $1"; pass=$((pass + 1)); }
no() { echo "FAIL: $1"; fail=$((fail + 1)); }

# check_codec <proto.c> <proto.h>: prints problems, returns 1 if any.
check_codec() {
    local c=$1 h=$2 r=0
    local bad_inc
    bad_inc=$(grep -hE '^#include' "$c" "$h" | grep -vE '^#include (<(errno|fcntl|string|stddef|stdint)\.h>|<sys/stat\.h>|"proto\.h")$')
    if [ -n "$bad_inc" ]; then echo "codec includes a non-standard header: $bad_inc"; r=1; fi
    if grep -nE '__attribute__|#pragma +pack|\b(hton|ntoh)(s|l|ll)\b|\bbe(16|32|64)toh\b|\bhtobe(16|32|64)\b' "$c" "$h"; then
        echo "codec uses packed structs or host byte-order helpers"; r=1
    fi
    if grep -nE '\((const +)?u?int(16|32|64)_t *\*\)' "$c"; then
        echo "codec casts a pointer to a wider integer type (layout and alignment dependent)"; r=1
    fi
    local mc
    mc=$(grep -cE '\bmemcpy\(' "$c")
    if [ "$mc" != 1 ] || ! grep -qE 'memcpy\(w->p \+ w->pos, src, k\)' "$c"; then
        echo "codec has $mc memcpy call(s); only wr_bytes may copy (raw byte strings)"; r=1
    fi
    return $r
}

# check_modules <files...>: no hand-made byte shifting outside the codec.
check_modules() {
    if grep -nE '\(uint8_t\) *\([a-z_>.-]+ *>> *(8|16|24|32|40|48|56)\)|<< *(24|56)' "$@"; then
        echo "a module encodes integers into bytes itself; use the proto.c encoders"; return 1
    fi
    return 0
}

mods=(src/tetherd/proxy.c src/tetherd/exporter.c src/tetherd/link.c src/tetherd/tls.c src/tetherd/main.c
      src/tetherd/log.c src/tetherd/policy.c src/tether/*.c)

if o=$(check_codec src/tetherd/proto.c src/tetherd/proto.h); then ok "proto.c/proto.h: standard headers, byte-wise access only"; else no "proto.c: $o"; fi
if o=$(check_modules "${mods[@]}"); then ok "no module outside proto.c writes wire integers by hand (${#mods[@]} files)"; else no "$o"; fi

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mut() { # name sed-expression expected-text
    cp src/tetherd/proto.c "$tmp/proto.c"
    cp src/tetherd/proto.h "$tmp/proto.h"
    sed -i "$2" "$tmp/proto.c"
    if cmp -s src/tetherd/proto.c "$tmp/proto.c"; then no "mutation '$1' did not change the file"; return; fi
    local o
    if o=$(check_codec "$tmp/proto.c" "$tmp/proto.h"); then no "mutation '$1' is not caught"
    elif grep -qF "$3" <<< "$o"; then ok "mutation '$1' is caught"
    else no "mutation '$1': unexpected message: $o"; fi
}
mut "QNX header" 's|#include <string.h>|#include <string.h>\n#include <sys/neutrino.h>|' "non-standard header"
mut "htonl" 's|return (uint32_t)q\[0\] << 24|return ntohl(*q) \| (uint32_t)q[0] << 24|' "byte-order helpers"
mut "pointer cast" 's|const uint8_t \*q = r->p + r->pos;|const uint8_t *q = r->p + r->pos; (void)*(const uint32_t *)q;|' "wider integer type"
mut "struct memcpy" 's|^void tp_stat_put(const struct tp_stat \*s, uint8_t out\[TP_STAT_LEN\])$|&\n{ memcpy(out, s, TP_STAT_LEN); }\nstatic void unused_put(const struct tp_stat *s, uint8_t out[TP_STAT_LEN])|' "only wr_bytes may copy"
printf 'static void f(uint8_t *h, uint32_t v) { h[0] = (uint8_t)(v >> 24); }\n' > "$tmp/mod.c"
if o=$(check_modules "$tmp/mod.c"); then no "hand-made encoding in a module is not caught"; else ok "hand-made encoding in a module is caught"; fi

echo "test_wire_portable: $pass passed, $fail failed"
[ "$fail" = 0 ]
