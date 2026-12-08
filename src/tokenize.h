#ifndef TOKENIZE_H
#define TOKENIZE_H

#include <stddef.h>

#define MAX_TOKEN_LEN 40

/*
 * Splits text into lowercase alphanumeric tokens. Tokens longer than
 * MAX_TOKEN_LEN (usually encoded binary data) and stopwords are skipped.
 * For every kept token the callback receives the token and its position;
 * positions count kept tokens only, so phrase search ignores stopwords.
 * Returns the number of tokens kept.
 */
typedef void (*token_fn)(const char *tok, size_t len, unsigned pos, void *ctx);

unsigned tokenize(const char *text, size_t len, token_fn fn, void *ctx);

int is_stopword(const char *tok, size_t len);

#endif
