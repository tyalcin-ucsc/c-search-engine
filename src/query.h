#ifndef QUERY_H
#define QUERY_H

#include <stddef.h>
#include <stdint.h>

#include "index.h"

/*
 * Query language:
 *   space-separated words      all must appear (AND)
 *   "quoted words"             exact phrase, in this order
 *   -word or -"phrase"         must not appear (NOT)
 *   A OR B                     either side may match (lowest precedence)
 *
 * Matching documents are ranked with BM25 (k1 = 1.2, b = 0.75) over the
 * positive words of the query, and the top k are returned.
 */

typedef struct {
    uint32_t doc;
    double score;
} Hit;

typedef struct {
    Hit *hits;     /* best first */
    size_t n;      /* hits returned (<= k) */
    size_t total;  /* all matching documents */
} Results;

void search(const Index *ix, const char *query, size_t k, Results *out);
void results_free(Results *r);

/* Exposed for tests: sorted-array set operations, results returned in out. */
size_t intersect_sorted(const uint32_t *a, size_t na, const uint32_t *b, size_t nb, uint32_t *out);
size_t union_sorted(const uint32_t *a, size_t na, const uint32_t *b, size_t nb, uint32_t *out);
size_t subtract_sorted(const uint32_t *a, size_t na, const uint32_t *b, size_t nb, uint32_t *out);

double bm25_term(const Index *ix, const Term *t, uint32_t doc);

#endif
