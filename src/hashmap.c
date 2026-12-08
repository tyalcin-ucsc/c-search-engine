#include "hashmap.h"

#include <stdlib.h>
#include <string.h>

#include "util.h"

uint32_t hash_fnv1a(const char *s, size_t len) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; i++) {
        h ^= (unsigned char)s[i];
        h *= 16777619u;
    }
    return h;
}

void hm_init(HashMap *m, size_t initial_cap) {
    size_t cap = 16;
    while (cap < initial_cap) cap <<= 1;
    m->cap = cap;
    m->size = 0;
    m->keys = xcalloc(cap, sizeof(char *));
    m->vals = xcalloc(cap, sizeof(void *));
    m->hashes = xcalloc(cap, sizeof(uint32_t));
}

void hm_free(HashMap *m) {
    for (size_t i = 0; i < m->cap; i++) free(m->keys[i]);
    free(m->keys);
    free(m->vals);
    free(m->hashes);
    memset(m, 0, sizeof(*m));
}

static int key_eq(const char *stored, const char *key, size_t len) {
    return strncmp(stored, key, len) == 0 && stored[len] == '\0';
}

static size_t find_slot(const HashMap *m, const char *key, size_t len, uint32_t h) {
    size_t mask = m->cap - 1;
    size_t i = h & mask;
    while (m->keys[i]) {
        if (m->hashes[i] == h && key_eq(m->keys[i], key, len)) return i;
        i = (i + 1) & mask;
    }
    return i; /* empty slot */
}

static void grow(HashMap *m) {
    HashMap bigger;
    hm_init(&bigger, m->cap * 2);
    for (size_t i = 0; i < m->cap; i++) {
        if (!m->keys[i]) continue;
        size_t mask = bigger.cap - 1;
        size_t j = m->hashes[i] & mask;
        while (bigger.keys[j]) j = (j + 1) & mask;
        bigger.keys[j] = m->keys[i]; /* move ownership of the key */
        bigger.vals[j] = m->vals[i];
        bigger.hashes[j] = m->hashes[i];
    }
    bigger.size = m->size;
    free(m->keys);
    free(m->vals);
    free(m->hashes);
    *m = bigger;
}

void *hm_get(const HashMap *m, const char *key, size_t len) {
    uint32_t h = hash_fnv1a(key, len);
    size_t i = find_slot(m, key, len, h);
    return m->keys[i] ? m->vals[i] : NULL;
}

void *hm_put(HashMap *m, const char *key, size_t len, void *val) {
    if ((m->size + 1) * 10 > m->cap * 7) grow(m);
    uint32_t h = hash_fnv1a(key, len);
    size_t i = find_slot(m, key, len, h);
    if (m->keys[i]) {
        void *old = m->vals[i];
        m->vals[i] = val;
        return old;
    }
    m->keys[i] = xstrndup(key, len);
    m->vals[i] = val;
    m->hashes[i] = h;
    m->size++;
    return NULL;
}
