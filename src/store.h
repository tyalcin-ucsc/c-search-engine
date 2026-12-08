#ifndef STORE_H
#define STORE_H

#include <stddef.h>
#include <stdint.h>

#include "index.h"

/*
 * On-disk index format (version 1). All integers are unsigned LEB128
 * varints. Document ids and positions are delta-encoded, so most of them
 * fit in a single byte.
 *
 *   magic "CSEIDX" + version byte
 *   ndocs, then per doc: len, path, title  (strings: length + bytes)
 *   nterms, then per term: text, npostings,
 *     per posting: doc delta, tf, tf position deltas
 */

/* Varint helpers, exposed for tests. Returns bytes written / read (0 = error). */
size_t varint_put(uint8_t *out, uint32_t v);
size_t varint_get(const uint8_t *in, size_t avail, uint32_t *v);

/* Returns 0 on success. bytes_out (optional) receives the file size. */
int store_save(const Index *ix, const char *path, size_t *bytes_out);
int store_load(Index *ix, const char *path);

#endif
