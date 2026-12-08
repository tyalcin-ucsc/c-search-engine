#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hashmap.h"
#include "index.h"
#include "json.h"
#include "server.h"
#include "query.h"
#include "store.h"
#include "tokenize.h"
#include "util.h"

static int failures = 0, checks = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        checks++;                                                            \
        if (!(cond)) {                                                       \
            failures++;                                                      \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
        }                                                                    \
    } while (0)

/* ---------- helpers ---------- */

/* Runs a query and writes the matching doc ids (best first) into ids. */
static size_t run(const Index *ix, const char *q, uint32_t *ids, size_t max) {
    Results r;
    search(ix, q, max, &r);
    for (size_t i = 0; i < r.n; i++) ids[i] = r.hits[i].doc;
    size_t total = r.total;
    results_free(&r);
    return total;
}

static int same_set(const uint32_t *got, size_t n, const uint32_t *want, size_t m) {
    if (n != m) return 0;
    for (size_t i = 0; i < m; i++) {
        int found = 0;
        for (size_t j = 0; j < n; j++) found |= got[j] == want[i];
        if (!found) return 0;
    }
    return 1;
}

#define EXPECT_SET(ix, q, ...)                                               \
    do {                                                                     \
        uint32_t want_[] = {__VA_ARGS__};                                    \
        uint32_t got_[64];                                                   \
        size_t n_ = run((ix), (q), got_, 64);                                \
        checks++;                                                            \
        if (!same_set(got_, n_, want_, sizeof(want_) / sizeof(want_[0]))) {  \
            failures++;                                                      \
            fprintf(stderr, "FAIL %s:%d: query [%s] returned %zu docs\n",    \
                    __FILE__, __LINE__, (q), n_);                            \
        }                                                                    \
    } while (0)

static void build_small(Index *ix) {
    index_init(ix);
    const char *docs[] = {
        "The quick brown fox jumps over the lazy dog",  /* 0 */
        "Quick brown dogs are not foxes",               /* 1 */
        "A lazy brown cat",                             /* 2 */
        "brown fox, brown fox, brown fox!",             /* 3 */
        "Nothing relevant here at all",                 /* 4 */
    };
    for (size_t i = 0; i < 5; i++) {
        char path[16];
        snprintf(path, sizeof(path), "doc%zu", i);
        index_add_doc(ix, path, path, docs[i], strlen(docs[i]));
    }
}

/* ---------- tests ---------- */

static void test_varint(void) {
    uint32_t vals[] = {0, 1, 127, 128, 300, 16383, 16384, 2097151, 268435455, 4294967295u};
    for (size_t i = 0; i < sizeof(vals) / sizeof(vals[0]); i++) {
        uint8_t buf[8];
        size_t n = varint_put(buf, vals[i]);
        uint32_t back = 0;
        CHECK(varint_get(buf, n, &back) == n);
        CHECK(back == vals[i]);
        CHECK(varint_get(buf, n - 1, &back) == 0 || n == 1); /* truncated input */
    }
    uint8_t one[1];
    CHECK(varint_put(one, 127) == 1);
    uint8_t overflow[5] = {0xFF, 0xFF, 0xFF, 0xFF, 0x7F};
    uint32_t v;
    CHECK(varint_get(overflow, 5, &v) == 0);
}

static void test_hashmap(void) {
    HashMap m;
    hm_init(&m, 4);
    char key[32];
    int fresh = 1;
    for (long i = 0; i < 20000; i++) {
        snprintf(key, sizeof(key), "key%ld", i);
        fresh &= hm_put(&m, key, strlen(key), (void *)(i + 1)) == NULL;
    }
    CHECK(fresh);
    CHECK(m.size == 20000);
    CHECK(m.cap >= 20000 * 10 / 7);
    int all_found = 1;
    for (long i = 0; i < 20000; i++) {
        snprintf(key, sizeof(key), "key%ld", i);
        all_found &= hm_get(&m, key, strlen(key)) == (void *)(i + 1);
    }
    CHECK(all_found);
    CHECK(hm_get(&m, "missing", 7) == NULL);
    CHECK(hm_put(&m, "key5", 4, (void *)99) == (void *)6); /* replace returns old */
    CHECK(hm_get(&m, "key5", 4) == (void *)99);
    CHECK(m.size == 20000);
    CHECK(hm_get(&m, "key50", 4) == (void *)99); /* length-limited lookup */
    hm_free(&m);
}

typedef struct {
    char toks[16][MAX_TOKEN_LEN + 1];
    unsigned pos[16];
    int n;
} TokOut;

static void grab(const char *t, size_t len, unsigned pos, void *ctx) {
    TokOut *o = ctx;
    if (o->n < 16) {
        memcpy(o->toks[o->n], t, len + 1);
        o->pos[o->n++] = pos;
    }
}

static void test_tokenizer(void) {
    TokOut o = {0};
    const char *s = "The C99 Compiler, and THE linker... "
                    "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa x";
    unsigned kept = tokenize(s, strlen(s), grab, &o);
    CHECK(kept == 4);
    CHECK(o.n == 4);
    CHECK(strcmp(o.toks[0], "c99") == 0 && o.pos[0] == 0);
    CHECK(strcmp(o.toks[1], "compiler") == 0 && o.pos[1] == 1);
    CHECK(strcmp(o.toks[2], "linker") == 0 && o.pos[2] == 2);
    CHECK(strcmp(o.toks[3], "x") == 0 && o.pos[3] == 3); /* long token skipped */
    CHECK(is_stopword("the", 3));
    CHECK(is_stopword("then", 4));
    CHECK(!is_stopword("thermal", 7));
    CHECK(tokenize("", 0, NULL, NULL) == 0);
}

static void test_set_ops(void) {
    uint32_t a[] = {1, 3, 5, 7, 9}, b[] = {2, 3, 4, 9, 10}, out[16];
    CHECK(intersect_sorted(a, 5, b, 5, out) == 2 && out[0] == 3 && out[1] == 9);
    size_t n = union_sorted(a, 5, b, 5, out);
    uint32_t u[] = {1, 2, 3, 4, 5, 7, 9, 10};
    CHECK(n == 8 && memcmp(out, u, sizeof(u)) == 0);
    n = subtract_sorted(a, 5, b, 5, out);
    CHECK(n == 3 && out[0] == 1 && out[1] == 5 && out[2] == 7);
    CHECK(intersect_sorted(a, 0, b, 5, out) == 0);
    CHECK(union_sorted(a, 0, b, 0, out) == 0);
}

static void test_queries(void) {
    Index ix;
    build_small(&ix);

    EXPECT_SET(&ix, "brown", 0, 1, 2, 3);
    EXPECT_SET(&ix, "quick fox", 0);              /* doc 1 has "foxes", not "fox" */
    EXPECT_SET(&ix, "QUICK Brown", 0, 1);         /* case-insensitive */
    EXPECT_SET(&ix, "\"brown fox\"", 0, 3);
    EXPECT_SET(&ix, "\"fox brown\"", 3);          /* word order matters */
    EXPECT_SET(&ix, "\"lazy dog\"", 0);
    EXPECT_SET(&ix, "\"over the lazy\"", 0);      /* stopwords inside a phrase */
    EXPECT_SET(&ix, "brown -fox", 1, 2);
    EXPECT_SET(&ix, "brown -\"brown fox\"", 1, 2);
    EXPECT_SET(&ix, "cat OR dog", 0, 2);
    EXPECT_SET(&ix, "cat OR zebra", 2);
    EXPECT_SET(&ix, "brown fox OR nothing", 0, 3, 4);

    uint32_t ids[8];
    CHECK(run(&ix, "the", ids, 8) == 0);           /* only stopwords */
    CHECK(run(&ix, "zebra", ids, 8) == 0);         /* unknown word */
    CHECK(run(&ix, "brown zebra", ids, 8) == 0);   /* AND with unknown */
    CHECK(run(&ix, "-fox", ids, 8) == 0);          /* NOT alone matches nothing */
    CHECK(run(&ix, "", ids, 8) == 0);
    CHECK(run(&ix, "OR OR brown OR", ids, 8) == 4);
    CHECK(run(&ix, "\"unterminated phrase", ids, 8) == 0);

    /* Ranking: doc 3 says "fox" three times in a short doc. */
    CHECK(run(&ix, "fox", ids, 8) == 2 && ids[0] == 3 && ids[1] == 0);
    /* Top-k returns k hits but reports the full count. */
    CHECK(run(&ix, "brown", ids, 2) == 4);

    /* BM25: rarer words weigh more than common ones. */
    Term *brown = index_term(&ix, "brown", 5), *cat = index_term(&ix, "cat", 3);
    CHECK(brown && cat);
    CHECK(bm25_term(&ix, cat, 2) > bm25_term(&ix, brown, 2));
    CHECK(bm25_term(&ix, cat, 0) == 0.0);

    index_free(&ix);
}

static void test_file_headers(void) {
    const char *path = "build/test_post.txt";
    FILE *f = fopen(path, "w");
    CHECK(f != NULL);
    if (!f) return;
    fputs("From: someone@example.com (Somebody)\n"
          "Subject: Re: Shuttle launch schedule\n"
          "Organization: Example University\n"
          "Lines: 3\n"
          "\n"
          "The orbiter rolls out next week.\n",
          f);
    fclose(f);
    Index ix;
    index_init(&ix);
    CHECK(index_add_file(&ix, path) == 0);
    CHECK(ix.ndocs == 1);
    CHECK(strcmp(ix.docs[0].title, "Re: Shuttle launch schedule") == 0);
    CHECK(index_term(&ix, "shuttle", 7) != NULL);      /* subject is indexed */
    CHECK(index_term(&ix, "orbiter", 7) != NULL);      /* body is indexed */
    CHECK(index_term(&ix, "example", 7) == NULL);      /* other headers are not */
    CHECK(index_term(&ix, "organization", 12) == NULL);
    index_free(&ix);

    f = fopen(path, "w");
    fputs("Plain text without headers\nsecond line\n", f);
    fclose(f);
    index_init(&ix);
    CHECK(index_add_file(&ix, path) == 0);
    CHECK(strcmp(ix.docs[0].title, "Plain text without headers") == 0);
    CHECK(index_term(&ix, "plain", 5) != NULL);
    index_free(&ix);
    remove(path);
}

static void test_store_roundtrip(void) {
    const char *path = "build/test_index.idx";
    Index a, b;
    build_small(&a);
    size_t bytes = 0;
    CHECK(store_save(&a, path, &bytes) == 0 && bytes > 0);
    CHECK(store_load(&b, path) == 0);
    CHECK(b.ndocs == a.ndocs && b.nterms == a.nterms && b.total_len == a.total_len);

    const char *queries[] = {"brown", "\"brown fox\"", "brown -fox", "cat OR dog", "fox"};
    for (size_t i = 0; i < 5; i++) {
        Results ra, rb;
        search(&a, queries[i], 10, &ra);
        search(&b, queries[i], 10, &rb);
        int same = ra.n == rb.n && ra.total == rb.total;
        for (size_t j = 0; same && j < ra.n; j++)
            same = ra.hits[j].doc == rb.hits[j].doc && fabs(ra.hits[j].score - rb.hits[j].score) < 1e-9;
        CHECK(same);
        results_free(&ra);
        results_free(&rb);
    }
    index_free(&b);

    /* Truncated and corrupted files are rejected, not crashed on. */
    size_t len;
    char *raw = read_file(path, &len);
    CHECK(raw != NULL);
    int rejected_all = 1;
    for (size_t cut = 0; cut < len; cut++) {
        FILE *f = fopen(path, "wb");
        fwrite(raw, 1, cut, f);
        fclose(f);
        if (store_load(&b, path) == 0) { rejected_all = 0; index_free(&b); }
    }
    CHECK(rejected_all);
    raw[0] = 'X';
    FILE *f = fopen(path, "wb");
    fwrite(raw, 1, len, f);
    fclose(f);
    CHECK(store_load(&b, path) == -2);
    CHECK(store_load(&b, "build/does_not_exist.idx") == -1);
    free(raw);
    remove(path);
    index_free(&a);
}

static void test_json_and_http(void) {
    char a[] = "space+shuttle%20launch%2B%22x%22", b[] = "bad%zz%4", c[] = "nul%00byte";
    url_decode(a);
    url_decode(b);
    url_decode(c);
    CHECK(strcmp(a, "space shuttle launch+\"x\"") == 0);
    CHECK(strcmp(b, "bad%zz%4") == 0);       /* invalid escapes are kept */
    CHECK(strcmp(c, "nul byte") == 0);       /* never decodes to a NUL */

    StrBuf sb = {0};
    sb_json_string(&sb, "say \"hi\"\n\ttab\\ \x01");
    CHECK(strcmp(sb.s, "\"say \\\"hi\\\"\\n\\ttab\\\\ \\u0001\"") == 0);
    free(sb.s);

    Index ix;
    build_small(&ix);
    int status = 0;
    char *body = handle_target(&ix, "/health", &status);
    CHECK(status == 200 && strstr(body, "\"documents\":5") != NULL);
    free(body);
    body = handle_target(&ix, "/search?q=%22brown+fox%22&k=1", &status);
    CHECK(status == 200);
    CHECK(strstr(body, "\"total\":2") != NULL);
    CHECK(strstr(body, "\"rank\":1") != NULL && strstr(body, "\"rank\":2") == NULL);
    CHECK(strstr(body, "\"query\":\"\\\"brown fox\\\"\"") != NULL);
    free(body);
    body = handle_target(&ix, "/search?k=3", &status);
    CHECK(status == 400);
    free(body);
    body = handle_target(&ix, "/search?q=brown&k=99999", &status);
    CHECK(status == 200 && strstr(body, "\"total\":4") != NULL);
    free(body);
    body = handle_target(&ix, "/nope", &status);
    CHECK(status == 404);
    free(body);
    index_free(&ix);
}

int main(void) {
    test_varint();
    test_hashmap();
    test_tokenizer();
    test_set_ops();
    test_queries();
    test_file_headers();
    test_store_roundtrip();
    test_json_and_http();
    if (failures) {
        fprintf(stderr, "%d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("all %d checks passed\n", checks);
    return 0;
}
