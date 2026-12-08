#include "store.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "util.h"

static const char MAGIC[6] = {'C', 'S', 'E', 'I', 'D', 'X'};
#define FORMAT_VERSION 1

size_t varint_put(uint8_t *out, uint32_t v) {
    size_t n = 0;
    while (v >= 0x80) {
        out[n++] = (uint8_t)(v | 0x80);
        v >>= 7;
    }
    out[n++] = (uint8_t)v;
    return n;
}

size_t varint_get(const uint8_t *in, size_t avail, uint32_t *v) {
    uint32_t result = 0;
    for (size_t i = 0; i < avail && i < 5; i++) {
        uint32_t byte = in[i];
        if (i == 4 && byte > 0x0F) return 0; /* would overflow 32 bits */
        result |= (byte & 0x7F) << (7 * i);
        if (!(byte & 0x80)) {
            *v = result;
            return i + 1;
        }
    }
    return 0;
}

/* ---- writing: a growable byte buffer flushed once at the end ---- */

typedef struct {
    uint8_t *data;
    size_t len, cap;
} Buf;

static void buf_bytes(Buf *b, const void *p, size_t n) {
    VEC_RESERVE(b->data, b->cap, b->len + n);
    memcpy(b->data + b->len, p, n);
    b->len += n;
}

static void buf_varint(Buf *b, uint32_t v) {
    VEC_RESERVE(b->data, b->cap, b->len + 5);
    b->len += varint_put(b->data + b->len, v);
}

static void buf_str(Buf *b, const char *s) {
    size_t n = strlen(s);
    buf_varint(b, (uint32_t)n);
    buf_bytes(b, s, n);
}

int store_save(const Index *ix, const char *path, size_t *bytes_out) {
    Buf b = {0};
    uint8_t version = FORMAT_VERSION;
    buf_bytes(&b, MAGIC, sizeof(MAGIC));
    buf_bytes(&b, &version, 1);

    buf_varint(&b, (uint32_t)ix->ndocs);
    for (size_t i = 0; i < ix->ndocs; i++) {
        buf_varint(&b, ix->docs[i].len);
        buf_str(&b, ix->docs[i].path);
        buf_str(&b, ix->docs[i].title);
    }

    buf_varint(&b, (uint32_t)ix->nterms);
    for (size_t i = 0; i < ix->nterms; i++) {
        const Term *t = ix->term_list[i];
        buf_str(&b, t->text);
        buf_varint(&b, (uint32_t)t->n);
        uint32_t prev_doc = 0;
        for (size_t j = 0; j < t->n; j++) {
            buf_varint(&b, t->docs[j] - prev_doc);
            prev_doc = t->docs[j];
            buf_varint(&b, t->tfs[j]);
            uint32_t prev_pos = 0;
            const uint32_t *p = t->pos + t->pos_off[j];
            for (uint32_t k = 0; k < t->tfs[j]; k++) {
                buf_varint(&b, p[k] - prev_pos);
                prev_pos = p[k];
            }
        }
    }

    FILE *f = fopen(path, "wb");
    if (!f) { free(b.data); return -1; }
    size_t wrote = fwrite(b.data, 1, b.len, f);
    int ok = (wrote == b.len) && fclose(f) == 0;
    if (bytes_out) *bytes_out = b.len;
    free(b.data);
    return ok ? 0 : -1;
}

/* ---- reading: a cursor over the whole file in memory ---- */

typedef struct {
    const uint8_t *p, *end;
    int bad;
} Cur;

static uint32_t cur_varint(Cur *c) {
    uint32_t v = 0;
    size_t n = c->bad ? 0 : varint_get(c->p, (size_t)(c->end - c->p), &v);
    if (!n) { c->bad = 1; return 0; }
    c->p += n;
    return v;
}

static const char *cur_str(Cur *c, size_t *len) {
    uint32_t n = cur_varint(c);
    if (c->bad || (size_t)(c->end - c->p) < n) { c->bad = 1; *len = 0; return ""; }
    const char *s = (const char *)c->p;
    c->p += n;
    *len = n;
    return s;
}

int store_load(Index *ix, const char *path) {
    size_t size;
    char *raw = read_file(path, &size);
    if (!raw) return -1;
    if (size < sizeof(MAGIC) + 1 || memcmp(raw, MAGIC, sizeof(MAGIC)) != 0 ||
        (uint8_t)raw[sizeof(MAGIC)] != FORMAT_VERSION) {
        free(raw);
        return -2;
    }
    Cur c = {(const uint8_t *)raw + sizeof(MAGIC) + 1, (const uint8_t *)raw + size, 0};

    index_init(ix);
    uint32_t ndocs = cur_varint(&c);
    for (uint32_t i = 0; i < ndocs && !c.bad; i++) {
        uint32_t len = cur_varint(&c);
        size_t pl, tl;
        const char *p = cur_str(&c, &pl);
        const char *t = cur_str(&c, &tl);
        if (c.bad) break;
        VEC_RESERVE(ix->docs, ix->dcap, ix->ndocs + 1);
        Doc *d = &ix->docs[ix->ndocs++];
        d->path = xstrndup(p, pl);
        d->title = xstrndup(t, tl);
        d->len = len;
        ix->total_len += len;
    }

    uint32_t nterms = cur_varint(&c);
    for (uint32_t i = 0; i < nterms && !c.bad; i++) {
        size_t tl;
        const char *text = cur_str(&c, &tl);
        uint32_t np = cur_varint(&c);
        if (c.bad) break;
        Term *t = index_new_term(ix, text, tl);
        t->cap = np ? np : 1;
        t->docs = xmalloc(t->cap * sizeof(uint32_t));
        t->tfs = xmalloc(t->cap * sizeof(uint32_t));
        t->pos_off = xmalloc(t->cap * sizeof(uint32_t));
        uint32_t doc = 0;
        for (uint32_t j = 0; j < np && !c.bad; j++) {
            uint32_t delta = cur_varint(&c);
            doc += delta;
            uint32_t tf = cur_varint(&c);
            /* doc ids must strictly increase and stay in range */
            if (c.bad || (j > 0 && delta == 0) || doc >= ix->ndocs || tf == 0) { c.bad = 1; break; }
            t->docs[t->n] = doc;
            t->tfs[t->n] = tf;
            t->pos_off[t->n] = (uint32_t)t->npos;
            t->n++;
            VEC_RESERVE(t->pos, t->poscap, t->npos + tf);
            uint32_t pos = 0;
            for (uint32_t k = 0; k < tf; k++) {
                pos += cur_varint(&c);
                t->pos[t->npos++] = pos;
            }
        }
    }

    int bad = c.bad || c.p != c.end;
    free(raw);
    if (bad) {
        index_free(ix);
        return -3;
    }
    return 0;
}
