#ifndef HASHMAP_H
#define HASHMAP_H

#include <stddef.h>
#include <stdint.h>

/*
 * String -> pointer hash map with open addressing and linear probing.
 * Keys are copied and owned by the map; values are not.
 * The table doubles when it is more than 70% full.
 */
typedef struct {
    char **keys;
    void **vals;
    uint32_t *hashes;
    size_t cap;   /* always a power of two */
    size_t size;
} HashMap;

void hm_init(HashMap *m, size_t initial_cap);
void hm_free(HashMap *m);

/* Returns the value stored for key, or NULL. */
void *hm_get(const HashMap *m, const char *key, size_t len);

/* Inserts or replaces. Returns the previous value or NULL. */
void *hm_put(HashMap *m, const char *key, size_t len, void *val);

uint32_t hash_fnv1a(const char *s, size_t len);

#endif
