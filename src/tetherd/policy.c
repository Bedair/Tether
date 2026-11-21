/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Tether policy parser and validator (see policy.h and docs/POLICY.md).
 *
 * Stage 1 reads a strict YAML subset into a small tree held in a fixed arena:
 *   - block mappings "key: value" / "key:" + indented block, block sequences "- item"
 *     (an item may itself start a mapping: "- path: /dev/x" with more keys below at the same column)
 *   - single-line flow sequences [a, b] and flow mappings {k: v, k2: v2}, nesting allowed
 *   - plain, 'single' and "double" quoted scalars; comments start with '#' at the line start or after a space
 *   - spaces only (a tab in the indentation is an error), duplicate keys are an error
 * Stage 2 validates the tree into struct tether_policy. Unknown keys are errors (typos must not
 * silently weaken a policy).
 */
#include "policy.h"
#include "proto.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "demo_sensor.h"

/* ---------- tree ---------- */

#define Y_MAX_NODES  4096
#define Y_MAX_DEPTH  16

enum ytype { Y_SCALAR, Y_MAP, Y_SEQ };

struct ynode {
    enum ytype type;
    int        line;
    const char *key;    /* set for entries of a map */
    const char *val;    /* scalars */
    int        first;   /* first child index or -1 */
    int        next;    /* next sibling index or -1 */
};

struct yline {
    int  indent;
    int  lineno;
    char *text;         /* content after the indentation, comment and trailing spaces removed */
};

struct yp {
    const char  *fname;
    char        *buf;   /* writable copy of the file; scalars point into it or into sbuf */
    struct yline *lines;
    int          nlines, cur;
    struct ynode nodes[Y_MAX_NODES];
    int          nnodes;
    char        *sbuf;  /* storage for unquoted/unescaped scalars */
    size_t       sused, scap;
    char        *err;
    size_t       errcap;
    int          failed;
};

static int fail(struct yp *y, int line, const char *fmt, ...)
{
    if (y->failed) {
        return -1;
    }
    y->failed = 1;
    int n = snprintf(y->err, y->errcap, "%s:%d: ", y->fname, line);
    if (n < 0 || (size_t)n >= y->errcap) {
        return -1;
    }
    va_list ap;
    va_start(ap, fmt);
    (void)vsnprintf(y->err + n, y->errcap - (size_t)n, fmt, ap);
    va_end(ap);
    return -1;
}

static int node_new(struct yp *y, enum ytype t, int line)
{
    if (y->nnodes >= Y_MAX_NODES) {
        return fail(y, line, "policy too large: more than %d values. fix: split it or remove unused entries", Y_MAX_NODES);
    }
    struct ynode *n = &y->nodes[y->nnodes];
    memset(n, 0, sizeof(*n));
    n->type = t;
    n->line = line;
    n->first = -1;
    n->next = -1;
    return y->nnodes++;
}

static void child_add(struct yp *y, int parent, int child, int *last)
{
    if (*last < 0) {
        y->nodes[parent].first = child;
    } else {
        y->nodes[*last].next = child;
    }
    *last = child;
}

static char *sdup(struct yp *y, const char *s, size_t n)
{
    if (y->scap - y->sused < n + 1) {
        return NULL;
    }
    char *d = y->sbuf + y->sused;
    memcpy(d, s, n);
    d[n] = '\0';
    y->sused += n + 1;
    return d;
}

/* ---------- lines ---------- */

static int split_lines(struct yp *y)
{
    int cap = 1;
    for (char *c = y->buf; *c != '\0'; c++) {
        cap += (*c == '\n');
    }
    y->lines = calloc((size_t)cap, sizeof(*y->lines));
    if (y->lines == NULL) {
        return fail(y, 0, "out of memory");
    }
    char *s = y->buf;
    int lineno = 0;
    while (*s != '\0') {
        lineno++;
        char *e = strchr(s, '\n');
        char *next = (e != NULL) ? e + 1 : s + strlen(s);
        if (e != NULL) {
            *e = '\0';
        }
        int indent = 0;
        while (s[indent] == ' ') {
            indent++;
        }
        if (s[indent] == '\t') {
            return fail(y, lineno, "tab character in the indentation. fix: indent with spaces only");
        }
        char *t = s + indent;
        /* Remove a comment: '#' at the start or after a space, outside quotes. */
        char q = 0;
        for (char *c = t; *c != '\0'; c++) {
            if (q != 0) {
                if (*c == '\\' && q == '"' && c[1] != '\0') {
                    c++;
                } else if (*c == q) {
                    q = 0;
                }
            } else if (*c == '"' || *c == '\'') {
                q = *c;
            } else if (*c == '#' && (c == t || c[-1] == ' ')) {
                *c = '\0';
                break;
            }
        }
        size_t len = strlen(t);
        while (len > 0 && (t[len - 1] == ' ' || t[len - 1] == '\r' || t[len - 1] == '\t')) {
            t[--len] = '\0';
        }
        for (char *c = t; *c != '\0'; c++) {
            if ((unsigned char)*c < 0x20 && *c != '\t') {
                return fail(y, lineno, "control character in the file. fix: save it as plain UTF-8 text");
            }
        }
        if (len > 0 && strcmp(t, "---") != 0) {
            y->lines[y->nlines].indent = indent;
            y->lines[y->nlines].lineno = lineno;
            y->lines[y->nlines].text = t;
            y->nlines++;
        }
        s = next;
    }
    return 0;
}

/* ---------- scalars and flow collections ---------- */

static void skip_sp(const char **s)
{
    while (**s == ' ') {
        (*s)++;
    }
}

/* Parse a scalar starting at *s, stopping at one of `stops` (outside quotes) or the end.
 * Returns the stored string, or NULL after fail(). */
static const char *parse_scalar(struct yp *y, int line, const char **s, const char *stops)
{
    skip_sp(s);
    const char *p = *s;
    if (*p == '"' || *p == '\'') {
        char q = *p++;
        char tmp[POL_PATH_MAX + 2];
        size_t n = 0;
        while (*p != '\0' && *p != q) {
            char c = *p++;
            if (q == '"' && c == '\\') {
                c = *p++;
                if (c != '"' && c != '\\') {
                    fail(y, line, "unsupported escape '\\%c' in a quoted string. fix: only \\\" and \\\\ are allowed", c != '\0' ? c : '0');
                    return NULL;
                }
            }
            if (n >= sizeof(tmp) - 1) {
                fail(y, line, "value longer than %u characters. fix: shorten it", POL_PATH_MAX);
                return NULL;
            }
            tmp[n++] = c;
        }
        if (*p != q) {
            fail(y, line, "missing closing %c quote. fix: close the quoted string on the same line", q);
            return NULL;
        }
        p++;
        skip_sp(&p);
        if (*p != '\0' && strchr(stops, *p) == NULL) {
            fail(y, line, "unexpected text after a quoted value: '%s'. fix: remove it or quote the whole value", p);
            return NULL;
        }
        *s = p;
        const char *d = sdup(y, tmp, n);
        if (d == NULL) {
            fail(y, line, "out of memory");
        }
        return d;
    }
    const char *start = p;
    while (*p != '\0' && strchr(stops, *p) == NULL) {
        if (*p == '[' || *p == ']' || *p == '{' || *p == '}' || *p == '"' || *p == '\'') {
            fail(y, line, "unexpected '%c' in a plain value. fix: quote the value", *p);
            return NULL;
        }
        p++;
    }
    const char *end = p;
    while (end > start && end[-1] == ' ') {
        end--;
    }
    *s = p;
    const char *d = sdup(y, start, (size_t)(end - start));
    if (d == NULL) {
        fail(y, line, "out of memory");
    }
    return d;
}

static int parse_flow(struct yp *y, int line, const char **s, int depth);

/* A value inside a flow collection: nested flow or scalar. */
static int parse_flow_value(struct yp *y, int line, const char **s, const char *stops, int depth)
{
    skip_sp(s);
    if (**s == '[' || **s == '{') {
        return parse_flow(y, line, s, depth + 1);
    }
    const char *v = parse_scalar(y, line, s, stops);
    if (v == NULL) {
        return -1;
    }
    if (*v == '\0') {
        return fail(y, line, "empty value in a [list] or {map}. fix: remove the extra comma or add the value");
    }
    int n = node_new(y, Y_SCALAR, line);
    if (n >= 0) {
        y->nodes[n].val = v;
    }
    return n;
}

static int key_seen(struct yp *y, int map, const char *key)
{
    for (int c = y->nodes[map].first; c >= 0; c = y->nodes[c].next) {
        if (strcmp(y->nodes[c].key, key) == 0) {
            return 1;
        }
    }
    return 0;
}

static int parse_flow(struct yp *y, int line, const char **s, int depth)
{
    if (depth > Y_MAX_DEPTH) {
        return fail(y, line, "values nested too deeply. fix: flatten the structure");
    }
    char open = **s;
    char close = (open == '[') ? ']' : '}';
    (*s)++;
    int n = node_new(y, open == '[' ? Y_SEQ : Y_MAP, line);
    if (n < 0) {
        return -1;
    }
    int last = -1;
    skip_sp(s);
    if (**s == close) {
        (*s)++;
        return n;
    }
    for (;;) {
        const char *key = NULL;
        if (open == '{') {
            key = parse_scalar(y, line, s, ":,}");
            if (key == NULL) {
                return -1;
            }
            if (**s != ':' || *key == '\0') {
                return fail(y, line, "expected 'key: value' inside {...}. fix: write {name: value, other: value}");
            }
            (*s)++;
            if (key_seen(y, n, key)) {
                return fail(y, line, "duplicate key '%s'. fix: keep only one", key);
            }
        }
        int c = parse_flow_value(y, line, s, open == '[' ? ",]" : ",}", depth);
        if (c < 0) {
            return -1;
        }
        y->nodes[c].key = key;
        child_add(y, n, c, &last);
        skip_sp(s);
        if (**s == ',') {
            (*s)++;
            continue;
        }
        if (**s == close) {
            (*s)++;
            return n;
        }
        return fail(y, line, "expected ',' or '%c' in a flow collection. fix: close the %c...%c on the same line",
                    close, open, close);
    }
}

/* ---------- block structure ---------- */

static int parse_block(struct yp *y, int indent, int depth);

/* Value after "key:" or "- ": inline scalar/flow, or (if empty) a nested block on the following lines. */
static int parse_value(struct yp *y, const char *rest, int line, int parent_indent, int depth)
{
    const char *s = rest;
    skip_sp(&s);
    if (*s == '\0') {
        if (y->cur < y->nlines && y->lines[y->cur].indent > parent_indent) {
            return parse_block(y, y->lines[y->cur].indent, depth + 1);
        }
        /* "- " items may continue at the same indent as the dash (YAML allows it). */
        if (y->cur < y->nlines && y->lines[y->cur].indent == parent_indent &&
            strncmp(y->lines[y->cur].text, "- ", 2) == 0) {
            return parse_block(y, parent_indent, depth + 1);
        }
        return fail(y, line, "missing value. fix: write the value after ':' or indent a block below it");
    }
    if (*s == '[' || *s == '{') {
        int n = parse_flow(y, line, &s, depth + 1);
        if (n >= 0) {
            skip_sp(&s);
            if (*s != '\0') {
                return fail(y, line, "unexpected text after the closing bracket: '%s'. fix: remove it", s);
            }
        }
        return n;
    }
    const char *v = parse_scalar(y, line, &s, "");
    if (v == NULL) {
        return -1;
    }
    int n = node_new(y, Y_SCALAR, line);
    if (n >= 0) {
        y->nodes[n].val = v;
    }
    return n;
}

/* Split "key: rest" (key may be quoted). Returns the key, sets *rest; NULL if the line is not a mapping entry. */
static const char *split_key(struct yp *y, int line, const char *text, const char **rest)
{
    const char *s = text;
    const char *key;
    if (*s == '"' || *s == '\'') {
        key = parse_scalar(y, line, &s, ":");
        if (key == NULL) {
            return NULL;
        }
    } else {
        const char *c = text;
        while (*c != '\0' && !(*c == ':' && (c[1] == ' ' || c[1] == '\0'))) {
            c++;
        }
        if (*c == '\0') {
            return NULL;
        }
        key = sdup(y, text, (size_t)(c - text));
        s = c;
    }
    if (key == NULL || *s != ':' || (s[1] != ' ' && s[1] != '\0')) {
        return NULL;
    }
    *rest = s + 1;
    return key;
}

static int parse_map(struct yp *y, int indent, int depth)
{
    int map = node_new(y, Y_MAP, y->lines[y->cur].lineno);
    int last = -1;
    while (map >= 0 && y->cur < y->nlines) {
        struct yline *L = &y->lines[y->cur];
        if (L->indent < indent) {
            break;
        }
        if (L->indent > indent) {
            return fail(y, L->lineno, "unexpected indentation. fix: align this line with the keys above it");
        }
        if (strncmp(L->text, "- ", 2) == 0 || strcmp(L->text, "-") == 0) {
            return fail(y, L->lineno, "list item where a 'key: value' was expected. fix: check the indentation");
        }
        const char *rest = NULL;
        const char *key = split_key(y, L->lineno, L->text, &rest);
        if (key == NULL) {
            return fail(y, L->lineno, "expected 'key: value', found '%s'. fix: add ': ' after the key", L->text);
        }
        if (*key == '\0') {
            return fail(y, L->lineno, "empty key. fix: write a name before ':'");
        }
        if (key_seen(y, map, key)) {
            return fail(y, L->lineno, "duplicate key '%s'. fix: keep only one", key);
        }
        y->cur++;
        int v = parse_value(y, rest, L->lineno, indent, depth);
        if (v < 0) {
            return -1;
        }
        y->nodes[v].key = key;
        child_add(y, map, v, &last);
    }
    return map;
}

static int parse_seq(struct yp *y, int indent, int depth)
{
    int seq = node_new(y, Y_SEQ, y->lines[y->cur].lineno);
    int last = -1;
    while (seq >= 0 && y->cur < y->nlines) {
        struct yline *L = &y->lines[y->cur];
        if (L->indent < indent) {
            break;
        }
        if (L->indent > indent) {
            return fail(y, L->lineno, "unexpected indentation. fix: align '-' with the items above it");
        }
        if (strncmp(L->text, "- ", 2) != 0 && strcmp(L->text, "-") != 0) {
            break; /* a mapping key at the same indent ends the list (block list under a key) */
        }
        const char *item = L->text + 1;
        while (*item == ' ') {
            item++;
        }
        int item_col = L->indent + (int)(item - L->text);
        int v;
        const char *rest = NULL;
        if (*item != '\0' && *item != '[' && *item != '{' && split_key(y, L->lineno, item, &rest) != NULL) {
            /* "- key: value" starts a mapping whose keys sit at item_col. */
            if (y->failed) {
                return -1;
            }
            L->indent = item_col;
            L->text = (char *)item;
            v = parse_map(y, item_col, depth + 1);
        } else {
            if (y->failed) {
                return -1;
            }
            y->cur++;
            v = parse_value(y, item, L->lineno, indent, depth);
        }
        if (v < 0) {
            return -1;
        }
        child_add(y, seq, v, &last);
    }
    return seq;
}

static int parse_block(struct yp *y, int indent, int depth)
{
    if (depth > Y_MAX_DEPTH) {
        return fail(y, y->lines[y->cur].lineno, "values nested too deeply. fix: flatten the structure");
    }
    const char *t = y->lines[y->cur].text;
    if (strncmp(t, "- ", 2) == 0 || strcmp(t, "-") == 0) {
        return parse_seq(y, indent, depth);
    }
    return parse_map(y, indent, depth);
}

/* ---------- validation helpers ---------- */

static const struct ynode *ychild(const struct yp *y, const struct ynode *map, const char *key)
{
    for (int c = map->first; c >= 0; c = y->nodes[c].next) {
        if (strcmp(y->nodes[c].key, key) == 0) {
            return &y->nodes[c];
        }
    }
    return NULL;
}

static int check_keys(struct yp *y, const struct ynode *map, const char *where, const char *const *allowed)
{
    for (int c = map->first; c >= 0; c = y->nodes[c].next) {
        int ok = 0;
        for (const char *const *a = allowed; *a != NULL; a++) {
            ok |= (strcmp(*a, y->nodes[c].key) == 0);
        }
        if (!ok) {
            char list[256] = "";
            size_t used = 0;
            for (const char *const *a = allowed; *a != NULL; a++) {
                int k = snprintf(list + used, sizeof(list) - used, "%s%s", used > 0 ? ", " : "", *a);
                if (k < 0 || (size_t)k >= sizeof(list) - used) {
                    break;
                }
                used += (size_t)k;
            }
            return fail(y, y->nodes[c].line, "%s: unknown setting '%s'. fix: use one of: %s", where, y->nodes[c].key, list);
        }
    }
    return 0;
}

static const char *want_scalar(struct yp *y, const struct ynode *n, const char *where)
{
    if (n->type != Y_SCALAR) {
        fail(y, n->line, "%s: expected a single value, found a %s. fix: write '%s: <value>'", where,
             n->type == Y_MAP ? "mapping" : "list", where);
        return NULL;
    }
    return n->val;
}

static int want_u32(struct yp *y, const struct ynode *n, const char *where, uint32_t lo, uint32_t hi, uint32_t *out)
{
    const char *v = want_scalar(y, n, where);
    if (v == NULL) {
        return -1;
    }
    char *end = NULL;
    errno = 0;
    unsigned long long x = strtoull(v, &end, 0);
    if (*v == '\0' || *v == '-' || *v == '+' || errno != 0 || end == NULL || *end != '\0' || x < lo || x > hi) {
        return fail(y, n->line, "%s: '%s' is not a whole number from %u to %u. fix: use a value in that range",
                    where, v, lo, hi);
    }
    *out = (uint32_t)x;
    return 0;
}

static int name_ok(const char *s)
{
    size_t n = strlen(s);
    if (n == 0 || n > POL_NAME_MAX) {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
              (c == '.' && i > 0))) {
            return 0;
        }
    }
    return 1;
}

static int host_ok(const char *s)
{
    size_t n = strlen(s);
    if (n == 0 || n > POL_HOST_MAX) {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.')) {
            return 0;
        }
    }
    return 1;
}

static int want_hostport(struct yp *y, const struct ynode *n, const char *where, char *host, uint16_t *port)
{
    const char *v = want_scalar(y, n, where);
    if (v == NULL) {
        return -1;
    }
    const char *colon = strrchr(v, ':');
    char h[POL_HOST_MAX + 2];
    size_t hl = (colon != NULL) ? (size_t)(colon - v) : 0;
    char *end = NULL;
    unsigned long p = (colon != NULL) ? strtoul(colon + 1, &end, 10) : 0;
    if (colon == NULL || hl == 0 || hl > POL_HOST_MAX || end == NULL || *end != '\0' || colon[1] == '\0' || p < 1 ||
        p > 65535) {
        return fail(y, n->line, "%s: '%s' is not host:port. fix: write for example 192.168.122.147:7755", where, v);
    }
    memcpy(h, v, hl);
    h[hl] = '\0';
    if (!host_ok(h)) {
        return fail(y, n->line, "%s: '%s' is not a valid host name or IPv4 address. fix: use letters, digits, '-' and '.'",
                    where, h);
    }
    memcpy(host, h, hl + 1);
    *port = (uint16_t)p;
    return 0;
}

static int want_path(struct yp *y, const struct ynode *n, const char *where, char *out, size_t *outlen)
{
    const char *v = want_scalar(y, n, where);
    if (v == NULL) {
        return -1;
    }
    size_t len = strlen(v);
    if (!tp_path_ok(v, len)) {
        return fail(y, n->line, "%s: '%s' is not a clean absolute path. fix: start with '/', no '.', '..', '//' or trailing '/'",
                    where, v);
    }
    memcpy(out, v, len + 1);
    if (outlen != NULL) {
        *outlen = len;
    }
    return 0;
}

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int pol_parse_fingerprint(const char *s, uint8_t out[32])
{
    if (strncmp(s, "sha256:", 7) == 0 || strncmp(s, "SHA256:", 7) == 0) {
        s += 7;
    }
    size_t n = 0;
    while (*s != '\0') {
        if (*s == ':') {
            s++;
            continue;
        }
        int hi = hexval(s[0]);
        int lo = (hi >= 0) ? hexval(s[1]) : -1;
        if (hi < 0 || lo < 0 || n >= 32) {
            return -1;
        }
        out[n++] = (uint8_t)(hi << 4 | lo);
        s += 2;
    }
    return (n == 32) ? 0 : -1;
}

void pol_format_fingerprint(const uint8_t fp[32], char out[72])
{
    static const char hx[] = "0123456789abcdef";
    memcpy(out, "sha256:", 7);
    for (int i = 0; i < 32; i++) {
        out[7 + 2 * i] = hx[fp[i] >> 4];
        out[8 + 2 * i] = hx[fp[i] & 15];
    }
    out[71] = '\0';
}

static const struct {
    const char *name;
    uint32_t    value;
} dcmd_names[] = {
    { "DCMD_DEMO_SET_RATE", DCMD_DEMO_SET_RATE },
    { "DCMD_DEMO_GET_STATS", DCMD_DEMO_GET_STATS },
    { "DCMD_DEMO_RESET", DCMD_DEMO_RESET },
    { "DCMD_DEMO_CALIBRATE", DCMD_DEMO_CALIBRATE },
};

int pol_devctl_by_name(const char *name, uint32_t *value)
{
    for (size_t i = 0; i < sizeof(dcmd_names) / sizeof(dcmd_names[0]); i++) {
        if (strcmp(dcmd_names[i].name, name) == 0) {
            *value = dcmd_names[i].value;
            return 0;
        }
    }
    return -1;
}

static const struct {
    const char *name;
    uint32_t    bit;
} op_names[] = {
    { "open", POL_OP_OPEN }, { "read", POL_OP_READ }, { "write", POL_OP_WRITE }, { "lseek", POL_OP_LSEEK },
    { "devctl", POL_OP_DEVCTL }, { "stat", POL_OP_STAT }, { "readdir", POL_OP_READDIR },
};

const char *pol_op_name(uint32_t bit)
{
    for (size_t i = 0; i < sizeof(op_names) / sizeof(op_names[0]); i++) {
        if (op_names[i].bit == bit) {
            return op_names[i].name;
        }
    }
    return "?";
}

/* ---------- validation ---------- */

static int user_is_root(const char *u)
{
    if (strcmp(u, "root") == 0) {
        return 1;
    }
    /* Numeric uid 0 in any spelling (0, 00, 0x0). */
    char *end = NULL;
    unsigned long v = strtoul(u, &end, 0);
    return end != NULL && *end == '\0' && *u != '\0' && v == 0;
}

static int user_ok(const char *u)
{
    size_t n = strlen(u);
    if (n == 0 || n > POL_USER_MAX) {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        char c = u[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) {
            return 0;
        }
    }
    return 1;
}

static int v_peers(struct yp *y, const struct ynode *n, struct tether_policy *p)
{
    if (n->type != Y_MAP) {
        return fail(y, n->line, "peers: expected a mapping of peer names. fix: write 'peers:' then '  name: { cert_fingerprint: ..., ... }'");
    }
    static const char *const keys[] = { "address", "cert_fingerprint", "map_user", "timeout_ms", "max_inflight", NULL };
    for (int c = n->first; c >= 0; c = y->nodes[c].next) {
        const struct ynode *e = &y->nodes[c];
        if (p->npeers >= POL_MAX_PEERS) {
            return fail(y, e->line, "peers: more than %d peers. fix: remove some", POL_MAX_PEERS);
        }
        struct pol_peer *pp = &p->peers[p->npeers];
        if (!name_ok(e->key)) {
            return fail(y, e->line, "peers: '%s' is not a valid node name. fix: use 1-%d letters, digits, '-', '_' or '.'",
                        e->key, POL_NAME_MAX);
        }
        if (strcmp(e->key, p->node) == 0) {
            return fail(y, e->line, "peers: '%s' is this node itself. fix: list only other nodes", e->key);
        }
        snprintf(pp->name, sizeof(pp->name), "%s", e->key);
        char where[96];
        snprintf(where, sizeof(where), "peers.%s", e->key);
        if (e->type != Y_MAP) {
            return fail(y, e->line, "%s: expected { cert_fingerprint: ..., address: ... and/or map_user: ... }. fix: see docs/POLICY.md", where);
        }
        if (check_keys(y, e, where, keys) != 0) {
            return -1;
        }
        const struct ynode *fp = ychild(y, e, "cert_fingerprint");
        if (fp == NULL) {
            return fail(y, e->line, "%s: cert_fingerprint is missing. fix: run 'tether keygen' on %s and copy the fingerprint it prints",
                        where, e->key);
        }
        const char *fv = want_scalar(y, fp, where);
        if (fv == NULL) {
            return -1;
        }
        if (pol_parse_fingerprint(fv, pp->fingerprint) != 0) {
            return fail(y, fp->line, "%s.cert_fingerprint: '%s' is not a SHA-256 fingerprint. fix: write \"sha256:\" and 64 hex digits",
                        where, fv);
        }
        for (int i = 0; i < p->npeers; i++) {
            if (memcmp(p->peers[i].fingerprint, pp->fingerprint, 32) == 0) {
                return fail(y, fp->line, "%s.cert_fingerprint: same certificate as peer '%s'. fix: each node needs its own key (tether keygen)",
                            where, p->peers[i].name);
            }
        }
        const struct ynode *ad = ychild(y, e, "address");
        if (ad != NULL) {
            if (want_hostport(y, ad, where, pp->host, &pp->port) != 0) {
                return -1;
            }
            pp->has_address = 1;
        }
        const struct ynode *mu = ychild(y, e, "map_user");
        if (mu != NULL) {
            const char *u = want_scalar(y, mu, where);
            if (u == NULL) {
                return -1;
            }
            if (user_is_root(u)) {
                return fail(y, mu->line, "%s.map_user: '%s' maps the peer to root. fix: map it to an unprivileged local user (root is never forwarded)",
                            where, u);
            }
            if (!user_ok(u)) {
                return fail(y, mu->line, "%s.map_user: '%s' is not a valid user name. fix: use letters, digits, '_' or '-' (max %d)",
                            where, u, POL_USER_MAX);
            }
            snprintf(pp->map_user, sizeof(pp->map_user), "%s", u);
            pp->has_map_user = 1;
        }
        if (!pp->has_address && !pp->has_map_user) {
            return fail(y, e->line, "%s: needs 'address' (this node uses the peer) and/or 'map_user' (the peer uses this node). fix: add one",
                        where);
        }
        pp->timeout_ms = 2000;
        const struct ynode *to = ychild(y, e, "timeout_ms");
        if (to != NULL && want_u32(y, to, "timeout_ms", 10, 60000, &pp->timeout_ms) != 0) {
            return -1;
        }
        pp->max_inflight = 16;
        const struct ynode *mi = ychild(y, e, "max_inflight");
        if (mi != NULL && !pp->has_address) {
            return fail(y, mi->line, "%s.max_inflight: only used when this node connects to the peer. fix: add 'address' or remove max_inflight",
                        where);
        }
        if (mi != NULL && want_u32(y, mi, "max_inflight", 1, 256, &pp->max_inflight) != 0) {
            return -1;
        }
        p->npeers++;
    }
    return 0;
}

static int v_export(struct yp *y, const struct ynode *e, int idx, struct tether_policy *p)
{
    static const char *const keys[] = { "path", "ops", "devctl_allow", "peers", "timeout_ms", "reopen", "priority", NULL };
    char where[48];
    snprintf(where, sizeof(where), "exports[%d]", idx);
    if (e->type != Y_MAP) {
        return fail(y, e->line, "%s: expected '- path: ...' with ops and peers. fix: see docs/POLICY.md", where);
    }
    if (check_keys(y, e, where, keys) != 0) {
        return -1;
    }
    struct pol_export *x = &p->exports[p->nexports];
    memset(x, 0, sizeof(*x));
    x->line = e->line;
    const struct ynode *pa = ychild(y, e, "path");
    if (pa == NULL) {
        return fail(y, e->line, "%s: path is missing. fix: add 'path: /dev/<device>'", where);
    }
    if (want_path(y, pa, "path", x->path, &x->path_len) != 0) {
        return -1;
    }
    if (strcmp(x->path, "/") == 0) {
        return fail(y, pa->line, "%s.path: exporting '/' would expose the whole node. fix: export the devices or folders you need",
                    where);
    }
    for (int i = 0; i < p->nexports; i++) {
        if (strcmp(p->exports[i].path, x->path) == 0) {
            return fail(y, pa->line, "%s.path: '%s' is already exported at line %d. fix: merge the two entries",
                        where, x->path, p->exports[i].line);
        }
    }
    const struct ynode *ops = ychild(y, e, "ops");
    if (ops == NULL || ops->type != Y_SEQ || ops->first < 0) {
        return fail(y, ops != NULL ? ops->line : e->line,
                    "%s.ops: missing or empty. fix: list the allowed operations, e.g. ops: [open, read]", where);
    }
    for (int c = ops->first; c >= 0; c = y->nodes[c].next) {
        const char *v = want_scalar(y, &y->nodes[c], "ops");
        if (v == NULL) {
            return -1;
        }
        uint32_t bit = 0;
        for (size_t i = 0; i < sizeof(op_names) / sizeof(op_names[0]); i++) {
            if (strcmp(op_names[i].name, v) == 0) {
                bit = op_names[i].bit;
            }
        }
        if (bit == 0) {
            return fail(y, y->nodes[c].line, "%s.ops: unknown operation '%s'. fix: use open, read, write, lseek, devctl, stat or readdir",
                        where, v);
        }
        x->ops |= bit;
    }
    if ((x->ops & (POL_OP_READ | POL_OP_WRITE | POL_OP_LSEEK | POL_OP_DEVCTL | POL_OP_READDIR)) != 0 &&
        (x->ops & POL_OP_OPEN) == 0) {
        return fail(y, ops->line, "%s.ops: read, write, lseek, devctl and readdir need an open handle. fix: add 'open' to ops", where);
    }
    const struct ynode *dv = ychild(y, e, "devctl_allow");
    if (dv != NULL) {
        if ((x->ops & POL_OP_DEVCTL) == 0) {
            return fail(y, dv->line, "%s.devctl_allow: listed but 'devctl' is not in ops. fix: add devctl to ops or remove the list", where);
        }
        if (dv->type != Y_SEQ) {
            return fail(y, dv->line, "%s.devctl_allow: expected a list. fix: devctl_allow: [DCMD_DEMO_GET_STATS, 0x40100562]", where);
        }
        for (int c = dv->first; c >= 0; c = y->nodes[c].next) {
            const char *v = want_scalar(y, &y->nodes[c], "devctl_allow");
            if (v == NULL) {
                return -1;
            }
            if (x->ndevctl >= POL_MAX_DEVCTL) {
                return fail(y, y->nodes[c].line, "%s.devctl_allow: more than %d commands. fix: remove some", where, POL_MAX_DEVCTL);
            }
            uint32_t val;
            if (pol_devctl_by_name(v, &val) != 0) {
                char *end = NULL;
                errno = 0;
                unsigned long long u = strtoull(v, &end, 0);
                if (*v == '-' || errno != 0 || end == NULL || *end != '\0' || *v == '\0' || u > 0xffffffffull) {
                    return fail(y, y->nodes[c].line, "%s.devctl_allow: '%s' is not a known command name or a number. fix: use the numeric dcmd, e.g. 0x40100562",
                                where, v);
                }
                val = (uint32_t)u;
            }
            x->devctl[x->ndevctl++] = val;
        }
        if (x->ndevctl == 0) {
            return fail(y, dv->line, "%s.devctl_allow: empty list, so no devctl could ever pass. fix: list the allowed commands, "
                        "e.g. devctl_allow: [DCMD_DEMO_GET_STATS], or remove devctl from ops", where);
        }
    } else if ((x->ops & POL_OP_DEVCTL) != 0) {
        return fail(y, ops->line, "%s.ops: devctl needs a devctl_allow list (deny by default). fix: add devctl_allow: [<commands>]", where);
    }
    const struct ynode *pe = ychild(y, e, "peers");
    if (pe == NULL || pe->type != Y_SEQ || pe->first < 0) {
        return fail(y, pe != NULL ? pe->line : e->line, "%s.peers: missing or empty: nobody could use this export. fix: peers: [<peer name>]",
                    where);
    }
    for (int c = pe->first; c >= 0; c = y->nodes[c].next) {
        const char *v = want_scalar(y, &y->nodes[c], "peers");
        if (v == NULL) {
            return -1;
        }
        int pi = pol_peer_by_name(p, v);
        if (pi < 0) {
            return fail(y, y->nodes[c].line, "%s.peers: '%s' is not defined under peers. fix: add it to peers or correct the name", where, v);
        }
        if (!p->peers[pi].has_map_user) {
            return fail(y, y->nodes[c].line, "%s.peers: peer '%s' has no map_user, so it cannot use exports. fix: add map_user to peers.%s",
                        where, v, v);
        }
        x->peer_mask |= 1u << pi;
    }
    x->timeout_ms = 2000;
    const struct ynode *to = ychild(y, e, "timeout_ms");
    if (to != NULL && want_u32(y, to, "timeout_ms", 10, 60000, &x->timeout_ms) != 0) {
        return -1;
    }
    const struct ynode *ro = ychild(y, e, "reopen");
    if (ro != NULL) {
        const char *v = want_scalar(y, ro, "reopen");
        if (v == NULL) {
            return -1;
        }
        if (strcmp(v, "stateless") == 0) {
            x->reopen_stateless = 1;
        } else if (strcmp(v, "never") != 0) {
            return fail(y, ro->line, "%s.reopen: '%s' is not 'never' or 'stateless'. fix: use one of those", where, v);
        }
    }
    x->prio_min = 10;
    x->prio_max = 10;
    const struct ynode *pr = ychild(y, e, "priority");
    if (pr != NULL) {
        uint32_t lo, hi;
        if (pr->type != Y_SEQ || pr->first < 0 || y->nodes[pr->first].next < 0 ||
            y->nodes[y->nodes[pr->first].next].next >= 0) {
            return fail(y, pr->line, "%s.priority: expected [min, max]. fix: e.g. priority: [10, 40]", where);
        }
        if (want_u32(y, &y->nodes[pr->first], "priority", 1, 255, &lo) != 0 ||
            want_u32(y, &y->nodes[y->nodes[pr->first].next], "priority", 1, 255, &hi) != 0) {
            return -1;
        }
        if (lo > hi) {
            return fail(y, pr->line, "%s.priority: min %u is above max %u. fix: write [min, max]", where, lo, hi);
        }
        x->prio_min = (uint8_t)lo;
        x->prio_max = (uint8_t)hi;
    }
    p->nexports++;
    return 0;
}

static int v_limits(struct yp *y, const struct ynode *n, struct tether_policy *p)
{
    static const char *const keys[] = { "max_open_per_peer", "max_inflight_per_peer", "max_msg_bytes", "rate_per_s", NULL };
    if (n->type != Y_MAP) {
        return fail(y, n->line, "limits: expected a mapping. fix: limits: { max_open_per_peer: 32, ... }");
    }
    if (check_keys(y, n, "limits", keys) != 0) {
        return -1;
    }
    const struct ynode *c;
    if ((c = ychild(y, n, "max_open_per_peer")) != NULL &&
        want_u32(y, c, "limits.max_open_per_peer", 1, 1024, &p->limits.max_open_per_peer) != 0) {
        return -1;
    }
    if ((c = ychild(y, n, "max_inflight_per_peer")) != NULL &&
        want_u32(y, c, "limits.max_inflight_per_peer", 1, 256, &p->limits.max_inflight_per_peer) != 0) {
        return -1;
    }
    if ((c = ychild(y, n, "max_msg_bytes")) != NULL &&
        want_u32(y, c, "limits.max_msg_bytes", 4096, TP_MAX_PAYLOAD, &p->limits.max_msg_bytes) != 0) {
        return -1;
    }
    if ((c = ychild(y, n, "rate_per_s")) != NULL &&
        want_u32(y, c, "limits.rate_per_s", 1, 1000000, &p->limits.rate_per_s) != 0) {
        return -1;
    }
    return 0;
}

static int validate(struct yp *y, int root, struct tether_policy *p)
{
    const struct ynode *r = &y->nodes[root];
    if (r->type != Y_MAP) {
        return fail(y, r->line, "the top level must be a mapping (node:, peers:, exports:). fix: see docs/POLICY.md");
    }
    static const char *const keys[] = { "node", "listen", "identity", "peers", "exports", "limits", "heartbeat", "audit", NULL };
    if (check_keys(y, r, "policy", keys) != 0) {
        return -1;
    }
    const struct ynode *c = ychild(y, r, "node");
    if (c == NULL) {
        return fail(y, 1, "node: missing. fix: add 'node: <this node's name>' at the top");
    }
    const char *v = want_scalar(y, c, "node");
    if (v == NULL) {
        return -1;
    }
    if (!name_ok(v)) {
        return fail(y, c->line, "node: '%s' is not a valid node name. fix: use 1-%d letters, digits, '-', '_' or '.'", v, POL_NAME_MAX);
    }
    snprintf(p->node, sizeof(p->node), "%s", v);
    if ((c = ychild(y, r, "listen")) != NULL) {
        if (want_hostport(y, c, "listen", p->listen_host, &p->listen_port) != 0) {
            return -1;
        }
        p->has_listen = 1;
    }
    c = ychild(y, r, "identity");
    if (c == NULL) {
        return fail(y, 1, "identity: missing. fix: add identity: { cert: /etc/tether/node.crt, key: /etc/tether/node.key } (tether keygen writes them)");
    }
    static const char *const idkeys[] = { "cert", "key", NULL };
    if (c->type != Y_MAP) {
        return fail(y, c->line, "identity: expected { cert: <path>, key: <path> }. fix: see docs/POLICY.md");
    }
    if (check_keys(y, c, "identity", idkeys) != 0) {
        return -1;
    }
    const struct ynode *ce = ychild(y, c, "cert");
    const struct ynode *ke = ychild(y, c, "key");
    if (ce == NULL || ke == NULL) {
        return fail(y, c->line, "identity: needs both cert and key. fix: identity: { cert: /etc/tether/node.crt, key: /etc/tether/node.key }");
    }
    if (want_path(y, ce, "identity.cert", p->cert, NULL) != 0 || want_path(y, ke, "identity.key", p->key, NULL) != 0) {
        return -1;
    }
    p->limits = (struct pol_limits){ 32, 16, TP_MAX_PAYLOAD, 2000 }; /* 64 KiB data + IO header */
    if ((c = ychild(y, r, "limits")) != NULL && v_limits(y, c, p) != 0) {
        return -1;
    }
    p->heartbeat_ms = 200;
    p->heartbeat_misses = 3;
    if ((c = ychild(y, r, "heartbeat")) != NULL) {
        static const char *const hbkeys[] = { "interval_ms", "misses", NULL };
        if (c->type != Y_MAP) {
            return fail(y, c->line, "heartbeat: expected { interval_ms: 200, misses: 3 }. fix: see docs/POLICY.md");
        }
        if (check_keys(y, c, "heartbeat", hbkeys) != 0) {
            return -1;
        }
        const struct ynode *h;
        if ((h = ychild(y, c, "interval_ms")) != NULL && want_u32(y, h, "heartbeat.interval_ms", 20, 10000, &p->heartbeat_ms) != 0) {
            return -1;
        }
        if ((h = ychild(y, c, "misses")) != NULL && want_u32(y, h, "heartbeat.misses", 1, 20, &p->heartbeat_misses) != 0) {
            return -1;
        }
    }
    if ((c = ychild(y, r, "audit")) != NULL) {
        static const char *const akeys[] = { "file", NULL };
        if (c->type != Y_MAP || check_keys(y, c, "audit", akeys) != 0) {
            return y->failed ? -1 : fail(y, c->line, "audit: expected { file: <path> }. fix: see docs/POLICY.md");
        }
        const struct ynode *f = ychild(y, c, "file");
        if (f != NULL && want_path(y, f, "audit.file", p->audit_file, NULL) != 0) {
            return -1;
        }
    }
    if ((c = ychild(y, r, "peers")) != NULL && v_peers(y, c, p) != 0) {
        return -1;
    }
    if ((c = ychild(y, r, "exports")) != NULL) {
        if (c->type != Y_SEQ) {
            return fail(y, c->line, "exports: expected a list of '- path: ...' entries. fix: see docs/POLICY.md");
        }
        int i = 0;
        for (int e = c->first; e >= 0; e = y->nodes[e].next, i++) {
            if (p->nexports >= POL_MAX_EXPORTS) {
                return fail(y, y->nodes[e].line, "exports: more than %d entries. fix: export a folder instead of many files",
                            POL_MAX_EXPORTS);
            }
            if (v_export(y, &y->nodes[e], i, p) != 0) {
                return -1;
            }
        }
        if (!p->has_listen && p->nexports > 0) {
            return fail(y, c->line, "exports: listed but 'listen' is not set, so no peer could connect. fix: add listen: 0.0.0.0:7755");
        }
    }
    return 0;
}

int pol_parse(const char *text, size_t len, const char *fname, struct tether_policy *p, char *err, size_t errcap)
{
    struct yp *y = calloc(1, sizeof(*y));
    if (y == NULL) {
        (void)snprintf(err, errcap, "%s: out of memory", fname);
        return -1;
    }
    y->fname = fname;
    y->err = err;
    y->errcap = errcap;
    err[0] = '\0';
    memset(p, 0, sizeof(*p));
    int rc = -1;
    if (len > POL_MAX_FILE) {
        fail(y, 0, "file larger than %d bytes. fix: shorten it", POL_MAX_FILE);
        goto out;
    }
    if (memchr(text, '\0', len) != NULL) {
        fail(y, 0, "file contains a NUL byte. fix: save it as plain text");
        goto out;
    }
    y->buf = malloc(len + 1);
    y->scap = 3 * len + 256; /* keys may be copied twice (list items that start a mapping) */
    y->sbuf = malloc(y->scap);
    if (y->buf == NULL || y->sbuf == NULL) {
        fail(y, 0, "out of memory");
        goto out;
    }
    memcpy(y->buf, text, len);
    y->buf[len] = '\0';
    if (split_lines(y) != 0) {
        goto out;
    }
    if (y->nlines == 0) {
        fail(y, 1, "the policy is empty. fix: start from config/policy-node-b.yaml");
        goto out;
    }
    if (y->lines[0].indent != 0) {
        fail(y, y->lines[0].lineno, "the first setting must not be indented. fix: remove the leading spaces");
        goto out;
    }
    int root = parse_block(y, 0, 0);
    if (root < 0) {
        goto out;
    }
    if (y->cur < y->nlines) {
        fail(y, y->lines[y->cur].lineno, "unexpected indentation or text. fix: check that this line lines up with its parent");
        goto out;
    }
    rc = validate(y, root, p);
out:
    if (rc != 0 && err[0] == '\0') {
        (void)snprintf(err, errcap, "%s: invalid policy", fname);
    }
    free(y->lines);
    free(y->buf);
    free(y->sbuf);
    free(y);
    return rc;
}

int pol_load_file(const char *path, struct tether_policy *p, char *err, size_t errcap)
{
    FILE *f = fopen(path, "r");
    if (f == NULL) {
        (void)snprintf(err, errcap, "%s: cannot open: %s. fix: check the path (default /etc/tether/policy.yaml)", path,
                       strerror(errno));
        return -1;
    }
    char *buf = malloc(POL_MAX_FILE + 1);
    if (buf == NULL) {
        (void)fclose(f);
        (void)snprintf(err, errcap, "%s: out of memory", path);
        return -1;
    }
    size_t n = fread(buf, 1, POL_MAX_FILE + 1, f);
    int rerr = ferror(f);
    (void)fclose(f);
    int rc;
    if (rerr != 0) {
        (void)snprintf(err, errcap, "%s: read error", path);
        rc = -1;
    } else {
        rc = pol_parse(buf, n, path, p, err, errcap);
    }
    free(buf);
    return rc;
}

/* ---------- queries ---------- */

const struct pol_export *pol_match(const struct tether_policy *p, const char *path, size_t len)
{
    const struct pol_export *best = NULL;
    for (int i = 0; i < p->nexports; i++) {
        const struct pol_export *e = &p->exports[i];
        if (len < e->path_len || memcmp(path, e->path, e->path_len) != 0) {
            continue;
        }
        if (len > e->path_len && path[e->path_len] != '/') {
            continue; /* /dev/ser1 must not match /dev/ser10 */
        }
        if (best == NULL || e->path_len > best->path_len) {
            best = e;
        }
    }
    return best;
}

int pol_allows(const struct pol_export *e, int peer, uint32_t op)
{
    if (e == NULL || peer < 0 || peer >= POL_MAX_PEERS) {
        return 0;
    }
    return (e->peer_mask & (1u << peer)) != 0 && (e->ops & op) == op;
}

int pol_devctl_allowed(const struct pol_export *e, uint32_t dcmd)
{
    for (int i = 0; e != NULL && i < e->ndevctl; i++) {
        if (e->devctl[i] == dcmd) {
            return 1;
        }
    }
    return 0;
}

int pol_peer_by_fingerprint(const struct tether_policy *p, const uint8_t fp[32])
{
    for (int i = 0; i < p->npeers; i++) {
        if (memcmp(p->peers[i].fingerprint, fp, 32) == 0) {
            return i;
        }
    }
    return -1;
}

int pol_peer_by_name(const struct tether_policy *p, const char *name)
{
    for (int i = 0; i < p->npeers; i++) {
        if (strcmp(p->peers[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

uint8_t pol_clamp_prio(const struct pol_export *e, uint8_t prio)
{
    if (prio == 0 || prio < e->prio_min) {
        return e->prio_min;
    }
    return prio > e->prio_max ? e->prio_max : prio;
}
