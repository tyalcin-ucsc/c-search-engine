#include "json.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "util.h"

void sb_append(StrBuf *b, const char *s, size_t n) {
    VEC_RESERVE(b->s, b->cap, b->len + n + 1);
    memcpy(b->s + b->len, s, n);
    b->len += n;
    b->s[b->len] = '\0';
}

void sb_puts(StrBuf *b, const char *s) { sb_append(b, s, strlen(s)); }

void sb_printf(StrBuf *b, const char *fmt, ...) {
    char tmp[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if ((size_t)n < sizeof(tmp)) {
        sb_append(b, tmp, (size_t)n);
        return;
    }
    char *big = xmalloc((size_t)n + 1);
    va_start(ap, fmt);
    vsnprintf(big, (size_t)n + 1, fmt, ap);
    va_end(ap);
    sb_append(b, big, (size_t)n);
    free(big);
}

void sb_json_string(StrBuf *b, const char *s) {
    sb_append(b, "\"", 1);
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        switch (*p) {
            case '"': sb_append(b, "\\\"", 2); break;
            case '\\': sb_append(b, "\\\\", 2); break;
            case '\n': sb_append(b, "\\n", 2); break;
            case '\r': sb_append(b, "\\r", 2); break;
            case '\t': sb_append(b, "\\t", 2); break;
            default:
                if (*p < 0x20) sb_printf(b, "\\u%04x", *p);
                else if (*p >= 0x80) sb_append(b, "?", 1); /* corpus is not UTF-8 safe */
                else sb_append(b, (const char *)p, 1);
        }
    }
    sb_append(b, "\"", 1);
}

char *results_to_json(const Index *ix, const char *query, const Results *r, double ms) {
    StrBuf b = {0};
    sb_puts(&b, "{\"query\":");
    sb_json_string(&b, query);
    sb_printf(&b, ",\"total\":%zu,\"ms\":%.3f,\"results\":[", r->total, ms);
    for (size_t i = 0; i < r->n; i++) {
        const Doc *d = &ix->docs[r->hits[i].doc];
        if (i) sb_puts(&b, ",");
        sb_printf(&b, "{\"rank\":%zu,\"score\":%.3f,\"title\":", i + 1, r->hits[i].score);
        sb_json_string(&b, d->title);
        sb_puts(&b, ",\"path\":");
        sb_json_string(&b, d->path);
        sb_puts(&b, "}");
    }
    sb_puts(&b, "]}");
    return b.s;
}

static int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

size_t url_decode(char *s) {
    char *out = s;
    for (const char *p = s; *p; p++) {
        if (*p == '+') {
            *out++ = ' ';
        } else if (*p == '%' && hexval(p[1]) >= 0 && hexval(p[2]) >= 0) {
            int v = hexval(p[1]) * 16 + hexval(p[2]);
            *out++ = v ? (char)v : ' '; /* never embed a NUL */
            p += 2;
        } else {
            *out++ = *p;
        }
    }
    *out = '\0';
    return (size_t)(out - s);
}
