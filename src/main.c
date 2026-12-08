#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "index.h"
#include "query.h"
#include "server.h"
#include "store.h"
#include "util.h"

static void usage(void) {
    fprintf(stderr,
            "usage:\n"
            "  cse index  <dir> <out.idx>          build an index from every file under dir\n"
            "  cse search <file.idx> <query> [-k N] print the top N results (default 10)\n"
            "  cse repl   <file.idx>               interactive search\n"
            "  cse bench  <file.idx> <queries.txt> [-r rounds]\n"
            "  cse serve  <file.idx> [port] [threads]  JSON API: /search?q=...&k=10, /health\n"
            "\nquery syntax: words are ANDed; \"exact phrase\"; -exclude; a OR b\n");
    exit(2);
}

static void load_or_die(Index *ix, const char *path) {
    double t0 = now_ms();
    int rc = store_load(ix, path);
    if (rc == -1) die("cannot read %s", path);
    if (rc != 0) die("%s is not a valid index file", path);
    fprintf(stderr, "loaded %zu documents, %zu terms in %.0f ms\n", ix->ndocs, ix->nterms,
            now_ms() - t0);
}

static void print_results(const Index *ix, const Results *r, double ms) {
    printf("%zu matching documents (%.2f ms)\n", r->total, ms);
    for (size_t i = 0; i < r->n; i++) {
        const Doc *d = &ix->docs[r->hits[i].doc];
        printf("%2zu. [%.2f] %s\n    %s\n", i + 1, r->hits[i].score, d->title, d->path);
    }
}

static int cmd_index(int argc, char **argv) {
    if (argc != 4) usage();
    Index ix;
    index_init(&ix);
    double t0 = now_ms();
    size_t n = index_add_dir(&ix, argv[2]);
    double t1 = now_ms();
    if (n == 0) die("no files found under %s", argv[2]);
    size_t bytes = 0;
    if (store_save(&ix, argv[3], &bytes) != 0) die("cannot write %s", argv[3]);
    double t2 = now_ms();
    size_t postings = 0, positions = 0;
    for (size_t i = 0; i < ix.nterms; i++) {
        postings += ix.term_list[i]->n;
        positions += ix.term_list[i]->npos;
    }
    printf("indexed %zu documents, %zu unique terms, %zu postings, %zu positions\n", n, ix.nterms,
           postings, positions);
    printf("build %.0f ms, save %.0f ms, index file %.1f MB\n", t1 - t0, t2 - t1,
           (double)bytes / (1024.0 * 1024.0));
    index_free(&ix);
    return 0;
}

static int cmd_search(int argc, char **argv) {
    if (argc < 4) usage();
    size_t k = 10;
    if (argc == 6 && strcmp(argv[4], "-k") == 0) k = (size_t)strtoul(argv[5], NULL, 10);
    else if (argc != 4) usage();
    Index ix;
    load_or_die(&ix, argv[2]);
    Results r;
    double t0 = now_ms();
    search(&ix, argv[3], k, &r);
    print_results(&ix, &r, now_ms() - t0);
    results_free(&r);
    index_free(&ix);
    return 0;
}

static int cmd_repl(int argc, char **argv) {
    if (argc != 3) usage();
    Index ix;
    load_or_die(&ix, argv[2]);
    char line[1024];
    printf("search> ");
    fflush(stdout);
    while (fgets(line, sizeof(line), stdin)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (line[0]) {
            Results r;
            double t0 = now_ms();
            search(&ix, line, 10, &r);
            print_results(&ix, &r, now_ms() - t0);
            results_free(&r);
        }
        printf("search> ");
        fflush(stdout);
    }
    printf("\n");
    index_free(&ix);
    return 0;
}

static int cmp_double(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static int cmd_bench(int argc, char **argv) {
    if (argc < 4) usage();
    int rounds = 20;
    if (argc == 6 && strcmp(argv[4], "-r") == 0) rounds = atoi(argv[5]);
    if (rounds < 1) rounds = 1;
    Index ix;
    load_or_die(&ix, argv[2]);

    FILE *f = fopen(argv[3], "r");
    if (!f) die("cannot read %s", argv[3]);
    char **queries = NULL;
    size_t nq = 0, cap = 0;
    char line[1024];
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (!line[0] || line[0] == '#') continue;
        VEC_RESERVE(queries, cap, nq + 1);
        queries[nq++] = xstrndup(line, strlen(line));
    }
    fclose(f);
    if (nq == 0) die("no queries in %s", argv[3]);

    size_t total = nq * (size_t)rounds;
    double *ms = xmalloc(total * sizeof(double));
    size_t m = 0;
    for (int r = 0; r < rounds; r++)
        for (size_t i = 0; i < nq; i++) {
            Results res;
            double t0 = now_ms();
            search(&ix, queries[i], 10, &res);
            ms[m++] = now_ms() - t0;
            results_free(&res);
        }
    qsort(ms, total, sizeof(double), cmp_double);
    double sum = 0;
    for (size_t i = 0; i < total; i++) sum += ms[i];
    printf("%zu queries x %d rounds: mean %.3f ms, median %.3f ms, p99 %.3f ms, max %.3f ms\n", nq,
           rounds, sum / (double)total, ms[total / 2], ms[(size_t)((double)total * 0.99)],
           ms[total - 1]);
    free(ms);
    for (size_t i = 0; i < nq; i++) free(queries[i]);
    free(queries);
    index_free(&ix);
    return 0;
}

static int cmd_serve(int argc, char **argv) {
    if (argc < 3 || argc > 5) usage();
    int port = argc >= 4 ? atoi(argv[3]) : 8080;
    int threads = argc >= 5 ? atoi(argv[4]) : 4;
    if (port <= 0 || port > 65535) die("invalid port");
    Index ix;
    load_or_die(&ix, argv[2]);
    int rc = serve(&ix, port, threads);
    index_free(&ix);
    return rc;
}

int main(int argc, char **argv) {
    if (argc < 2) usage();
    if (strcmp(argv[1], "index") == 0) return cmd_index(argc, argv);
    if (strcmp(argv[1], "search") == 0) return cmd_search(argc, argv);
    if (strcmp(argv[1], "repl") == 0) return cmd_repl(argc, argv);
    if (strcmp(argv[1], "bench") == 0) return cmd_bench(argc, argv);
    if (strcmp(argv[1], "serve") == 0) return cmd_serve(argc, argv);
    usage();
    return 2;
}
