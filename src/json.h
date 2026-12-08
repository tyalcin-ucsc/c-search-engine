#ifndef JSON_H
#define JSON_H

#include <stddef.h>

#include "index.h"
#include "query.h"

/* A growable, always NUL-terminated string buffer. */
typedef struct {
    char *s;
    size_t len, cap;
} StrBuf;

void sb_append(StrBuf *b, const char *s, size_t n);
void sb_puts(StrBuf *b, const char *s);
void sb_printf(StrBuf *b, const char *fmt, ...);
void sb_json_string(StrBuf *b, const char *s); /* quoted and escaped */

/*
 * Formats search results as JSON:
 * {"query":..., "total":N, "ms":T, "results":[{"rank":1,"score":S,"title":..,"path":..}]}
 * The caller frees the returned string.
 */
char *results_to_json(const Index *ix, const char *query, const Results *r, double ms);

/* Decodes %XX and '+' in a URL query value, in place. Returns the new length. */
size_t url_decode(char *s);

#endif
