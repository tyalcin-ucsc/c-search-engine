#ifndef INDEX_H
#define INDEX_H

#include <stddef.h>
#include <stdint.h>

#include "hashmap.h"

typedef struct {
    char *path;
    char *title;
    uint32_t len; /* number of indexed tokens */
} Doc;

/*
 * Positional postings list for one term. Documents are stored in increasing
 * id order. For posting j, the term occurs tfs[j] times in document docs[j],
 * at positions pos[pos_off[j]] .. pos[pos_off[j] + tfs[j] - 1] (increasing).
 */
typedef struct {
    char *text;
    uint32_t *docs;
    uint32_t *tfs;
    uint32_t *pos_off;
    size_t n, cap;
    uint32_t *pos;
    size_t npos, poscap;
} Term;

typedef struct {
    Doc *docs;
    size_t ndocs, dcap;
    HashMap terms;      /* term text -> Term* */
    Term **term_list;   /* same terms, in insertion order */
    size_t nterms, tcap;
    uint64_t total_len; /* sum of document lengths */
} Index;

void index_init(Index *ix);
void index_free(Index *ix);

/* Adds one document; returns its id. Text is tokenized and indexed. */
uint32_t index_add_doc(Index *ix, const char *path, const char *title,
                       const char *text, size_t len);

/* Adds a raw file: a Usenet-style header block is detected, its Subject
 * becomes the title and is indexed with the body; other headers are not. */
int index_add_file(Index *ix, const char *path);

/* Recursively indexes every regular file under dir, in sorted order.
 * Returns the number of files added. */
size_t index_add_dir(Index *ix, const char *dir);

Term *index_term(const Index *ix, const char *text, size_t len);

/* Finds posting slot of doc in term, or -1. Binary search. */
long term_find_doc(const Term *t, uint32_t doc);

/* Appends a term during loading (used by store.c). */
Term *index_new_term(Index *ix, const char *text, size_t len);

double index_avg_len(const Index *ix);

#endif
