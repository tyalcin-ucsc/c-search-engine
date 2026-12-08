#ifndef SERVER_H
#define SERVER_H

#include "index.h"

/*
 * Minimal HTTP/1.1 JSON API over a loaded, read-only index.
 *   GET /health                -> {"status":"ok","documents":N,"terms":M}
 *   GET /search?q=QUERY&k=10   -> search results (see results_to_json)
 * A fixed pool of worker threads accepts connections on one listening socket;
 * the index is never modified after loading, so threads share it without locks.
 * Runs until the process is stopped. Returns non-zero if it cannot listen.
 */
int serve(const Index *ix, int port, int threads);

/* Builds the HTTP response for one request line target, e.g. "/search?q=x".
 * Exposed for tests. Sets *status; the caller frees the returned body. */
char *handle_target(const Index *ix, const char *target, int *status);

#endif
