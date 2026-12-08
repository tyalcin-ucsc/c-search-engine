#define _POSIX_C_SOURCE 200809L
#include "server.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "json.h"
#include "query.h"
#include "util.h"

#define MAX_REQUEST 8192
#define MAX_K 100

static char *json_error(const char *msg) {
    StrBuf b = {0};
    sb_puts(&b, "{\"error\":");
    sb_json_string(&b, msg);
    sb_puts(&b, "}");
    return b.s;
}

/* Copies the value of `key` from a query string like "q=a&k=5" into out. */
static int query_param(const char *qs, const char *key, char *out, size_t outsz) {
    size_t klen = strlen(key);
    const char *p = qs;
    while (p && *p) {
        const char *amp = strchr(p, '&');
        size_t len = amp ? (size_t)(amp - p) : strlen(p);
        if (len > klen && strncmp(p, key, klen) == 0 && p[klen] == '=') {
            size_t vlen = len - klen - 1;
            if (vlen >= outsz) vlen = outsz - 1;
            memcpy(out, p + klen + 1, vlen);
            out[vlen] = '\0';
            url_decode(out);
            return 1;
        }
        p = amp ? amp + 1 : NULL;
    }
    return 0;
}

char *handle_target(const Index *ix, const char *target, int *status) {
    const char *qmark = strchr(target, '?');
    size_t path_len = qmark ? (size_t)(qmark - target) : strlen(target);
    const char *qs = qmark ? qmark + 1 : "";

    if (path_len == 7 && strncmp(target, "/health", 7) == 0) {
        StrBuf b = {0};
        sb_printf(&b, "{\"status\":\"ok\",\"documents\":%zu,\"terms\":%zu}", ix->ndocs, ix->nterms);
        *status = 200;
        return b.s;
    }
    if (path_len == 7 && strncmp(target, "/search", 7) == 0) {
        char q[1024], kbuf[16];
        if (!query_param(qs, "q", q, sizeof(q)) || q[0] == '\0') {
            *status = 400;
            return json_error("missing query parameter q");
        }
        long k = 10;
        if (query_param(qs, "k", kbuf, sizeof(kbuf))) k = strtol(kbuf, NULL, 10);
        if (k < 1) k = 1;
        if (k > MAX_K) k = MAX_K;
        Results r;
        double t0 = now_ms();
        search(ix, q, (size_t)k, &r);
        char *body = results_to_json(ix, q, &r, now_ms() - t0);
        results_free(&r);
        *status = 200;
        return body;
    }
    *status = 404;
    return json_error("not found; try /search?q=space+shuttle or /health");
}

static const char *reason(int status) {
    switch (status) {
        case 200: return "OK";
        case 400: return "Bad Request";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        default: return "Error";
    }
}

static void send_all(int fd, const char *buf, size_t len) {
    while (len > 0) {
        ssize_t n = send(fd, buf, len, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return;
        buf += n;
        len -= (size_t)n;
    }
}

static void respond(int fd, int status, const char *body) {
    char head[256];
    size_t blen = strlen(body);
    int n = snprintf(head, sizeof(head),
                     "HTTP/1.1 %d %s\r\n"
                     "Content-Type: application/json\r\n"
                     "Content-Length: %zu\r\n"
                     "Access-Control-Allow-Origin: *\r\n"
                     "Connection: close\r\n\r\n",
                     status, reason(status), blen);
    send_all(fd, head, (size_t)n);
    send_all(fd, body, blen);
}

static void handle_connection(const Index *ix, int fd) {
    struct timeval tv = {5, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    char req[MAX_REQUEST + 1];
    size_t got = 0;
    while (got < MAX_REQUEST) {
        ssize_t n = recv(fd, req + got, MAX_REQUEST - got, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        got += (size_t)n;
        req[got] = '\0';
        if (strstr(req, "\r\n\r\n") || strstr(req, "\n\n")) break;
    }
    req[got] = '\0';

    char method[8], target[MAX_REQUEST];
    if (sscanf(req, "%7s %8191s", method, target) != 2) {
        char *body = json_error("malformed request");
        respond(fd, 400, body);
        free(body);
        return;
    }
    if (strcmp(method, "GET") != 0) {
        char *body = json_error("only GET is supported");
        respond(fd, 405, body);
        free(body);
        return;
    }
    int status;
    char *body = handle_target(ix, target, &status);
    respond(fd, status, body);
    free(body);
}

typedef struct {
    const Index *ix;
    int listen_fd;
} Worker;

static void *worker_main(void *arg) {
    Worker *w = arg;
    for (;;) {
        int fd = accept(w->listen_fd, NULL, NULL);
        if (fd < 0) {
            if (errno == EINTR || errno == ECONNABORTED) continue;
            perror("accept");
            continue;
        }
        handle_connection(w->ix, fd);
        close(fd);
    }
    return NULL;
}

int serve(const Index *ix, int port, int threads) {
    signal(SIGPIPE, SIG_IGN); /* a client hanging up must not kill the server */

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) { perror("socket"); return 1; }
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((uint16_t)port);
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) { perror("bind"); close(fd); return 1; }
    if (listen(fd, 256) < 0) { perror("listen"); close(fd); return 1; }

    if (threads < 1) threads = 1;
    fprintf(stderr, "listening on http://0.0.0.0:%d with %d worker threads\n", port, threads);
    Worker w = {ix, fd};
    pthread_t *tids = xmalloc((size_t)threads * sizeof(pthread_t));
    for (int i = 0; i < threads; i++) pthread_create(&tids[i], NULL, worker_main, &w);
    for (int i = 0; i < threads; i++) pthread_join(tids[i], NULL);
    free(tids);
    close(fd);
    return 0;
}
