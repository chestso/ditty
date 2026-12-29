/* test_http_regress.c - one test per known HTTP stack defect.
 *
 *   test_http_regress            run all, report each, exit 1 if any fail
 *   test_http_regress NAME...    run the named tests only
 *
 * Every test runs in its own child process under an alarm, so a crash, a
 * sanitizer abort or a hang fails that test only. POSIX only; on Windows
 * the program exits 77 (skipped).
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include <ditty/http.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
int main(void) { return 77; }
#else

#include "http_internal.h" /* http_host_header_value */

#include <arpa/inet.h>
#include <fcntl.h>
#include <gc.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define CHECK(cond)                                                      \
    do {                                                                 \
        if (!(cond)) {                                                   \
            printf("    check failed: %s (line %d)\n", #cond, __LINE__); \
            return 1;                                                    \
        }                                                                \
    } while (0)

/* ---------------- loopback server ---------------- */

typedef void (*ServeFn)(int cfd, const void *arg);

static pid_t g_server;

/* Fork a server running `fn` for every connection; returns its port. */
static int serve(ServeFn fn, const void *arg)
{
    int l = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(l, (struct sockaddr *)&a, sizeof(a)) || listen(l, 8))
        _exit(2);
    socklen_t n = sizeof(a);
    getsockname(l, (struct sockaddr *)&a, &n);
    g_server = fork();
    if (g_server == 0) {
        signal(SIGPIPE, SIG_IGN);
        alarm(20);
        for (;;) {
            int c = accept(l, NULL, NULL);
            if (c < 0)
                _exit(0);
            fn(c, arg);
            close(c);
        }
    }
    close(l);
    return ntohs(a.sin_port);
}

static void send_all(int fd, const char *p, size_t n)
{
    while (n > 0) {
        ssize_t w = send(fd, p, n, 0);
        if (w <= 0)
            return;
        p += w;
        n -= (size_t)w;
    }
}

/* Read until the blank line; returns the bytes read, NUL-terminated. */
static size_t read_head(int fd, char *buf, size_t cap)
{
    size_t len = 0;
    while (len + 1 < cap) {
        ssize_t r = recv(fd, buf + len, cap - 1 - len, 0);
        if (r <= 0)
            break;
        len += (size_t)r;
        buf[len] = '\0';
        if (strstr(buf, "\r\n\r\n"))
            break;
    }
    buf[len] = '\0';
    return len;
}

static void reply_canned(int fd, const void *arg)
{
    char req[8192];
    if (read_head(fd, req, sizeof(req)))
        send_all(fd, arg, strlen(arg));
}

/* Answer 200 with the request head as the body. */
static void reply_echo(int fd, const void *arg)
{
    (void)arg;
    char req[8192], head[128];
    size_t n = read_head(fd, req, sizeof(req));
    int h = snprintf(head, sizeof(head),
                     "HTTP/1.1 200 OK\r\nContent-Length: %zu\r\n"
                     "Connection: close\r\n\r\n",
                     n);
    send_all(fd, head, (size_t)h);
    send_all(fd, req, n);
}

/* GET /start redirects to `arg`; anything else is echoed. */
static void reply_redirect(int fd, const void *arg)
{
    char req[8192], head[128];
    size_t n = read_head(fd, req, sizeof(req));
    if (strncmp(req, "GET /start ", 11) == 0) {
        send_all(fd, arg, strlen(arg));
        return;
    }
    int h = snprintf(head, sizeof(head),
                     "HTTP/1.1 200 OK\r\nContent-Length: %zu\r\n"
                     "Connection: close\r\n\r\n",
                     n);
    send_all(fd, head, (size_t)h);
    send_all(fd, req, n);
}

static void reply_never(int fd, const void *arg)
{
    (void)fd;
    (void)arg;
    sleep(20);
}

/* Answer at once, then never read the request body. */
static void reply_early(int fd, const void *arg)
{
    (void)arg;
    usleep(100000);
    const char *r = "HTTP/1.1 413 No\r\nContent-Length: 0\r\n\r\n";
    send_all(fd, r, strlen(r));
    sleep(20);
}

static void reply_to_anything(int fd, const void *arg)
{
    char b[64];
    if (recv(fd, b, sizeof(b), 0) > 0)
        send_all(fd, arg, strlen(arg));
}

/* Keep-alive server: answers request 1, receives request 2 and closes
 * without a reply. Writes one byte to *arg per request received. */
static void reply_replay(int fd, const void *arg)
{
    static int seen;
    char req[2048];
    while (recv(fd, req, sizeof(req), 0) > 0) {
        seen++;
        if (write(*(const int *)arg, "x", 1) != 1)
            return;
        if (seen == 2)
            return;
        const char *r = "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n";
        send_all(fd, r, strlen(r));
    }
}

/* ---------------- client helpers ---------------- */

static double now_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static char g_url[1024];

static const char *url_for(int port, const char *path)
{
    snprintf(g_url, sizeof(g_url), "http://127.0.0.1:%d%s", port, path);
    return g_url;
}

/* Start + run with the given options. The client is left alive. */
static HttpRequest *fetch(const HttpRequestOptions *o, HttpStatus *st)
{
    HttpClient *c = http_client_new(NULL);
    HttpRequest *r = http_request_start(c, o, NULL);
    *st = http_request_run(r);
    return r;
}

/* Drive with step/source/wait_ms for at most `seconds`; returns the
 * number of steps taken. */
static long drive(HttpRequest *r, double seconds, HttpStatus *st)
{
    double t0 = now_s();
    long steps = 0;
    while ((*st = http_request_step(r)) == HTTP_PENDING &&
           now_s() - t0 < seconds) {
        steps++;
        int ms = http_request_wait_ms(r);
        if (ms == 0)
            continue;
        if (ms < 0 || ms > 1000)
            ms = 1000;
        HttpSource s;
        struct pollfd p = { -1, 0, 0 };
        if (http_request_source(r, &s)) {
            p.fd = (int)s.handle;
            if (s.flags & HTTP_IO_READ)
                p.events |= POLLIN;
            if (s.flags & HTTP_IO_WRITE)
                p.events |= POLLOUT;
        }
        poll(&p, 1, ms);
    }
    return steps;
}

#define BIG_BODY (32u * 1024u * 1024u)

static int body_has(HttpRequest *r, const char *needle)
{
    const HttpBuf *b = http_request_body(r);
    return b && b->p && strstr(b->p, needle) != NULL;
}

/* ---------------- tests ---------------- */

/* A POST stalled on a silent peer must time out. */
static int test_send_timeout(void)
{
    int port = serve(reply_never, NULL);
    char *body = calloc(1, BIG_BODY);
    HttpRequestOptions o = { .method = "POST", .url = url_for(port, "/"), .body = body, .body_len = BIG_BODY, .timeout_ms = 1500 };
    HttpStatus st;
    double t0 = now_s();
    fetch(&o, &st);
    CHECK(st == HTTP_ERR_TIMEOUT);
    CHECK(now_s() - t0 < 6.0);
    return 0;
}

/* An early reply during a large send must not busy-loop. */
static int test_early_reply_spin(void)
{
    int port = serve(reply_early, NULL);
    char *body = calloc(1, BIG_BODY);
    HttpRequestOptions o = { .method = "POST", .url = url_for(port, "/"), .body = body, .body_len = BIG_BODY, .timeout_ms = 1000 };
    HttpClient *c = http_client_new(NULL);
    HttpRequest *r = http_request_start(c, &o, NULL);
    HttpStatus st;
    long steps = drive(r, 6.0, &st);
    printf("    status=%d steps=%ld\n", (int)st, steps);
    CHECK(st == HTTP_ERR_TIMEOUT);
    CHECK(steps < 2000);
    return 0;
}

static int test_high_fd(void)
{
    struct rlimit rl;
    if (getrlimit(RLIMIT_NOFILE, &rl) == 0 && rl.rlim_cur < 1200) {
        rl.rlim_cur = 1200;
        if (setrlimit(RLIMIT_NOFILE, &rl) != 0)
            return 0; /* cannot raise the limit: nothing to test */
    }
    int port = serve(reply_echo, NULL);
    int fd;
    while ((fd = open("/dev/null", O_RDONLY)) >= 0 && fd < 1100)
        ;
    HttpRequestOptions o = { .url = url_for(port, "/") };
    HttpStatus st;
    fetch(&o, &st);
    CHECK(st == HTTP_OK);
    return 0;
}

#define CHUNKED_HEAD                                    \
    "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n" \
    "Connection: close\r\n\r\n"

static int chunked_is_refused(const char *reply)
{
    int port = serve(reply_canned, reply);
    HttpRequestOptions o = { .url = url_for(port, "/"), .timeout_ms = 2000 };
    HttpStatus st;
    fetch(&o, &st);
    CHECK(st == HTTP_ERR_PROTOCOL);
    return 0;
}

static int test_chunk_overflow(void)
{
    return chunked_is_refused(CHUNKED_HEAD "200000000\r\nhello\r\n0\r\n\r\n");
}

static int test_chunk_huge(void)
{
    return chunked_is_refused(CHUNKED_HEAD "ffffffffffffffffff\r\n");
}

static int test_chunk_no_digits(void)
{
    return chunked_is_refused(CHUNKED_HEAD "\r\n\r\n");
}

static int test_url_injection(void)
{
    int port = serve(reply_echo, NULL);
    char url[256];
    snprintf(url, sizeof(url),
             "http://127.0.0.1:%d/a HTTP/1.1\r\nX-Injected: 1\r\nX: ", port);
    HttpRequestOptions o = { .url = url, .timeout_ms = 2000 };
    HttpStatus st;
    fetch(&o, &st);
    CHECK(st == HTTP_ERR_BAD_URL);

    HttpRequestHeader h = { "X-A", "1\r\nX-Injected: 1", 0 };
    HttpRequestOptions o2 = { .url = url_for(port, "/"), .headers = &h, .n_headers = 1, .timeout_ms = 2000 };
    fetch(&o2, &st);
    CHECK(st == HTTP_ERR_PROTOCOL);

    HttpRequestOptions o3 = { .method = "GET /x", .url = url_for(port, "/"), .timeout_ms = 2000 };
    fetch(&o3, &st);
    CHECK(st == HTTP_ERR_PROTOCOL);
    return 0;
}

static int test_post_not_replayed(void)
{
    static int pfd[2];
    if (pipe(pfd))
        return 1;
    int port = serve(reply_replay, &pfd[1]);
    HttpClientConfig cfg = { .keepalive = 1 };
    HttpClient *c = http_client_new(&cfg);
    HttpRequestOptions o = { .method = "POST", .url = url_for(port, "/c"), .body = "x", .body_len = 1, .timeout_ms = 2000 };
    HttpRequest *r = http_request_start(c, &o, NULL);
    CHECK(http_request_run(r) == HTTP_OK);
    http_request_free(r);
    r = http_request_start(c, &o, NULL);
    CHECK(http_request_run(r) == HTTP_ERR_CLOSED);
    usleep(200000);
    fcntl(pfd[0], F_SETFL, O_NONBLOCK);
    char ch;
    int received = 0;
    while (read(pfd[0], &ch, 1) == 1)
        received++;
    printf("    server received %d requests\n", received);
    CHECK(received == 2);
    return 0;
}

static int redirect_reaches(const char *reply, const char *path)
{
    int port = serve(reply_redirect, reply);
    HttpRequestOptions o = { .url = url_for(port, "/start"),
                             .max_redirects = 3,
                             .timeout_ms = 2000 };
    HttpStatus st;
    HttpRequest *r = fetch(&o, &st);
    CHECK(st == HTTP_OK);
    CHECK(http_request_http_status(r) == 200);
    char want[4096];
    snprintf(want, sizeof(want), "GET %s HTTP/1.1\r\n", path);
    CHECK(body_has(r, want));
    return 0;
}

static int test_long_location(void)
{
    static char path[700], reply[1024];
    memcpy(path, "/final?s=", 9);
    memset(path + 9, 'a', 600);
    memcpy(path + 609, "END", 4);
    snprintf(reply, sizeof(reply),
             "HTTP/1.1 302 Found\r\nLocation: %s\r\nContent-Length: 0\r\n"
             "Connection: close\r\n\r\n",
             path);
    return redirect_reaches(reply, path);
}

static int test_very_long_location(void)
{
    static char path[3100], reply[3400];
    path[0] = '/';
    memset(path + 1, 'b', 3000);
    snprintf(reply, sizeof(reply),
             "HTTP/1.1 302 Found\r\nLocation: %s\r\nContent-Length: 0\r\n"
             "Connection: close\r\n\r\n",
             path);
    return redirect_reaches(reply, path);
}

static int test_late_location(void)
{
    static char reply[2048];
    size_t n = (size_t)snprintf(reply, sizeof(reply), "HTTP/1.1 302 Found\r\n");
    for (int i = 0; i < 30; i++)
        n += (size_t)snprintf(reply + n, sizeof(reply) - n, "X-P%d: v\r\n", i);
    snprintf(reply + n, sizeof(reply) - n,
             "Location: /late\r\nContent-Length: 0\r\n"
             "Connection: close\r\n\r\n");
    return redirect_reaches(reply, "/late");
}

static int test_many_request_headers(void)
{
    int port = serve(reply_echo, NULL);
    static char names[12][16];
    HttpRequestHeader h[12];
    for (int i = 0; i < 12; i++) {
        snprintf(names[i], sizeof(names[i]), "X-H%d", i);
        h[i] = (HttpRequestHeader){ names[i], "v", 0 };
    }
    HttpRequestOptions o = { .url = url_for(port, "/"), .headers = h, .n_headers = 12, .timeout_ms = 2000 };
    HttpStatus st;
    HttpRequest *r = fetch(&o, &st);
    CHECK(st == HTTP_OK);
    CHECK(body_has(r, "X-H0: v\r\n"));
    CHECK(body_has(r, "X-H11: v\r\n"));
    return 0;
}

static int test_head(void)
{
    int port = serve(reply_canned, "HTTP/1.1 200 OK\r\nContent-Length: 100\r\n"
                                   "Connection: close\r\n\r\n");
    HttpRequestOptions o = { .method = "HEAD", .url = url_for(port, "/"), .timeout_ms = 2000 };
    HttpStatus st;
    HttpRequest *r = fetch(&o, &st);
    CHECK(st == HTTP_OK);
    CHECK(http_request_body(r)->len == 0);
    CHECK(http_request_head(r)->content_length == 100);
    return 0;
}

static int test_early_hints(void)
{
    int port = serve(reply_canned,
                     "HTTP/1.1 103 Early Hints\r\nLink: </a>\r\n\r\n"
                     "HTTP/1.1 200 OK\r\nContent-Length: 4\r\n"
                     "Connection: close\r\n\r\nreal");
    HttpRequestOptions o = { .url = url_for(port, "/"), .timeout_ms = 2000 };
    HttpStatus st;
    HttpRequest *r = fetch(&o, &st);
    CHECK(st == HTTP_OK);
    CHECK(http_request_http_status(r) == 200);
    CHECK(http_request_body(r)->len == 4);
    CHECK(http_request_header(r, "link") == NULL);
    return 0;
}

static int test_query_and_fragment(void)
{
    int port = serve(reply_echo, NULL);
    char url[128];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d?x=1", port);
    HttpRequestOptions o = { .url = url, .timeout_ms = 2000 };
    HttpStatus st;
    HttpRequest *r = fetch(&o, &st);
    CHECK(st == HTTP_OK);
    CHECK(body_has(r, "GET /?x=1 HTTP/1.1\r\n"));
    HttpRequestOptions o2 = { .url = url_for(port, "/a#frag"),
                              .timeout_ms = 2000 };
    r = fetch(&o2, &st);
    CHECK(st == HTTP_OK);
    CHECK(body_has(r, "GET /a HTTP/1.1\r\n"));
    return 0;
}

static int test_user_agent(void)
{
    int port = serve(reply_echo, NULL);
    HttpRequestOptions o = { .url = url_for(port, "/"), .timeout_ms = 2000 };
    HttpStatus st;
    HttpRequest *r = fetch(&o, &st);
    CHECK(st == HTTP_OK);
    CHECK(body_has(r, "\r\nUser-Agent: ditty/"));
    HttpRequestHeader h = { "User-Agent", "mine/1", 0 };
    o.headers = &h;
    o.n_headers = 1;
    r = fetch(&o, &st);
    CHECK(st == HTTP_OK);
    CHECK(body_has(r, "\r\nUser-Agent: mine/1\r\n"));
    CHECK(!body_has(r, "User-Agent: ditty/"));
    return 0;
}

static int test_ipv6_host_header(void)
{
    char out[300];
    CHECK(http_host_header_value("::1", 80, 0, out, sizeof(out)) == 0);
    CHECK(strcmp(out, "[::1]") == 0);
    CHECK(http_host_header_value("::1", 8080, 0, out, sizeof(out)) == 0);
    CHECK(strcmp(out, "[::1]:8080") == 0);
    CHECK(http_host_header_value("example.org", 443, 1, out, sizeof(out)) == 0);
    CHECK(strcmp(out, "example.org") == 0);
    return 0;
}

static int test_empty_body_terminated(void)
{
    int port = serve(reply_canned, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n"
                                   "Connection: close\r\n\r\n");
    HttpRequestOptions o = { .url = url_for(port, "/"), .timeout_ms = 2000 };
    HttpStatus st;
    HttpRequest *r = fetch(&o, &st);
    CHECK(st == HTTP_OK);
    const HttpBuf *b = http_request_body(r);
    CHECK(b->len == 0);
    CHECK(b->p == NULL || b->p[0] == '\0');
    return 0;
}

static size_t g_step_bytes;

static int count_body(void *ud, HttpRequest *req, const char *d, size_t n)
{
    (void)ud;
    (void)req;
    (void)d;
    g_step_bytes += n;
    return 0;
}

static void reply_big(int fd, const void *arg)
{
    (void)arg;
    char req[2048], chunk[16384];
    if (!read_head(fd, req, sizeof(req)))
        return;
    memset(chunk, 'z', sizeof(chunk));
    const char *h = "HTTP/1.1 200 OK\r\nContent-Length: 4194304\r\n"
                    "Connection: close\r\n\r\n";
    send_all(fd, h, strlen(h));
    for (int i = 0; i < 256; i++)
        send_all(fd, chunk, sizeof(chunk));
}

/* One step() must not drain an unbounded body. */
static int test_step_is_bounded(void)
{
    int port = serve(reply_big, NULL);
    HttpRequestOptions o = { .url = url_for(port, "/"), .stream = 1, .timeout_ms = 2000 };
    HttpCallbacks cb = { NULL, NULL, count_body, NULL };
    HttpClient *c = http_client_new(NULL);
    HttpRequest *r = http_request_start(c, &o, &cb);
    size_t total = 0, worst = 0;
    int steps = 0;
    HttpStatus st;
    double t0 = now_s();
    do {
        g_step_bytes = 0;
        st = http_request_step(r);
        total += g_step_bytes;
        if (g_step_bytes > worst)
            worst = g_step_bytes;
        /* once the request is out, let the peer fill the socket buffer */
        usleep(++steps == 5 ? 300000 : 200);
    } while (st == HTTP_PENDING && now_s() - t0 < 8.0);
    printf("    total=%zu worst step=%zu\n", total, worst);
    CHECK(st == HTTP_OK);
    CHECK(total == 4194304u);
    CHECK(worst <= 65536u);
    return 0;
}

static int g_collected;

static void on_finalize(void *obj, void *data)
{
    (void)obj;
    (void)data;
    g_collected = 1;
}

struct embedder
{
    HttpClient *client;
};

static __attribute__((noinline)) void make_client(struct embedder *e)
{
    e->client = http_client_new(NULL);
    GC_register_finalizer(e->client, on_finalize, NULL, NULL, NULL);
}

static __attribute__((noinline)) void scrub_stack(void)
{
    volatile char z[65536];
    memset((char *)z, 0, sizeof(z));
}

/* A client referenced only from malloc'd memory must survive a GC. */
static int test_client_not_collected(void)
{
    GC_INIT();
    struct embedder *e = calloc(1, sizeof(*e));
    make_client(e);
    scrub_stack();
    for (int i = 0; i < 5; i++) {
        GC_gcollect();
        GC_invoke_finalizers();
    }
    CHECK(!g_collected);
    return 0;
}

#ifdef DITTY_TLS_MBEDTLS
static int test_https_to_plaintext_message(void)
{
    int port = serve(reply_to_anything, "HTTP/1.1 400 Bad Request\r\n\r\n");
    char url[128];
    snprintf(url, sizeof(url), "https://127.0.0.1:%d/", port);
    HttpRequestOptions o = { .url = url, .timeout_ms = 2000 };
    HttpStatus st;
    HttpRequest *r = fetch(&o, &st);
    printf("    %s\n", http_request_error(r));
    CHECK(st == HTTP_ERR_TLS);
    CHECK(strstr(http_request_error(r), "expired") == NULL);
    return 0;
}
#endif

/* ---------------- runner ---------------- */

static const struct
{
    const char *name;
    int (*fn)(void);
} TESTS[] = {
#define T(n) { #n, test_##n }
    T(send_timeout),
    T(early_reply_spin),
    T(high_fd),
    T(chunk_overflow),
    T(chunk_huge),
    T(chunk_no_digits),
    T(url_injection),
    T(post_not_replayed),
    T(long_location),
    T(very_long_location),
    T(late_location),
    T(many_request_headers),
    T(head),
    T(early_hints),
    T(query_and_fragment),
    T(user_agent),
    T(ipv6_host_header),
    T(empty_body_terminated),
    T(step_is_bounded),
    T(client_not_collected),
#ifdef DITTY_TLS_MBEDTLS
    T(https_to_plaintext_message),
#endif
#undef T
};

static int run_one(int i)
{
    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0) {
        alarm(12);
        int rc = TESTS[i].fn();
        fflush(stdout);
        if (g_server > 0)
            kill(g_server, SIGKILL);
        _exit(rc);
    }
    int st = 0;
    waitpid(pid, &st, 0);
    int ok = WIFEXITED(st) && WEXITSTATUS(st) == 0;
    printf("%s: %s%s\n", ok ? "PASS" : "FAIL", TESTS[i].name,
           WIFSIGNALED(st) ? (WTERMSIG(st) == SIGALRM ? " (hung)" : " (crashed)")
                           : "");
    return ok;
}

int main(int argc, char **argv)
{
    signal(SIGPIPE, SIG_IGN);
    int n = (int)(sizeof(TESTS) / sizeof(TESTS[0]));
    int failed = 0, ran = 0;
    for (int i = 0; i < n; i++) {
        int wanted = argc < 2;
        for (int a = 1; a < argc; a++)
            if (strcmp(argv[a], TESTS[i].name) == 0)
                wanted = 1;
        if (!wanted)
            continue;
        ran++;
        failed += !run_one(i);
    }
    printf("%d run, %d failed\n", ran, failed);
    return failed || !ran;
}

#endif /* !_WIN32 */
