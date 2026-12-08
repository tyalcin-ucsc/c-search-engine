#define _DEFAULT_SOURCE
#include "index.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "tokenize.h"
#include "util.h"

void index_init(Index *ix) {
    memset(ix, 0, sizeof(*ix));
    hm_init(&ix->terms, 1 << 16);
}

void index_free(Index *ix) {
    for (size_t i = 0; i < ix->ndocs; i++) {
        free(ix->docs[i].path);
        free(ix->docs[i].title);
    }
    free(ix->docs);
    for (size_t i = 0; i < ix->nterms; i++) {
        Term *t = ix->term_list[i];
        free(t->text);
        free(t->docs);
        free(t->tfs);
        free(t->pos_off);
        free(t->pos);
        free(t);
    }
    free(ix->term_list);
    hm_free(&ix->terms);
    memset(ix, 0, sizeof(*ix));
}

Term *index_new_term(Index *ix, const char *text, size_t len) {
    Term *t = xcalloc(1, sizeof(Term));
    t->text = xstrndup(text, len);
    hm_put(&ix->terms, text, len, t);
    VEC_RESERVE(ix->term_list, ix->tcap, ix->nterms + 1);
    ix->term_list[ix->nterms++] = t;
    return t;
}

Term *index_term(const Index *ix, const char *text, size_t len) {
    return hm_get(&ix->terms, text, len);
}

long term_find_doc(const Term *t, uint32_t doc) {
    size_t lo = 0, hi = t->n;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (t->docs[mid] < doc) lo = mid + 1;
        else hi = mid;
    }
    return (lo < t->n && t->docs[lo] == doc) ? (long)lo : -1;
}

double index_avg_len(const Index *ix) {
    return ix->ndocs ? (double)ix->total_len / (double)ix->ndocs : 0.0;
}

typedef struct {
    Index *ix;
    uint32_t doc;
} AddCtx;

static void add_token(const char *tok, size_t len, unsigned pos, void *vctx) {
    AddCtx *c = vctx;
    Term *t = index_term(c->ix, tok, len);
    if (!t) t = index_new_term(c->ix, tok, len);
    if (t->n == 0 || t->docs[t->n - 1] != c->doc) {
        if (t->n == t->cap) {
            size_t cap = t->cap ? t->cap * 2 : 2;
            t->docs = xrealloc(t->docs, cap * sizeof(uint32_t));
            t->tfs = xrealloc(t->tfs, cap * sizeof(uint32_t));
            t->pos_off = xrealloc(t->pos_off, cap * sizeof(uint32_t));
            t->cap = cap;
        }
        t->docs[t->n] = c->doc;
        t->tfs[t->n] = 0;
        t->pos_off[t->n] = (uint32_t)t->npos;
        t->n++;
    }
    t->tfs[t->n - 1]++;
    VEC_RESERVE(t->pos, t->poscap, t->npos + 1);
    t->pos[t->npos++] = pos;
}

uint32_t index_add_doc(Index *ix, const char *path, const char *title,
                       const char *text, size_t len) {
    VEC_RESERVE(ix->docs, ix->dcap, ix->ndocs + 1);
    uint32_t id = (uint32_t)ix->ndocs++;
    Doc *d = &ix->docs[id];
    d->path = xstrndup(path, strlen(path));
    d->title = xstrndup(title, strlen(title));
    AddCtx ctx = {ix, id};
    d->len = tokenize(text, len, add_token, &ctx);
    ix->total_len += d->len;
    return id;
}

/* True if the line [s, e) looks like "Header-Name: value". */
static int is_header_line(const char *s, const char *e) {
    const char *p = s;
    while (p < e && (*p == '-' || (*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z'))) p++;
    return p > s && p < e && *p == ':';
}

int index_add_file(Index *ix, const char *path) {
    size_t len;
    char *buf = read_file(path, &len);
    if (!buf) return -1;

    const char *body = buf;
    const char *subj = NULL;
    size_t subj_len = 0;

    /* Detect a header block: header lines up to the first empty line. */
    const char *p = buf, *end = buf + len;
    int headers = 1;
    while (p < end) {
        const char *eol = memchr(p, '\n', (size_t)(end - p));
        if (!eol) eol = end;
        if (eol == p) { body = eol + 1; break; }          /* blank line */
        if (p == buf && !is_header_line(p, eol)) { headers = 0; break; }
        if (*p != ' ' && *p != '\t' && !is_header_line(p, eol)) { headers = 0; break; }
        if ((size_t)(eol - p) > 9 && strncmp(p, "Subject: ", 9) == 0) {
            subj = p + 9;
            subj_len = (size_t)(eol - subj);
        }
        p = eol + 1;
    }
    if (!headers || p >= end) { body = buf; subj = NULL; subj_len = 0; }
    if (body > end) body = end;

    /* Title: the Subject, or the first non-empty line, trimmed to 100 chars. */
    char title[101];
    const char *ts = subj;
    size_t tl = subj_len;
    if (!ts) {
        const char *q = body;
        while (q < end && (*q == '\n' || *q == ' ')) q++;
        const char *qe = memchr(q, '\n', (size_t)(end - q));
        ts = q;
        tl = (size_t)((qe ? qe : end) - q);
    }
    if (tl > 100) tl = 100;
    memcpy(title, ts, tl);
    title[tl] = '\0';
    for (size_t i = 0; i < tl; i++) if (title[i] == '\r' || title[i] == '\t') title[i] = ' ';

    /* Index the subject together with the body. */
    size_t body_len = (size_t)(end - body);
    size_t text_len = subj_len + 1 + body_len;
    char *text = xmalloc(text_len + 1);
    if (subj_len) memcpy(text, subj, subj_len);
    text[subj_len] = '\n';
    memcpy(text + subj_len + 1, body, body_len);
    text[text_len] = '\0';

    index_add_doc(ix, path, title, text, text_len);
    free(text);
    free(buf);
    return 0;
}

static int cmp_str(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}

size_t index_add_dir(Index *ix, const char *dir) {
    DIR *d = opendir(dir);
    if (!d) return 0;
    char **names = NULL;
    size_t n = 0, cap = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        VEC_RESERVE(names, cap, n + 1);
        names[n++] = xstrndup(e->d_name, strlen(e->d_name));
    }
    closedir(d);
    qsort(names, n, sizeof(char *), cmp_str);

    size_t added = 0;
    for (size_t i = 0; i < n; i++) {
        size_t plen = strlen(dir) + 1 + strlen(names[i]) + 1;
        char *path = xmalloc(plen);
        snprintf(path, plen, "%s/%s", dir, names[i]);
        struct stat st;
        if (stat(path, &st) == 0) {
            if (S_ISDIR(st.st_mode)) added += index_add_dir(ix, path);
            else if (S_ISREG(st.st_mode) && index_add_file(ix, path) == 0) added++;
        }
        free(path);
        free(names[i]);
    }
    free(names);
    return added;
}
