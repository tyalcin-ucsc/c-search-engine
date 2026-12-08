#include "tokenize.h"

#include <ctype.h>
#include <string.h>

/* A short list of very common English words that carry little meaning. */
static const char *const STOPWORDS[] = {
    "a", "an", "and", "are", "as", "at", "be", "but", "by", "for", "from",
    "has", "have", "he", "her", "his", "i", "if", "in", "is", "it", "its",
    "me", "my", "not", "of", "on", "or", "our", "she", "so", "that", "the",
    "their", "them", "then", "there", "these", "they", "this", "to", "us",
    "was", "we", "were", "what", "which", "who", "will", "with", "you",
    "your", "re", "s", "t",
};

int is_stopword(const char *tok, size_t len) {
    for (size_t i = 0; i < sizeof(STOPWORDS) / sizeof(STOPWORDS[0]); i++) {
        if (strlen(STOPWORDS[i]) == len && memcmp(STOPWORDS[i], tok, len) == 0) return 1;
    }
    return 0;
}

unsigned tokenize(const char *text, size_t len, token_fn fn, void *ctx) {
    char buf[MAX_TOKEN_LEN + 1];
    unsigned pos = 0;
    size_t i = 0;
    while (i < len) {
        while (i < len && !isalnum((unsigned char)text[i])) i++;
        size_t start = i;
        while (i < len && isalnum((unsigned char)text[i])) i++;
        size_t n = i - start;
        if (n == 0 || n > MAX_TOKEN_LEN) continue;
        for (size_t k = 0; k < n; k++) buf[k] = (char)tolower((unsigned char)text[start + k]);
        buf[n] = '\0';
        if (is_stopword(buf, n)) continue;
        if (fn) fn(buf, n, pos, ctx);
        pos++;
    }
    return pos;
}
