#ifndef UTIL_H
#define UTIL_H

#include <stddef.h>
#include <stdint.h>

/* Allocation helpers that exit with a message instead of returning NULL. */
void *xmalloc(size_t n);
void *xcalloc(size_t count, size_t size);
void *xrealloc(void *p, size_t n);
char *xstrndup(const char *s, size_t n);

/* Print a message to stderr and exit(1). */
void die(const char *fmt, ...);

/* Monotonic clock in milliseconds, for benchmarks. */
double now_ms(void);

/* Read a whole file into a NUL-terminated buffer. Returns NULL on error. */
char *read_file(const char *path, size_t *len_out);

/* Grow a dynamic array so it can hold at least `need` elements. */
#define VEC_RESERVE(ptr, cap, need)                                   \
    do {                                                              \
        if ((need) > (cap)) {                                         \
            size_t new_cap_ = (cap) ? (cap) * 2 : 4;                  \
            while (new_cap_ < (need)) new_cap_ *= 2;                  \
            (ptr) = xrealloc((ptr), new_cap_ * sizeof(*(ptr)));       \
            (cap) = new_cap_;                                         \
        }                                                             \
    } while (0)

#endif
