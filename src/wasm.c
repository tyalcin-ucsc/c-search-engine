/*
 * WebAssembly entry points for the browser demo (web/). Built with Emscripten:
 * the same index loader and query engine as the command-line tool, called from
 * JavaScript. The page writes the index file into Emscripten's in-memory file
 * system, calls cse_load once, then cse_search for every query.
 */
#include <emscripten.h>
#include <stdlib.h>

#include "index.h"
#include "json.h"
#include "query.h"
#include "store.h"
#include "util.h"

static Index g_index;
static int g_loaded = 0;

EMSCRIPTEN_KEEPALIVE int cse_load(const char *path) {
    if (g_loaded) index_free(&g_index);
    g_loaded = store_load(&g_index, path) == 0;
    return g_loaded ? (int)g_index.ndocs : -1;
}

EMSCRIPTEN_KEEPALIVE int cse_terms(void) { return g_loaded ? (int)g_index.nterms : 0; }

/* Returns a JSON string the caller releases with cse_free. */
EMSCRIPTEN_KEEPALIVE char *cse_search(const char *query, int k) {
    if (!g_loaded) return NULL;
    if (k < 1) k = 1;
    if (k > 100) k = 100;
    Results r;
    double t0 = now_ms();
    search(&g_index, query, (size_t)k, &r);
    char *json = results_to_json(&g_index, query, &r, now_ms() - t0);
    results_free(&r);
    return json;
}

EMSCRIPTEN_KEEPALIVE void cse_free(void *p) { free(p); }
