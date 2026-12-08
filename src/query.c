#include "query.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "tokenize.h"
#include "util.h"

#define BM25_K1 1.2
#define BM25_B 0.75

/* ---------- sorted set operations on document ids ---------- */

size_t intersect_sorted(const uint32_t *a, size_t na, const uint32_t *b, size_t nb, uint32_t *out) {
    size_t i = 0, j = 0, n = 0;
    while (i < na && j < nb) {
        if (a[i] < b[j]) i++;
        else if (a[i] > b[j]) j++;
        else { out[n++] = a[i]; i++; j++; }
    }
    return n;
}

size_t union_sorted(const uint32_t *a, size_t na, const uint32_t *b, size_t nb, uint32_t *out) {
    size_t i = 0, j = 0, n = 0;
    while (i < na || j < nb) {
        if (j >= nb || (i < na && a[i] < b[j])) out[n++] = a[i++];
        else if (i >= na || b[j] < a[i]) out[n++] = b[j++];
        else { out[n++] = a[i]; i++; j++; }
    }
    return n;
}

size_t subtract_sorted(const uint32_t *a, size_t na, const uint32_t *b, size_t nb, uint32_t *out) {
    size_t i = 0, j = 0, n = 0;
    while (i < na) {
        while (j < nb && b[j] < a[i]) j++;
        if (j < nb && b[j] == a[i]) { i++; continue; }
        out[n++] = a[i++];
    }
    return n;
}

/* A growable list of document ids. */
typedef struct {
    uint32_t *ids;
    size_t n;
} IdList;

static IdList idlist_copy(const uint32_t *ids, size_t n) {
    IdList l = {xmalloc((n ? n : 1) * sizeof(uint32_t)), n};
    if (n) memcpy(l.ids, ids, n * sizeof(uint32_t));
    return l;
}

/* ---------- query parsing ---------- */

typedef struct {
    int neg;
    Term **terms;   /* one term, or a phrase */
    size_t nterms;
    int missing;    /* a word is not in the index at all */
} Item;

typedef struct {
    Item *items;
    size_t n, cap;
} Clause;

typedef struct {
    Clause *clauses;
    size_t n, cap;
} Query;

typedef struct {
    const Index *ix;
    Item *item;
} TokCtx;

static void collect_token(const char *tok, size_t len, unsigned pos, void *vctx) {
    (void)pos;
    TokCtx *c = vctx;
    Term *t = index_term(c->ix, tok, len);
    if (!t) { c->item->missing = 1; return; }
    c->item->terms = xrealloc(c->item->terms, (c->item->nterms + 1) * sizeof(Term *));
    c->item->terms[c->item->nterms++] = t;
}

static void clause_add(Query *q, const Index *ix, const char *s, size_t len, int neg) {
    Item it = {neg, NULL, 0, 0};
    TokCtx ctx = {ix, &it};
    unsigned kept = tokenize(s, len, collect_token, &ctx);
    if (kept == 0) return; /* only stopwords or punctuation: ignore */
    if (q->n == 0) {
        VEC_RESERVE(q->clauses, q->cap, 1);
        memset(&q->clauses[0], 0, sizeof(Clause));
        q->n = 1;
    }
    Clause *c = &q->clauses[q->n - 1];
    VEC_RESERVE(c->items, c->cap, c->n + 1);
    c->items[c->n++] = it;
}

static void query_parse(Query *q, const Index *ix, const char *s) {
    memset(q, 0, sizeof(*q));
    size_t len = strlen(s), i = 0;
    while (i < len) {
        while (i < len && (s[i] == ' ' || s[i] == '\t')) i++;
        if (i >= len) break;
        int neg = 0;
        if (s[i] == '-' && i + 1 < len && s[i + 1] != ' ') { neg = 1; i++; }
        if (s[i] == '"') {
            size_t start = ++i;
            while (i < len && s[i] != '"') i++;
            clause_add(q, ix, s + start, i - start, neg);
            if (i < len) i++; /* closing quote */
            continue;
        }
        size_t start = i;
        while (i < len && s[i] != ' ' && s[i] != '\t') i++;
        if (!neg && i - start == 2 && memcmp(s + start, "OR", 2) == 0) {
            if (q->n > 0 && q->clauses[q->n - 1].n > 0) {
                VEC_RESERVE(q->clauses, q->cap, q->n + 1);
                memset(&q->clauses[q->n], 0, sizeof(Clause));
                q->n++;
            }
            continue;
        }
        clause_add(q, ix, s + start, i - start, neg);
    }
}

static void query_free(Query *q) {
    for (size_t i = 0; i < q->n; i++) {
        for (size_t j = 0; j < q->clauses[i].n; j++) free(q->clauses[i].items[j].terms);
        free(q->clauses[i].items);
    }
    free(q->clauses);
}

/* ---------- evaluation ---------- */

/* Does the phrase t[0] t[1] ... occur in doc? Positions are consecutive. */
static int phrase_in_doc(Term *const *t, size_t n, uint32_t doc) {
    long j0 = term_find_doc(t[0], doc);
    if (j0 < 0) return 0;
    const uint32_t *p0 = t[0]->pos + t[0]->pos_off[j0];
    for (uint32_t a = 0; a < t[0]->tfs[j0]; a++) {
        int ok = 1;
        for (size_t w = 1; w < n && ok; w++) {
            long j = term_find_doc(t[w], doc);
            if (j < 0) return 0;
            const uint32_t *p = t[w]->pos + t[w]->pos_off[j];
            uint32_t want = p0[a] + (uint32_t)w;
            /* binary search for the wanted position */
            size_t lo = 0, hi = t[w]->tfs[j];
            while (lo < hi) {
                size_t mid = lo + (hi - lo) / 2;
                if (p[mid] < want) lo = mid + 1;
                else hi = mid;
            }
            ok = lo < t[w]->tfs[j] && p[lo] == want;
        }
        if (ok) return 1;
    }
    return 0;
}

static IdList item_docs(const Item *it) {
    if (it->missing || it->nterms == 0) return idlist_copy(NULL, 0);
    /* Start from the rarest word so intermediate lists stay small. */
    size_t rare = 0;
    for (size_t i = 1; i < it->nterms; i++)
        if (it->terms[i]->n < it->terms[rare]->n) rare = i;
    IdList cur = idlist_copy(it->terms[rare]->docs, it->terms[rare]->n);
    for (size_t i = 0; i < it->nterms && cur.n; i++) {
        if (i == rare) continue;
        cur.n = intersect_sorted(cur.ids, cur.n, it->terms[i]->docs, it->terms[i]->n, cur.ids);
    }
    if (it->nterms > 1) {
        size_t keep = 0;
        for (size_t i = 0; i < cur.n; i++)
            if (phrase_in_doc(it->terms, it->nterms, cur.ids[i])) cur.ids[keep++] = cur.ids[i];
        cur.n = keep;
    }
    return cur;
}

static IdList clause_docs(const Clause *c) {
    IdList result = {NULL, 0};
    int have = 0;
    for (size_t i = 0; i < c->n; i++) {
        if (c->items[i].neg) continue;
        IdList d = item_docs(&c->items[i]);
        if (!have) { result = d; have = 1; continue; }
        result.n = intersect_sorted(result.ids, result.n, d.ids, d.n, result.ids);
        free(d.ids);
    }
    if (!have) return idlist_copy(NULL, 0); /* a clause needs a positive word */
    for (size_t i = 0; i < c->n && result.n; i++) {
        if (!c->items[i].neg) continue;
        IdList d = item_docs(&c->items[i]);
        result.n = subtract_sorted(result.ids, result.n, d.ids, d.n, result.ids);
        free(d.ids);
    }
    return result;
}

double bm25_term(const Index *ix, const Term *t, uint32_t doc) {
    long j = term_find_doc(t, doc);
    if (j < 0) return 0.0;
    double N = (double)ix->ndocs, df = (double)t->n, tf = (double)t->tfs[j];
    double idf = log(1.0 + (N - df + 0.5) / (df + 0.5));
    double avg = index_avg_len(ix);
    double norm = 1.0 - BM25_B + BM25_B * (avg > 0 ? ix->docs[doc].len / avg : 1.0);
    return idf * tf * (BM25_K1 + 1.0) / (tf + BM25_K1 * norm);
}

/* ---------- top-k with a min-heap ---------- */

static int worse(const Hit *a, const Hit *b) {
    if (a->score != b->score) return a->score < b->score;
    return a->doc > b->doc; /* ties: lower doc id ranks higher */
}

static void heap_sift_down(Hit *h, size_t n, size_t i) {
    for (;;) {
        size_t l = 2 * i + 1, r = l + 1, m = i;
        if (l < n && worse(&h[l], &h[m])) m = l;
        if (r < n && worse(&h[r], &h[m])) m = r;
        if (m == i) return;
        Hit tmp = h[i]; h[i] = h[m]; h[m] = tmp;
        i = m;
    }
}

static void heap_sift_up(Hit *h, size_t i) {
    while (i > 0) {
        size_t p = (i - 1) / 2;
        if (!worse(&h[i], &h[p])) return;
        Hit tmp = h[i]; h[i] = h[p]; h[p] = tmp;
        i = p;
    }
}

static int cmp_best_first(const void *a, const void *b) {
    const Hit *x = a, *y = b;
    if (worse(x, y)) return 1;
    if (worse(y, x)) return -1;
    return 0;
}

void search(const Index *ix, const char *query, size_t k, Results *out) {
    memset(out, 0, sizeof(*out));
    Query q;
    query_parse(&q, ix, query);

    /* Union of the clauses (OR). */
    IdList all = {xmalloc(sizeof(uint32_t)), 0};
    for (size_t i = 0; i < q.n; i++) {
        IdList c = clause_docs(&q.clauses[i]);
        uint32_t *merged = xmalloc((all.n + c.n + 1) * sizeof(uint32_t));
        size_t n = union_sorted(all.ids, all.n, c.ids, c.n, merged);
        free(all.ids);
        free(c.ids);
        all.ids = merged;
        all.n = n;
    }

    /* Distinct positive terms used for ranking. */
    const Term **rank = NULL;
    size_t nrank = 0;
    for (size_t i = 0; i < q.n; i++)
        for (size_t j = 0; j < q.clauses[i].n; j++) {
            const Item *it = &q.clauses[i].items[j];
            if (it->neg) continue;
            for (size_t w = 0; w < it->nterms; w++) {
                int seen = 0;
                for (size_t r = 0; r < nrank; r++) seen |= rank[r] == it->terms[w];
                if (seen) continue;
                rank = xrealloc(rank, (nrank + 1) * sizeof(*rank));
                rank[nrank++] = it->terms[w];
            }
        }

    out->total = all.n;
    out->hits = xmalloc((k ? k : 1) * sizeof(Hit));
    for (size_t i = 0; i < all.n && k > 0; i++) {
        Hit h = {all.ids[i], 0.0};
        for (size_t r = 0; r < nrank; r++) h.score += bm25_term(ix, rank[r], h.doc);
        if (out->n < k) {
            out->hits[out->n] = h;
            heap_sift_up(out->hits, out->n++);
        } else if (worse(&out->hits[0], &h)) {
            out->hits[0] = h;
            heap_sift_down(out->hits, out->n, 0);
        }
    }
    qsort(out->hits, out->n, sizeof(Hit), cmp_best_first);

    free(rank);
    free(all.ids);
    query_free(&q);
}

void results_free(Results *r) {
    free(r->hits);
    memset(r, 0, sizeof(*r));
}
