/* test_http_lisp.c - the `http` Lisp module: grants, option validation,
 * error mapping, loopback request/streaming behavior and read-json from a
 * string port. Loopback servers are POSIX-only, like test_http.c.
 */

#include "flare_testkit.h"

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "../include/lisp.h"

#include <gc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

static LispObject *eval_ok(Lisp *L, const char *code)
{
    LispObject *out = NULL;
    LispStatus st = lisp_try_eval_string(L, code, &out);
    if (st != LISP_OK) {
        fprintf(stderr, "  FAIL: eval failed: %s\n", lisp_error_report(out));
        abort();
    }
    return out;
}

static void define_int(Lisp *L, const char *name, long long value)
{
    env_define(lisp_env(L), LISP_SYM_VAL(lisp_intern(L, name)),
               lisp_make_integer(value), pkg_user);
}

static void define_string(Lisp *L, const char *name, const char *value)
{
    env_define(lisp_env(L), LISP_SYM_VAL(lisp_intern(L, name)),
               lisp_make_string(value), pkg_user);
}

static LispObject *nth(LispObject *list, int n)
{
    while (n-- > 0)
        list = lisp_cdr(list);
    return lisp_car(list);
}

/* ---------------------------------------------------------------- */
/* Offline tests                                                    */
/* ---------------------------------------------------------------- */

static void test_http_grant_and_validation(void)
{
    Lisp *plain = lisp_new();
    Lisp *granted = lisp_new();
    ASSERT_NOT_NULL(plain);
    ASSERT_NOT_NULL(granted);
    lisp_register_http(granted, 0);

    ASSERT_EQ(eval_ok(plain, "(bound? 'http:request)"), NIL);
    ASSERT_EQ(eval_ok(plain, "(bound? 'http:step)"), NIL);
    ASSERT_EQ(eval_ok(granted, "(bound? 'http:request)"), LISP_TRUE);
    ASSERT_EQ(eval_ok(granted, "(bound? 'http:step)"), LISP_TRUE);
    ASSERT_EQ(eval_ok(granted, "(bound? 'http:open)"), LISP_TRUE);
    ASSERT_EQ(eval_ok(granted, "(bound? 'http:response)"), LISP_TRUE);
    ASSERT_EQ(eval_ok(granted, "(bound? 'http:read)"), LISP_TRUE);
    ASSERT_EQ(eval_ok(granted, "(bound? 'http:close)"), LISP_TRUE);
    ASSERT_EQ(eval_ok(granted, "(bound? 'http:cancel)"), LISP_TRUE);
    ASSERT_EQ(eval_ok(granted, "(bound? 'request)"), NIL);
    ASSERT_EQ(eval_ok(granted, "(string? (documentation 'http:request))"),
              LISP_TRUE);
    ASSERT_EQ(eval_ok(granted, "(string? (documentation 'http:step))"),
              LISP_TRUE);

    static const char *const cases[] = {
        "(http:request)",
        "(http:request 42)",
        "(http:request \"http://x\" :bogus 1)",
        "(http:request \"http://x\" :timeout -1)",
        "(http:request \"http://x\" :timeout \"x\")",
        "(http:request \"http://x\" :timeout)",
        "(http:request \"http://x\" :max-redirects -1)",
        "(http:request \"http://x\" :max-body -1)",
        "(http:request \"http://x\" :body 42)",
        "(http:request \"http://x\" :headers 42)",
        "(http:request \"http://x\" :headers '((\"a\")))",
        "(http:request \"http://x\" :secret-headers '(42))",
        "(http:request \"http://x\" :output 42)",
        "(http:request \"http://x\" :output (open-input-string \"x\"))",
        "(http:open)",
        "(http:open 42)",
        "(http:open \"http://x\" :max-body 1)",
        "(http:open \"http://x\" :output (open-output-string))",
        "(http:open \"http://x\" :async #t)",
        "(http:step)",
        "(http:step 42)",
        "(http:step (http:open \"http://127.0.0.1:1/\"))",
        "(http:close 42)",
        "(http:cancel 42)",
        "(http:cancel)",
        "(http:read 42)",
        "(http:response 42)",
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); i++) {
        char code[512];
        snprintf(code, sizeof(code),
                 "(condition-case e %s (error 'caught))", cases[i]);
        LispObject *out = eval_ok(granted, code);
        ASSERT_EQ(out, lisp_intern(granted, "caught"));
    }

    /* Invalid URL: both entry points report a :url network-error. */
    LispObject *out = eval_ok(
        granted,
        "(list "
        " (condition-case e (http:request \"not-a-url\") "
        "   (network-error (error-data e))) "
        " (condition-case e (http:open \"not-a-url\") "
        "   (network-error (error-data e))))");
    ASSERT_EQ(nth(out, 0), lisp_make_keyword(granted, ":url"));
    ASSERT_EQ(nth(out, 1), lisp_make_keyword(granted, ":url"));

    /* :public-only refuses loopback before connecting. */
    out = eval_ok(granted,
                  "(condition-case e "
                  "  (http:request \"http://127.0.0.1:1/\" :public-only #t) "
                  "  (network-error (error-data e)))");
    ASSERT_EQ(out, lisp_make_keyword(granted, ":socket"));

    /* Closed stream: use after close signals :closed; close is idempotent. */
    out = eval_ok(
        granted,
        "(progn "
        "  (define s (http:open \"http://127.0.0.1:1/\")) "
        "  (http:close s) "
        "  (list "
        "   (condition-case e (http:read s) (network-error (error-data e))) "
        "   (condition-case e (http:response s) "
        "     (network-error (error-data e))) "
        "   (null? (http:close s))))");
    ASSERT_EQ(nth(out, 0), lisp_make_keyword(granted, ":closed"));
    ASSERT_EQ(nth(out, 1), lisp_make_keyword(granted, ":closed"));
    ASSERT_EQ(nth(out, 2), LISP_TRUE);

    /* read-json accepts an input string port and consumes it. */
    out = eval_ok(
        granted,
        "(progn "
        "  (define p (open-input-string "
        "    \"{\\\"name\\\": \\\"Alice\\\", \\\"age\\\": 30}\")) "
        "  (define o (read-json p)) "
        "  (list (hash-ref o \"name\") (hash-ref o \"age\") "
        "        (port-eof? p) "
        "        (read-json (open-input-string \"42\")) "
        "        (condition-case e (read-json (open-output-string)) "
        "          (type-error 'caught))))");
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 0)), "Alice");
    ASSERT_EQ(nth(out, 1), lisp_make_integer(30));
    ASSERT_EQ(nth(out, 2), LISP_TRUE);
    ASSERT_EQ(nth(out, 3), lisp_make_integer(42));
    ASSERT_EQ(nth(out, 4), lisp_intern(granted, "caught"));

    /* lisp_free() closes an open stream before destroying the client. */
    Lisp *leak = lisp_new();
    ASSERT_NOT_NULL(leak);
    lisp_register_http(leak, 0);
    LispObject *stream_obj =
        eval_ok(leak, "(http:open \"http://127.0.0.1:1/\")");
    ASSERT_EQ(LISP_TYPE(stream_obj), LISP_HANDLE);
    lisp_free(leak);

    lisp_free(plain);
    lisp_free(granted);
}

/* Async request handles: validation, close/cancel dual handle types, early
 * errors matching the blocking call, and lisp_free. */
static void test_http_request_async_validation(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_http(L, 0);
    lisp_register_net(L, 0);
    lisp_register_fs(L);

    /* :async returns a waitable request handle; close is idempotent and
       use-after-close signals :closed with the request wording. */
    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define h (http:request \"http://127.0.0.1:1/\" :async #t)) "
        "  (define is-handle (%handle? h)) "
        "  (define c1 (http:close h)) "
        "  (define c2 (http:close h)) "
        "  (define step-closed "
        "    (condition-case e (http:step h) "
        "      (network-error (list (error-data e) (error-message e))))) "
        "  (define cancel-closed "
        "    (condition-case e (http:cancel h) "
        "      (network-error (list (error-data e) (error-message e))))) "
        "  (list is-handle c1 c2 step-closed cancel-closed))");
    ASSERT_EQ(nth(out, 0), LISP_TRUE);
    ASSERT_EQ(nth(out, 1), NIL);
    ASSERT_EQ(nth(out, 2), NIL);
    ASSERT_EQ(nth(nth(out, 3), 0), lisp_make_keyword(L, ":closed"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(nth(out, 3), 1)),
                  "http:step: request is closed");
    ASSERT_EQ(nth(nth(out, 4), 0), lisp_make_keyword(L, ":closed"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(nth(out, 4), 1)),
                  "http:cancel: request is closed");

    /* Cancel leaves an open terminal tombstone: net:wait reports ready, step
       signals :cancelled with the blocking detail, repeated steps/cancels
       keep the latched outcome. */
    out = eval_ok(
        L,
        "(progn "
        "  (define h (http:request \"http://127.0.0.1:1/\" :async #t)) "
        "  (define c1 (http:cancel h)) "
        "  (define c2 (http:cancel h)) "
        "  (define open (%handle-open? h)) "
        "  (define ready (length (net:wait (list h) 0))) "
        "  (define s1 (condition-case e (http:step h) "
        "               (network-error (list (error-data e) (error-message e))))) "
        "  (define s2 (condition-case e (http:step h) "
        "               (network-error (list (error-data e) (error-message e))))) "
        "  (http:close h) "
        "  (list c1 c2 open ready s1 s2))");
    ASSERT_EQ(nth(out, 0), NIL);
    ASSERT_EQ(nth(out, 1), NIL);
    ASSERT_EQ(nth(out, 2), LISP_TRUE);
    ASSERT_EQ(LISP_INT_VAL(nth(out, 3)), 1);
    for (int i = 4; i <= 5; i++) {
        LispObject *s = nth(out, i);
        ASSERT_EQ(nth(s, 0), lisp_make_keyword(L, ":cancelled"));
        ASSERT_STR_EQ(LISP_STR_VAL(nth(s, 1)), "cancelled");
    }

    /* Handle-kind type errors and http:open rejecting :async. */
    out = eval_ok(
        L,
        "(progn "
        "  (define st (http:open \"http://127.0.0.1:1/\")) "
        "  (define m1 (condition-case e (http:step 42) (type-error (error-message e)))) "
        "  (define m2 (condition-case e (http:step st) (type-error (error-message e)))) "
        "  (define m3 (condition-case e (http:step) (program-error (error-message e)))) "
        "  (define m4 (condition-case e (http:close 42) (type-error (error-message e)))) "
        "  (define m5 (condition-case e (http:cancel 42) (type-error (error-message e)))) "
        "  (define m6 (condition-case e (http:read 42) (type-error (error-message e)))) "
        "  (define m7 (condition-case e (http:response 42) (type-error (error-message e)))) "
        "  (define m8 (condition-case e (http:open \"http://127.0.0.1:1/\" :async #t) "
        "               (program-error (error-message e)))) "
        "  (http:close st) "
        "  (list m1 m2 m3 m4 m5 m6 m7 m8))");
    static const char *const msgs[] = {
        "http:step: requires an http request handle",
        "http:step: requires an http request handle",
        "http:step requires 1 argument",
        "http:close: requires an http stream or request handle",
        "http:cancel: requires an http stream or request handle",
        "http:read: requires an http stream",
        "http:response: requires an http stream",
        "http:open: unknown keyword argument",
    };
    for (int i = 0; i < 8; i++)
        ASSERT_STR_EQ(LISP_STR_VAL(nth(out, i)), msgs[i]);

    /* Early validation/start errors are the blocking call's exact error
       objects (type, message, error-data), raised at the async call. */
    const char *tmp = "http_lisp_closed_out.tmp";
    FILE *tmpf = fopen(tmp, "wb");
    ASSERT_NOT_NULL(tmpf);
    fputs("x", tmpf);
    fclose(tmpf);
    define_string(L, "closed-path", tmp);
    out = eval_ok(
        L,
        "(progn "
        "  (define f (fs:open closed-path \"w\")) "
        "  (close f) "
        "  (define (pair b a) "
        "    (let ((eb (condition-case e (b) "
        "                (error (list (error-type e) (error-message e) "
        "                             (error-data e))))) "
        "          (ea (condition-case e (a) "
        "                (error (list (error-type e) (error-message e) "
        "                             (error-data e)))))) "
        "      (list (equal? eb ea) eb ea))) "
        "  (define p1 (pair "
        "    (lambda () (http:request \"not-a-url\")) "
        "    (lambda () (http:request \"not-a-url\" :async #t)))) "
        "  (define p2 (pair "
        "    (lambda () (http:request \"http://127.0.0.1:1/\" :method \"BAD METHOD\")) "
        "    (lambda () (http:request \"http://127.0.0.1:1/\" :method \"BAD METHOD\" "
        "                            :async #t)))) "
        "  (define p3 (pair "
        "    (lambda () (http:request \"http://127.0.0.1:1/\" :method \"POST\" "
        "                            :max-redirects 1)) "
        "    (lambda () (http:request \"http://127.0.0.1:1/\" :method \"POST\" "
        "                            :max-redirects 1 :async #t)))) "
        "  (define p4 (pair "
        "    (lambda () (http:request \"http://127.0.0.1:1/\" :output 42)) "
        "    (lambda () (http:request \"http://127.0.0.1:1/\" :output 42 "
        "                            :async #t)))) "
        "  (define p5 (pair "
        "    (lambda () (http:request \"http://127.0.0.1:1/\" :output f)) "
        "    (lambda () (http:request \"http://127.0.0.1:1/\" :output f "
        "                            :async #t)))) "
        "  (define p6 (pair "
        "    (lambda () (http:request \"http://127.0.0.1:1/\" :max-body 0)) "
        "    (lambda () (http:request \"http://127.0.0.1:1/\" :max-body 0 "
        "                            :async #t)))) "
        "  (list p1 p2 p3 p4 p5 p6))");
    for (int i = 0; i < 6; i++) {
        LispObject *p = nth(out, i);
        ASSERT_EQ(nth(p, 0), LISP_TRUE);
        ASSERT_EQ(LISP_TYPE(nth(p, 1)), LISP_CONS);
    }
    ASSERT_EQ(nth(nth(nth(out, 0), 1), 0), lisp_intern(L, "network-error"));
    ASSERT_EQ(nth(nth(nth(out, 0), 1), 2), lisp_make_keyword(L, ":url"));
    ASSERT_EQ(nth(nth(nth(out, 1), 1), 0), lisp_intern(L, "network-error"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(nth(nth(out, 1), 1), 1)), "invalid method");
    ASSERT_STR_EQ(LISP_STR_VAL(nth(nth(nth(out, 2), 1), 1)),
                  "redirects require GET or HEAD without a body");
    ASSERT_EQ(nth(nth(nth(out, 3), 1), 0), lisp_intern(L, "type-error"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(nth(nth(out, 3), 1), 1)),
                  "http:request: :output must be an open output stream");
    ASSERT_EQ(nth(nth(nth(out, 4), 1), 0), lisp_intern(L, "stream-error"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(nth(nth(out, 4), 1), 1)),
                  "http: :output stream is closed");
    ASSERT_EQ(nth(nth(nth(out, 5), 1), 0), lisp_intern(L, "program-error"));
    remove(tmp);

    /* lisp_free() closes an open request handle before destroying the
       client (an unreferenced async handle; no server needed). */
    Lisp *leak = lisp_new();
    ASSERT_NOT_NULL(leak);
    lisp_register_http(leak, 0);
    LispObject *req_obj =
        eval_ok(leak, "(http:request \"http://127.0.0.1:1/\" :async #t)");
    ASSERT_EQ(LISP_TYPE(req_obj), LISP_HANDLE);
    lisp_free(leak);

    lisp_free(L);
}

#ifndef _WIN32

/* ---------------------------------------------------------------- */
/* Loopback server harness                                          */
/* ---------------------------------------------------------------- */

typedef struct Handler
{
    const char *expect_method;
    const char *expect_path;
    const char *expect_header;
    const char *expect_header2;
    const char *forbid_header;
    const char *forbid_header2;
    const unsigned char *expect_body;
    size_t expect_body_len;
    int check_body;
    const unsigned char *reply;
    size_t reply_len;
    size_t split_at; /* 0 = send in one piece */
    int split_pause_ms;
    int stall_before_reply_ms;    /* hold the connection open before replying */
    int hold_open_ms;             /* keep the connection open after replying */
    int wait_eof;                 /* read until the client closes (no reply) */
    int expect_content_length_ge; /* 0 = don't check; else minimum body */
} Handler;

typedef struct LoopServer
{
    pid_t pid;
    int port;
} LoopServer;

static int listen_loopback(int *port_out)
{
    int lfd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_TRUE(lfd >= 0);
    int one = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = 0;
    ASSERT_EQ(bind(lfd, (struct sockaddr *)&a, sizeof(a)), 0);
    ASSERT_EQ(listen(lfd, 8), 0);
    socklen_t alen = sizeof(a);
    ASSERT_EQ(getsockname(lfd, (struct sockaddr *)&a, &alen), 0);
    *port_out = ntohs(a.sin_port);
    return lfd;
}

static void send_all_raw(int fd, const unsigned char *p, size_t n)
{
    while (n > 0) {
        ssize_t w = send(fd, p, n, 0);
        if (w <= 0)
            return;
        p += w;
        n -= (size_t)w;
    }
}

static long find_content_length(const char *head)
{
    const char *p = head;
    while ((p = strchr(p, '\n')) != NULL) {
        p++;
        if (strncasecmp(p, "Content-Length:", 15) == 0) {
            p += 15;
            while (*p == ' ' || *p == '\t')
                p++;
            char *end = NULL;
            long v = strtol(p, &end, 10);
            if (end == p || v < 0)
                return -1;
            return v;
        }
    }
    return -1;
}

static int serve_conn(int cfd, const Handler *h)
{
    char buf[65536];
    size_t len = 0;
    size_t head_len = 0;
    while (len < sizeof(buf)) {
        ssize_t r = recv(cfd, buf + len, sizeof(buf) - len, 0);
        if (r <= 0)
            break;
        len += (size_t)r;
        for (size_t i = 0; i + 3 < len; i++) {
            if (buf[i] == '\r' && buf[i + 1] == '\n' &&
                buf[i + 2] == '\r' && buf[i + 3] == '\n') {
                head_len = i + 4;
                break;
            }
        }
        if (head_len > 0)
            break;
    }
    if (head_len == 0 || head_len >= 8192)
        return 2;

    char head[8192];
    memcpy(head, buf, head_len);
    head[head_len] = '\0';

    unsigned char body[65536];
    size_t body_len = len - head_len;
    if (body_len > sizeof(body))
        return 3;
    if (body_len > 0)
        memcpy(body, buf + head_len, body_len);

    char method[32] = "";
    char path[512] = "";
    if (sscanf(head, "%31s %511s", method, path) != 2)
        return 4;
    if (h->expect_method && strcmp(method, h->expect_method) != 0)
        return 5;
    if (h->expect_path && strcmp(path, h->expect_path) != 0)
        return 6;
    if (h->expect_header && !strstr(head, h->expect_header))
        return 7;
    if (h->expect_header2 && !strstr(head, h->expect_header2))
        return 8;
    if (h->forbid_header && strstr(head, h->forbid_header))
        return 9;
    if (h->forbid_header2 && strstr(head, h->forbid_header2))
        return 10;

    long cl = find_content_length(head);
    if (cl < 0)
        cl = 0;
    while (body_len < (size_t)cl && body_len < sizeof(body)) {
        ssize_t r = recv(cfd, body + body_len, sizeof(body) - body_len, 0);
        if (r <= 0)
            break;
        body_len += (size_t)r;
    }
    if (h->expect_content_length_ge > 0 &&
        cl < h->expect_content_length_ge)
        return 15;
    if (h->check_body) {
        if ((size_t)cl != h->expect_body_len)
            return 11;
        if (body_len < h->expect_body_len)
            return 12;
        if (h->expect_body_len > 0 &&
            memcmp(body, h->expect_body, h->expect_body_len) != 0)
            return 13;
    }
    if (h->wait_eof) {
        char tmp[256];
        while (recv(cfd, tmp, sizeof(tmp), 0) > 0) {
        }
        return 0;
    }

    if (h->stall_before_reply_ms > 0)
        usleep((useconds_t)h->stall_before_reply_ms * 1000);

    if (h->split_at > 0 && h->split_at < h->reply_len) {
        send_all_raw(cfd, h->reply, h->split_at);
        if (h->split_pause_ms > 0)
            usleep((useconds_t)h->split_pause_ms * 1000);
        send_all_raw(cfd, h->reply + h->split_at,
                     h->reply_len - h->split_at);
    } else {
        send_all_raw(cfd, h->reply, h->reply_len);
    }
    if (h->hold_open_ms > 0)
        usleep((useconds_t)h->hold_open_ms * 1000);
    return 0;
}

/* Fork a server that serves N connections sequentially on LFD, then exits
 * (closing LFD in the parent). */
static LoopServer spawn_server_fd(int lfd, int port, const Handler *h, int n)
{
    pid_t pid = fork();
    ASSERT_TRUE(pid >= 0);
    if (pid == 0) {
        signal(SIGPIPE, SIG_IGN);
        alarm(15);
        int rc = 0;
        for (int i = 0; i < n; i++) {
            int cfd = accept(lfd, NULL, NULL);
            if (cfd < 0) {
                rc = 14;
                break;
            }
            rc = serve_conn(cfd, h);
            close(cfd);
            if (rc != 0)
                break;
        }
        close(lfd);
        _exit(rc);
    }
    close(lfd);
    LoopServer s = { pid, port };
    return s;
}

static LoopServer server_start_n(const Handler *h, int n)
{
    int port = 0;
    int lfd = listen_loopback(&port);
    return spawn_server_fd(lfd, port, h, n);
}

static LoopServer server_start(const Handler *h)
{
    return server_start_n(h, 1);
}

static void server_expect_ok(LoopServer s)
{
    int st = 0;
    waitpid(s.pid, &st, 0);
    if (!(WIFEXITED(st) && WEXITSTATUS(st) == 0)) {
        fprintf(stderr,
                "  FAIL: server pid %d exited=%d status=%d signaled=%d "
                "sig=%d\n",
                (int)s.pid, WIFEXITED(st),
                WIFEXITED(st) ? WEXITSTATUS(st) : -1, WIFSIGNALED(st),
                WIFSIGNALED(st) ? WTERMSIG(st) : 0);
        abort();
    }
}

static void server_stop(LoopServer s)
{
    kill(s.pid, SIGTERM);
    int st = 0;
    waitpid(s.pid, &st, 0);
}

static size_t make_reply(unsigned char *out, size_t cap, const char *status,
                         const char *headers, const unsigned char *body,
                         size_t body_len)
{
    int n = snprintf((char *)out, cap,
                     "%s\r\n%scontent-length: %zu\r\n"
                     "connection: close\r\n\r\n",
                     status, headers ? headers : "", body_len);
    ASSERT_TRUE(n > 0 && (size_t)n + body_len <= cap);
    if (body_len > 0)
        memcpy(out + n, body, body_len);
    return (size_t)n + body_len;
}

static void assert_clean(Lisp *L)
{
    ASSERT_NULL(L->machine);
    ASSERT_NULL(L->call_stack);
    ASSERT_EQ(L->call_stack_depth, 0);
    ASSERT_NULL(L->eval_frame);
    ASSERT_NULL(L->macro_expansion);
}

static __attribute__((noinline)) void scrub_stack(void)
{
    volatile char z[65536];
    memset((char *)z, 0, sizeof(z));
}

static void load_async_lib(Lisp *L)
{
    const char *dirs[] = { DITTY_TEST_SRCDIR "/lisp" };
    lisp_set_load_path(L, dirs, 1);
    eval_ok(L, "(progn (require 'async) (use-package 'async))");
}

/* Lisp helpers shared by the direct-handle parity tests: request-async-ok?
 * drives an :async request handle with net:wait + http:step (no fibers),
 * outcome normalizes a result or error into comparable data, and parity
 * compares the blocking call with the direct-handle path on the same
 * server/URL. */
static void define_async_helpers(Lisp *L)
{
    eval_ok(
        L,
        "(progn "
        "  (define (request-async-ok? args) "
        "    (let ((h (apply http:request (append args (list :async #t))))) "
        "      (unwind-protect "
        "        (let loop () "
        "          (let ((r (http:step h))) "
        "            (if (eq? r :pending) "
        "              (progn (net:wait (list h) 1000) (loop)) "
        "              r))) "
        "        (http:close h)))) "
        "  (define (outcome thunk) "
        "    (condition-case e "
        "      (let ((r (thunk))) "
        "        (list 'ok "
        "              (alist-get 'status r) "
        "              (alist-get 'headers r) "
        "              (alist-get 'url r) "
        "              (alist-get 'body r))) "
        "      (error (list 'error (error-type e) (error-message e) "
        "                   (error-data e))))) "
        "  (define (parity args) "
        "    (let ((blocking (outcome (lambda () (apply http:request args)))) "
        "          (asynced (outcome (lambda () (request-async-ok? args))))) "
        "      (list blocking asynced (equal? blocking asynced)))))");
}

static LispObject *parity_call(Lisp *L, const char *args_expr, const char *what)
{
    char code[4096];
    snprintf(code, sizeof(code), "(parity %s)", args_expr);
    LispObject *out = eval_ok(L, code);
    if (nth(out, 2) != LISP_TRUE) {
        fprintf(stderr,
                "  FAIL: parity mismatch for %s:\n    blocking: %s\n"
                "    async:    %s\n",
                what, lisp_print(nth(out, 0)), lisp_print(nth(out, 1)));
        abort();
    }
    return nth(out, 0);
}

/* ---------------------------------------------------------------- */
/* Loopback tests                                                   */
/* ---------------------------------------------------------------- */

static void test_http_request_loopback_text(void)
{
    const unsigned char resp_body[] = "hello";
    unsigned char reply[512];
    size_t rlen = make_reply(reply, sizeof(reply), "HTTP/1.1 200 OK",
                             "Content-Type: text/plain\r\nX-Reply: ok\r\n",
                             resp_body, sizeof(resp_body) - 1);
    const unsigned char req_body[] = "abc";
    Handler h;
    memset(&h, 0, sizeof(h));
    h.expect_method = "POST";
    h.expect_path = "/api?x=1";
    h.expect_header = "X-Test: yes";
    h.expect_body = req_body;
    h.expect_body_len = sizeof(req_body) - 1;
    h.check_body = 1;
    h.reply = reply;
    h.reply_len = rlen;
    LoopServer srv = server_start(&h);

    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_http(L, 0);
    char url[128];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/api?x=1", srv.port);
    define_string(L, "url", url);

    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define r (http:request url :method \"POST\" "
        "    :headers '((\"X-Test\" . \"yes\")) :body \"abc\")) "
        "  (list (alist-get 'status r) "
        "        (alist-get \"x-reply\" (alist-get 'headers r)) "
        "        (alist-get \"content-type\" (alist-get 'headers r)) "
        "        (alist-get 'url r) "
        "        (alist-get 'body r)))");
    ASSERT_EQ(nth(out, 0), lisp_make_integer(200));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 1)), "ok");
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 2)), "text/plain");
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 3)), url);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 4)), "hello");
    server_expect_ok(srv);
    lisp_free(L);
}

static void test_http_request_binary_and_output(void)
{
    /* Binary body both ways: the request body bytevector reaches the
     * server verbatim and :binary returns the response bytes exactly. */
    const unsigned char req_body[] = { 0, 1, 2, 255, 10, 13 };
    const unsigned char resp_body[] = { 255, 0, 13, 10, 65 };
    unsigned char reply[512];
    size_t rlen = make_reply(
        reply, sizeof(reply), "HTTP/1.1 200 OK",
        "content-type: application/octet-stream\r\n", resp_body,
        sizeof(resp_body));
    Handler h;
    memset(&h, 0, sizeof(h));
    h.expect_method = "POST";
    h.expect_path = "/bin";
    h.expect_body = req_body;
    h.expect_body_len = sizeof(req_body);
    h.check_body = 1;
    h.reply = reply;
    h.reply_len = rlen;
    LoopServer srv = server_start(&h);

    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_http(L, 0);
    lisp_register_fs(L);
    char url[128];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/bin", srv.port);
    define_string(L, "url", url);

    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define r (http:request url :method \"POST\" "
        "    :body #u8(0 1 2 255 10 13) :binary #t)) "
        "  (list (alist-get 'status r) "
        "        (bytevector? (alist-get 'body r)) "
        "        (equal? #u8(255 0 13 10 65) (alist-get 'body r))))");
    ASSERT_EQ(nth(out, 0), lisp_make_integer(200));
    ASSERT_EQ(nth(out, 1), LISP_TRUE);
    ASSERT_EQ(nth(out, 2), LISP_TRUE);
    server_expect_ok(srv);

    /* :output writes the body to an open stream and returns no body. */
    const unsigned char out_body[] = "outbody";
    rlen = make_reply(reply, sizeof(reply), "HTTP/1.1 200 OK", "",
                      out_body, sizeof(out_body) - 1);
    memset(&h, 0, sizeof(h));
    h.expect_method = "GET";
    h.expect_path = "/out";
    h.reply = reply;
    h.reply_len = rlen;
    srv = server_start(&h);
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/out", srv.port);
    define_string(L, "url", url);
    out = eval_ok(
        L,
        "(progn "
        "  (define p (open-output-string)) "
        "  (define r (http:request url :output p)) "
        "  (list (get-output-string p) (alist-get 'body r)))");
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 0)), "outbody");
    ASSERT_EQ(nth(out, 1), NIL);
    server_expect_ok(srv);

    /* :output also accepts an open file stream. */
    const char *out_path = "http_lisp_output.tmp";
    remove(out_path);
    const unsigned char file_body[] = "filebody";
    rlen = make_reply(reply, sizeof(reply), "HTTP/1.1 200 OK", "",
                      file_body, sizeof(file_body) - 1);
    memset(&h, 0, sizeof(h));
    h.expect_method = "GET";
    h.expect_path = "/fileout";
    h.reply = reply;
    h.reply_len = rlen;
    srv = server_start(&h);
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/fileout", srv.port);
    define_string(L, "url", url);
    define_string(L, "out-path", out_path);
    out = eval_ok(
        L,
        "(progn "
        "  (define f (fs:open out-path \"w\")) "
        "  (define r (http:request url :output f)) "
        "  (close f) "
        "  (alist-get 'body r))");
    ASSERT_EQ(out, NIL);
    server_expect_ok(srv);
    FILE *f = fopen(out_path, "rb");
    ASSERT_NOT_NULL(f);
    char got[32] = "";
    size_t n = fread(got, 1, sizeof(got) - 1, f);
    fclose(f);
    ASSERT_EQ((int)n, 8);
    ASSERT_STR_EQ(got, "filebody");
    remove(out_path);
    lisp_free(L);
}

static void test_http_request_status_and_body_limit(void)
{
    const unsigned char resp_body[] = "missing";
    unsigned char reply[512];
    size_t rlen = make_reply(reply, sizeof(reply), "HTTP/1.1 404 Not Found",
                             "", resp_body, sizeof(resp_body) - 1);
    Handler h;
    memset(&h, 0, sizeof(h));
    h.reply = reply;
    h.reply_len = rlen;
    LoopServer srv = server_start(&h);

    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_http(L, 0);
    char url[128];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/missing", srv.port);
    define_string(L, "url", url);
    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define r (http:request url)) "
        "  (list (alist-get 'status r) (alist-get 'body r)))");
    ASSERT_EQ(nth(out, 0), lisp_make_integer(404));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 1)), "missing");
    server_expect_ok(srv);

    /* A body over :max-body signals network-error :body-limit. */
    const unsigned char long_body[] = "0123456789";
    rlen = make_reply(reply, sizeof(reply), "HTTP/1.1 200 OK", "",
                      long_body, sizeof(long_body) - 1);
    memset(&h, 0, sizeof(h));
    h.reply = reply;
    h.reply_len = rlen;
    srv = server_start(&h);
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/big", srv.port);
    define_string(L, "url", url);
    out = eval_ok(
        L,
        "(condition-case e (http:request url :max-body 4) "
        "  (network-error (error-data e)))");
    ASSERT_EQ(out, lisp_make_keyword(L, ":body-limit"));
    server_expect_ok(srv);
    lisp_free(L);
}

static void test_http_stream_split_utf8(void)
{
    /* First 4096 body bytes = 4095 'a' + the first byte of a 3-byte UTF-8
     * character; the server pauses, then sends the last two bytes. The
     * stream must return the 4095 'a' first and then the whole character. */
    unsigned char body[4098];
    memset(body, 'a', 4095);
    body[4095] = 0xE6;
    body[4096] = 0x97;
    body[4097] = 0xA5;

    char head[256];
    int hlen = snprintf(head, sizeof(head),
                        "HTTP/1.1 200 OK\r\ncontent-length: %zu\r\n"
                        "connection: close\r\n\r\n",
                        sizeof(body));
    unsigned char reply[8192];
    memcpy(reply, head, (size_t)hlen);
    memcpy(reply + hlen, body, sizeof(body));
    size_t rlen = (size_t)hlen + sizeof(body);

    Handler h;
    memset(&h, 0, sizeof(h));
    h.expect_method = "GET";
    h.expect_path = "/split";
    h.reply = reply;
    h.reply_len = rlen;
    h.split_at = (size_t)hlen + 4096;
    h.split_pause_ms = 300;
    LoopServer srv = server_start(&h);

    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_http(L, 0);
    char url[128];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/split", srv.port);
    define_string(L, "url", url);

    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define s (http:open url)) "
        "  (define resp (http:response s)) "
        "  (define c1 (http:read s)) "
        "  (define c2 (http:read s)) "
        "  (define c3 (http:read s)) "
        "  (http:close s) "
        "  (list (alist-get 'status resp) "
        "        (string=? c1 (make-string 4095 #\\a)) "
        "        (string=? c2 \"\\u65e5\") "
        "        c3))");
    ASSERT_EQ(nth(out, 0), lisp_make_integer(200));
    ASSERT_EQ(nth(out, 1), LISP_TRUE);
    ASSERT_EQ(nth(out, 2), LISP_TRUE);
    ASSERT_EQ(nth(out, 3), NIL);
    server_expect_ok(srv);
    lisp_free(L);
}

static void test_http_stream_early_close(void)
{
    /* Content-Length says 10, the server sends 3 bytes and closes. */
    char head[256];
    int hlen = snprintf(head, sizeof(head),
                        "HTTP/1.1 200 OK\r\ncontent-length: 10\r\n"
                        "connection: close\r\n\r\n");
    unsigned char reply[512];
    memcpy(reply, head, (size_t)hlen);
    reply[hlen + 0] = 0x00;
    reply[hlen + 1] = 0xFF;
    reply[hlen + 2] = 0x41;
    size_t rlen = (size_t)hlen + 3;

    Handler h;
    memset(&h, 0, sizeof(h));
    h.expect_path = "/early";
    h.reply = reply;
    h.reply_len = rlen;
    LoopServer srv = server_start(&h);

    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_http(L, 0);
    char url[128];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/early", srv.port);
    define_string(L, "url", url);

    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define s (http:open url :binary #t)) "
        "  (define resp (http:response s)) "
        "  (define c1 (http:read s)) "
        "  (define kind "
        "    (condition-case e (http:read s) "
        "      (network-error (error-data e)))) "
        "  (http:close s) "
        "  (list (alist-get 'status resp) "
        "        (equal? c1 #u8(0 255 65)) kind))");
    ASSERT_EQ(nth(out, 0), lisp_make_integer(200));
    ASSERT_EQ(nth(out, 1), LISP_TRUE);
    ASSERT_EQ(nth(out, 2), lisp_make_keyword(L, ":closed"));
    server_expect_ok(srv);

    /* The collected request reports the early close as an error. */
    srv = server_start(&h);
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/early", srv.port);
    define_string(L, "url", url);
    out = eval_ok(
        L,
        "(condition-case e (http:request url) "
        "  (network-error (error-data e)))");
    ASSERT_EQ(out, lisp_make_keyword(L, ":closed"));
    server_expect_ok(srv);
    lisp_free(L);
}

static void test_http_redirect_and_secret_headers(void)
{
    /* Origin server: sees the secret headers, redirects cross-origin.
     * Final server: sees the public header, never the secrets. */
    const unsigned char final_body[] = "final";
    unsigned char reply2[512];
    size_t rlen2 = make_reply(reply2, sizeof(reply2), "HTTP/1.1 200 OK",
                              "", final_body, sizeof(final_body) - 1);
    Handler h2;
    memset(&h2, 0, sizeof(h2));
    h2.expect_method = "GET";
    h2.expect_path = "/final";
    h2.expect_header = "X-Public: yes";
    h2.forbid_header = "Authorization:";
    h2.forbid_header2 = "X-Secret:";
    h2.reply = reply2;
    h2.reply_len = rlen2;
    LoopServer srv2 = server_start(&h2);

    char url2[128];
    snprintf(url2, sizeof(url2), "http://127.0.0.1:%d/final", srv2.port);
    char reply1[512];
    char location[192];
    snprintf(location, sizeof(location),
             "HTTP/1.1 302 Found\r\nlocation: %s\r\n"
             "content-length: 0\r\nconnection: close\r\n\r\n",
             url2);
    memcpy(reply1, location, strlen(location));
    Handler h1;
    memset(&h1, 0, sizeof(h1));
    h1.expect_method = "GET";
    h1.expect_path = "/start";
    h1.expect_header = "Authorization: Bearer tok";
    h1.expect_header2 = "X-Secret: hide";
    h1.reply = (unsigned char *)reply1;
    h1.reply_len = strlen(reply1);
    LoopServer srv1 = server_start(&h1);

    char url1[128];
    snprintf(url1, sizeof(url1), "http://127.0.0.1:%d/start", srv1.port);

    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_http(L, 0);
    define_string(L, "url1", url1);
    define_string(L, "url2", url2);

    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define r (http:request url1 "
        "    :headers '((\"Authorization\" . \"Bearer tok\") "
        "               (\"X-Secret\" . \"hide\") "
        "               (\"X-Public\" . \"yes\")) "
        "    :secret-headers '(\"X-Secret\"))) "
        "  (list (alist-get 'status r) "
        "        (alist-get 'url r) "
        "        (alist-get 'body r)))");
    ASSERT_EQ(nth(out, 0), lisp_make_integer(200));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 1)), url2);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 2)), "final");
    server_expect_ok(srv1);
    server_expect_ok(srv2);
    lisp_free(L);
}

/* http streams are pollable handles: net:wait and terminal-wait accept
 * them, and readiness covers buffered body data and the request socket. */
static void test_http_stream_net_wait(void)
{
    const unsigned char body[] = "streamed";
    unsigned char reply[512];
    size_t rlen = make_reply(reply, sizeof(reply), "HTTP/1.1 200 OK",
                             "content-type: text/plain\r\n", body,
                             sizeof(body) - 1);
    Handler h;
    memset(&h, 0, sizeof(h));
    h.expect_method = "GET";
    h.expect_path = "/wait";
    h.reply = reply;
    h.reply_len = rlen;
    LoopServer srv = server_start(&h);

    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_http(L, 0);
    lisp_register_net(L, 0);
    char url[128];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/wait", srv.port);
    define_string(L, "url", url);

    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define s (http:open url)) "
        "  (define ws (net:wait (list s) 3000)) "
        "  (define ws-ok (and (= (length ws) 1) (eq? (car ws) s))) "
        "  (define r (http:response s)) "
        "  (define body (http:read s)) "
        "  (define eof (http:read s)) "
        "  (http:close s) "
        "  (list ws-ok (alist-get 'status r) body eof))");
    ASSERT_EQ(nth(out, 0), LISP_TRUE);
    ASSERT_EQ(LISP_INT_VAL(nth(out, 1)), 200);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 2)), "streamed");
    ASSERT_EQ(nth(out, 3), NIL);

    server_expect_ok(srv);
    lisp_free(L);
}

/* Streaming calls accept :timeout 0 to advance without waiting: a peer that
 * stalls before sending its response head must not hold the cooperative
 * loop, so a healthy stream still completes while the stalled one is
 * parked. */
static void test_http_stream_nonblocking_step(void)
{
    const unsigned char body[] = "fast";
    unsigned char slow_reply[512];
    size_t slow_len = make_reply(slow_reply, sizeof(slow_reply),
                                 "HTTP/1.1 200 OK", "", body,
                                 sizeof(body) - 1);
    unsigned char fast_reply[512];
    size_t fast_len = make_reply(fast_reply, sizeof(fast_reply),
                                 "HTTP/1.1 200 OK", "", body,
                                 sizeof(body) - 1);

    Handler h_slow;
    memset(&h_slow, 0, sizeof(h_slow));
    h_slow.expect_path = "/slow";
    h_slow.reply = slow_reply;
    h_slow.reply_len = slow_len;
    h_slow.stall_before_reply_ms = 5000;
    LoopServer slow = server_start(&h_slow);

    Handler h_fast;
    memset(&h_fast, 0, sizeof(h_fast));
    h_fast.expect_path = "/fast";
    h_fast.reply = fast_reply;
    h_fast.reply_len = fast_len;
    LoopServer fast = server_start(&h_fast);

    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_http(L, 0);
    lisp_register_net(L, 0);
    char slow_url[128];
    char fast_url[128];
    snprintf(slow_url, sizeof(slow_url), "http://127.0.0.1:%d/slow",
             slow.port);
    snprintf(fast_url, sizeof(fast_url), "http://127.0.0.1:%d/fast",
             fast.port);
    define_string(L, "slow-url", slow_url);
    define_string(L, "fast-url", fast_url);

    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define slow (http:open slow-url)) "
        "  (define fast (http:open fast-url)) "
        "  (define t0 (current-time-ms)) "
        "  (define slow-r (http:response slow :timeout 0)) "
        "  (define slow-ms (- (current-time-ms) t0)) "
        "  (define t1 (current-time-ms)) "
        "  (define fast-r 'timeout) "
        "  (define tries 0) "
        "  (let loop () "
        "    (when (and (eq? fast-r 'timeout) (< tries 200)) "
        "      (set! tries (+ tries 1)) "
        "      (net:wait (list slow fast) 20) "
        "      (set! fast-r (http:response fast :timeout 0)) "
        "      (loop))) "
        "  (define fast-ms (- (current-time-ms) t1)) "
        "  (http:close slow) "
        "  (http:close fast) "
        "  (list (eq? slow-r 'timeout) (< slow-ms 400) "
        "        (< fast-ms 800) "
        "        (if (eq? fast-r 'timeout) 'no (alist-get 'status fast-r))))");
    ASSERT_EQ(nth(out, 0), LISP_TRUE);
    ASSERT_EQ(nth(out, 1), LISP_TRUE);
    ASSERT_EQ(nth(out, 2), LISP_TRUE);
    ASSERT_EQ(LISP_INT_VAL(nth(out, 3)), 200);

    server_stop(slow);
    server_expect_ok(fast);
    lisp_free(L);
}

/* http:cancel: cancels an in-flight stream without closing it. A waiter
 * parked on it in net:wait wakes (the stream reports ready), operations
 * report :cancelled, bytes already received are still delivered, and a
 * finished stream's outcome is never overwritten. */
static void test_http_stream_cancel(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_http(L, 0);
    lisp_register_net(L, 0);
    char url[128];

    /* Cancel before the response head arrives. */
    const char *stalled =
        "HTTP/1.1 200 OK\r\ncontent-length: 5\r\nconnection: close\r\n\r\nhello";
    Handler h;
    memset(&h, 0, sizeof(h));
    h.reply = (const unsigned char *)stalled;
    h.reply_len = strlen(stalled);
    h.stall_before_reply_ms = 5000;
    LoopServer srv = server_start(&h);
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/stalled", srv.port);
    define_string(L, "url", url);

    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define s (http:open url)) "
        "  (define first (http:response s :timeout 0)) "
        "  (define c (http:cancel s)) "
        "  (define again (http:cancel s)) "
        "  (define rsp "
        "    (condition-case e (http:response s) "
        "      (network-error (error-data e)))) "
        "  (define rd "
        "    (condition-case e (http:read s) "
        "      (network-error (error-data e)))) "
        "  (define woke (length (net:wait (list s) 0))) "
        "  (define closed (http:close s)) "
        "  (list (eq? first 'timeout) c again rsp rd woke closed))");
    ASSERT_EQ(nth(out, 0), LISP_TRUE);
    ASSERT_EQ(nth(out, 1), NIL);
    ASSERT_EQ(nth(out, 2), NIL);
    ASSERT_EQ(nth(out, 3), lisp_make_keyword(L, ":cancelled"));
    ASSERT_EQ(nth(out, 4), lisp_make_keyword(L, ":cancelled"));
    ASSERT_EQ(LISP_INT_VAL(nth(out, 5)), 1);
    ASSERT_EQ(nth(out, 6), NIL);
    server_stop(srv);

    /* Cancel after the head, with body bytes already buffered: the bytes
     * come first, then :cancelled; the head is never returned again. */
    const char *partial =
        "HTTP/1.1 200 OK\r\ncontent-length: 11\r\nconnection: close\r\n\r\nhello";
    memset(&h, 0, sizeof(h));
    h.reply = (const unsigned char *)partial;
    h.reply_len = strlen(partial);
    h.hold_open_ms = 5000;
    srv = server_start(&h);
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/partial", srv.port);
    define_string(L, "url", url);

    out = eval_ok(
        L,
        "(progn "
        "  (define s (http:open url :binary #t)) "
        "  (define r (http:response s :timeout 1000)) "
        "  (define c (http:cancel s)) "
        "  (define b1 (http:read s :timeout 0)) "
        "  (define b2 "
        "    (condition-case e (http:read s :timeout 0) "
        "      (network-error (error-data e)))) "
        "  (define rsp "
        "    (condition-case e (http:response s) "
        "      (network-error (error-data e)))) "
        "  (http:close s) "
        "  (list (alist-get 'status r) c b1 b2 rsp))");
    ASSERT_EQ(LISP_INT_VAL(nth(out, 0)), 200);
    ASSERT_EQ(nth(out, 1), NIL);
    LispObject *b1 = nth(out, 2);
    ASSERT_EQ(LISP_TYPE(b1), LISP_BYTEVECTOR);
    ASSERT_EQ(LISP_BYTEVECTOR_LEN(b1), 5);
    ASSERT_MEM_EQ(LISP_BYTEVECTOR_DATA(b1), "hello", 5);
    ASSERT_EQ(nth(out, 3), lisp_make_keyword(L, ":cancelled"));
    ASSERT_EQ(nth(out, 4), lisp_make_keyword(L, ":cancelled"));
    server_stop(srv);

    /* A finished stream is not overwritten by a cancel. */
    unsigned char reply[256];
    const unsigned char body[] = "hello";
    size_t rlen = make_reply(reply, sizeof(reply), "HTTP/1.1 200 OK", "",
                             body, sizeof(body) - 1);
    memset(&h, 0, sizeof(h));
    h.reply = reply;
    h.reply_len = rlen;
    srv = server_start(&h);
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/done", srv.port);
    define_string(L, "url", url);

    out = eval_ok(
        L,
        "(progn "
        "  (define s (http:open url :binary #t)) "
        "  (http:response s) "
        "  (http:read s :timeout 1000) "
        "  (define eof (http:read s :timeout 1000)) "
        "  (define c (http:cancel s)) "
        "  (define after (http:read s :timeout 0)) "
        "  (http:close s) "
        "  (list eof c after))");
    ASSERT_EQ(nth(out, 0), NIL);
    ASSERT_EQ(nth(out, 1), NIL);
    ASSERT_EQ(nth(out, 2), NIL);
    server_expect_ok(srv);

    lisp_free(L);
}

/* :max-body semantics: a positive integer caps at that many bytes, nil
 * removes the cap, omission keeps the 4 MiB default, 0 is refused. */
static void test_http_max_body_semantics(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_http(L, 0);
    char url[128];
    LispObject *out = NULL;

    /* 0 is not a cap: the C layer reads body_max 0 as "default", so the
     * Lisp layer refuses it rather than silently uncapping. */
    ASSERT_EQ(lisp_try_eval_string(
                  L, "(http:request \"http://x\" :max-body 0)", &out),
              LISP_SIGNALED);
    ASSERT_EQ(LISP_ERROR_TYPE(out), sym_program_error);

    /* nil removes the cap: a 5 MiB body (over the 4 MiB default) collects. */
    const size_t big_len = 5u * 1024u * 1024u;
    unsigned char *big_reply = malloc(big_len + 256);
    ASSERT_NOT_NULL(big_reply);
    int head_n = snprintf((char *)big_reply, 256,
                          "HTTP/1.1 200 OK\r\ncontent-length: %zu\r\n"
                          "connection: close\r\n\r\n",
                          big_len);
    ASSERT_TRUE(head_n > 0);
    memset(big_reply + head_n, 'x', big_len);
    Handler h;
    memset(&h, 0, sizeof(h));
    h.reply = big_reply;
    h.reply_len = (size_t)head_n + big_len;
    LoopServer srv = server_start(&h);
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/big", srv.port);
    define_string(L, "url", url);
    out = eval_ok(
        L,
        "(progn (define r (http:request url :max-body nil :binary #t)) "
        "       (bytevector-length (alist-get 'body r)))");
    ASSERT_EQ(LISP_INT_VAL(out), (long long)big_len);
    server_expect_ok(srv);
    free(big_reply);

    lisp_free(L);
}

/* The direct :async handle path (http:request :async #t + http:step) shares
 * the blocking call's options, engine, sink, result and error mapping:
 * compare blocking http:request with the handle path on the same server URL
 * for the result/error matrix. */
static void test_http_request_async_parity_matrix(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_http(L, 0);
    lisp_register_net(L, 0);
    lisp_register_fs(L);
    define_async_helpers(L);

    unsigned char reply[1024];
    Handler h;
    char url[128];
    LispObject *o;

    /* 200 text. */
    const unsigned char hello[] = "hello";
    size_t rlen = make_reply(reply, sizeof(reply), "HTTP/1.1 200 OK",
                             "content-type: text/plain\r\nx-reply: ok\r\n",
                             hello, sizeof(hello) - 1);
    memset(&h, 0, sizeof(h));
    h.expect_method = "GET";
    h.expect_path = "/text";
    h.reply = reply;
    h.reply_len = rlen;
    LoopServer srv = server_start_n(&h, 2);
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/text", srv.port);
    define_string(L, "url", url);
    o = parity_call(L, "(list url)", "200 text");
    ASSERT_EQ(nth(o, 0), lisp_intern(L, "ok"));
    ASSERT_EQ(LISP_INT_VAL(nth(o, 1)), 200);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(o, 4)), "hello");
    server_expect_ok(srv);

    /* 200 binary. */
    const unsigned char bin[] = { 255, 0, 13, 10, 65 };
    rlen = make_reply(reply, sizeof(reply), "HTTP/1.1 200 OK",
                      "content-type: application/octet-stream\r\n", bin,
                      sizeof(bin));
    memset(&h, 0, sizeof(h));
    h.reply = reply;
    h.reply_len = rlen;
    srv = server_start_n(&h, 2);
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/bin", srv.port);
    define_string(L, "url", url);
    o = parity_call(L, "(list url :binary #t)", "200 binary");
    ASSERT_EQ(nth(o, 0), lisp_intern(L, "ok"));
    ASSERT_EQ(LISP_INT_VAL(nth(o, 1)), 200);
    ASSERT_EQ(LISP_TYPE(nth(o, 4)), LISP_BYTEVECTOR);
    ASSERT_EQ(LISP_BYTEVECTOR_LEN(nth(o, 4)), sizeof(bin));
    ASSERT_MEM_EQ(LISP_BYTEVECTOR_DATA(nth(o, 4)), bin, sizeof(bin));
    server_expect_ok(srv);

    /* 404 and 500 are ordinary results. */
    const unsigned char missing[] = "missing";
    rlen = make_reply(reply, sizeof(reply), "HTTP/1.1 404 Not Found", "",
                      missing, sizeof(missing) - 1);
    memset(&h, 0, sizeof(h));
    h.reply = reply;
    h.reply_len = rlen;
    srv = server_start_n(&h, 2);
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/missing", srv.port);
    define_string(L, "url", url);
    o = parity_call(L, "(list url)", "404");
    ASSERT_EQ(nth(o, 0), lisp_intern(L, "ok"));
    ASSERT_EQ(LISP_INT_VAL(nth(o, 1)), 404);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(o, 4)), "missing");
    server_expect_ok(srv);

    const unsigned char oops[] = "oops";
    rlen = make_reply(reply, sizeof(reply),
                      "HTTP/1.1 500 Internal Server Error", "", oops,
                      sizeof(oops) - 1);
    memset(&h, 0, sizeof(h));
    h.reply = reply;
    h.reply_len = rlen;
    srv = server_start_n(&h, 2);
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/boom", srv.port);
    define_string(L, "url", url);
    o = parity_call(L, "(list url)", "500");
    ASSERT_EQ(nth(o, 0), lisp_intern(L, "ok"));
    ASSERT_EQ(LISP_INT_VAL(nth(o, 1)), 500);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(o, 4)), "oops");
    server_expect_ok(srv);

    /* POST with a string body and a bytevector body. */
    const unsigned char post_body[] = "abc";
    rlen = make_reply(reply, sizeof(reply), "HTTP/1.1 200 OK", "", hello,
                      sizeof(hello) - 1);
    memset(&h, 0, sizeof(h));
    h.expect_method = "POST";
    h.expect_path = "/post";
    h.expect_body = post_body;
    h.expect_body_len = sizeof(post_body) - 1;
    h.check_body = 1;
    h.reply = reply;
    h.reply_len = rlen;
    srv = server_start_n(&h, 2);
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/post", srv.port);
    define_string(L, "url", url);
    o = parity_call(L, "(list url :method \"POST\" :body \"abc\")",
                    "POST string body");
    ASSERT_EQ(nth(o, 0), lisp_intern(L, "ok"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(o, 4)), "hello");
    server_expect_ok(srv);

    const unsigned char post_bin[] = { 0, 1, 2, 255, 10, 13 };
    memset(&h, 0, sizeof(h));
    h.expect_method = "POST";
    h.expect_body = post_bin;
    h.expect_body_len = sizeof(post_bin);
    h.check_body = 1;
    h.reply = reply;
    h.reply_len = rlen;
    srv = server_start_n(&h, 2);
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/postbin", srv.port);
    define_string(L, "url", url);
    o = parity_call(
        L, "(list url :method \"POST\" :body #u8(0 1 2 255 10 13))",
        "POST bytevector body");
    ASSERT_EQ(nth(o, 0), lisp_intern(L, "ok"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(o, 4)), "hello");
    server_expect_ok(srv);

    /* Split UTF-8 across response chunks (inside the é). */
    const unsigned char utf8_body[] = "h\xC3\xA9llo";
    char shead[256];
    int shlen = snprintf(shead, sizeof(shead),
                         "HTTP/1.1 200 OK\r\ncontent-length: %zu\r\n"
                         "connection: close\r\n\r\n",
                         sizeof(utf8_body) - 1);
    ASSERT_TRUE(shlen > 0);
    unsigned char sreply[512];
    memcpy(sreply, shead, (size_t)shlen);
    memcpy(sreply + shlen, utf8_body, sizeof(utf8_body) - 1);
    memset(&h, 0, sizeof(h));
    h.expect_path = "/utf8";
    h.reply = sreply;
    h.reply_len = (size_t)shlen + sizeof(utf8_body) - 1;
    h.split_at = (size_t)shlen + 2;
    h.split_pause_ms = 30;
    srv = server_start_n(&h, 2);
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/utf8", srv.port);
    define_string(L, "url", url);
    o = parity_call(L, "(list url)", "split UTF-8");
    ASSERT_EQ(nth(o, 0), lisp_intern(L, "ok"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(o, 4)), "h\xC3\xA9llo");
    server_expect_ok(srv);

    /* Redirect chain across three origins, final URL reported. */
    int p1 = 0, p2 = 0, p3 = 0;
    int l1 = listen_loopback(&p1);
    int l2 = listen_loopback(&p2);
    int l3 = listen_loopback(&p3);
    char u1[128], u2[128], u3[128];
    snprintf(u1, sizeof(u1), "http://127.0.0.1:%d/r1", p1);
    snprintf(u2, sizeof(u2), "http://127.0.0.1:%d/r2", p2);
    snprintf(u3, sizeof(u3), "http://127.0.0.1:%d/r3", p3);
    char rr1[512], rr2[512];
    snprintf(rr1, sizeof(rr1),
             "HTTP/1.1 302 Found\r\nlocation: %s\r\n"
             "content-length: 0\r\nconnection: close\r\n\r\n",
             u2);
    snprintf(rr2, sizeof(rr2),
             "HTTP/1.1 302 Found\r\nlocation: %s\r\n"
             "content-length: 0\r\nconnection: close\r\n\r\n",
             u3);
    const unsigned char final_body[] = "final";
    unsigned char rr3[512];
    size_t rr3len = make_reply(rr3, sizeof(rr3), "HTTP/1.1 200 OK", "",
                               final_body, sizeof(final_body) - 1);
    Handler h1, h2, h3;
    memset(&h1, 0, sizeof(h1));
    h1.expect_path = "/r1";
    h1.reply = (unsigned char *)rr1;
    h1.reply_len = strlen(rr1);
    memset(&h2, 0, sizeof(h2));
    h2.expect_path = "/r2";
    h2.reply = (unsigned char *)rr2;
    h2.reply_len = strlen(rr2);
    memset(&h3, 0, sizeof(h3));
    h3.expect_path = "/r3";
    h3.reply = rr3;
    h3.reply_len = rr3len;
    LoopServer s1 = spawn_server_fd(l1, p1, &h1, 2);
    LoopServer s2 = spawn_server_fd(l2, p2, &h2, 2);
    LoopServer s3 = spawn_server_fd(l3, p3, &h3, 2);
    define_string(L, "url", u1);
    o = parity_call(L, "(list url)", "redirect chain");
    ASSERT_EQ(nth(o, 0), lisp_intern(L, "ok"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(o, 3)), u3);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(o, 4)), "final");
    server_expect_ok(s1);
    server_expect_ok(s2);
    server_expect_ok(s3);

    /* Cross-origin redirect drops :secret-headers (and Authorization). */
    int q1 = 0, q2 = 0;
    int m1 = listen_loopback(&q1);
    int m2 = listen_loopback(&q2);
    char v1[128], v2[128];
    snprintf(v1, sizeof(v1), "http://127.0.0.1:%d/start", q1);
    snprintf(v2, sizeof(v2), "http://127.0.0.1:%d/final", q2);
    char ro_reply[512];
    snprintf(ro_reply, sizeof(ro_reply),
             "HTTP/1.1 302 Found\r\nlocation: %s\r\n"
             "content-length: 0\r\nconnection: close\r\n\r\n",
             v2);
    unsigned char fin_reply[512];
    size_t fin_len = make_reply(fin_reply, sizeof(fin_reply),
                                "HTTP/1.1 200 OK", "", final_body,
                                sizeof(final_body) - 1);
    Handler ho, hf;
    memset(&ho, 0, sizeof(ho));
    ho.expect_method = "GET";
    ho.expect_path = "/start";
    ho.expect_header = "Authorization: Bearer tok";
    ho.expect_header2 = "X-Secret: hide";
    ho.reply = (unsigned char *)ro_reply;
    ho.reply_len = strlen(ro_reply);
    memset(&hf, 0, sizeof(hf));
    hf.expect_method = "GET";
    hf.expect_path = "/final";
    hf.expect_header = "X-Public: yes";
    hf.forbid_header = "Authorization:";
    hf.forbid_header2 = "X-Secret:";
    hf.reply = fin_reply;
    hf.reply_len = fin_len;
    LoopServer so = spawn_server_fd(m1, q1, &ho, 2);
    LoopServer sf = spawn_server_fd(m2, q2, &hf, 2);
    define_string(L, "url", v1);
    o = parity_call(
        L,
        "(list url :headers '((\"Authorization\" . \"Bearer tok\") "
        "(\"X-Secret\" . \"hide\") (\"X-Public\" . \"yes\")) "
        ":secret-headers '(\"X-Secret\"))",
        "cross-origin secret headers");
    ASSERT_EQ(nth(o, 0), lisp_intern(L, "ok"));
    ASSERT_EQ(LISP_INT_VAL(nth(o, 1)), 200);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(o, 3)), v2);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(o, 4)), "final");
    server_expect_ok(so);
    server_expect_ok(sf);

    /* :max-redirects limit error (two servers redirect to each other). */
    int ra_p = 0, rb_p = 0;
    int ra_l = listen_loopback(&ra_p);
    int rb_l = listen_loopback(&rb_p);
    char ra_u[128], rb_u[128];
    snprintf(ra_u, sizeof(ra_u), "http://127.0.0.1:%d/a", ra_p);
    snprintf(rb_u, sizeof(rb_u), "http://127.0.0.1:%d/b", rb_p);
    char ra_r[512], rb_r[512];
    snprintf(ra_r, sizeof(ra_r),
             "HTTP/1.1 302 Found\r\nlocation: %s\r\n"
             "content-length: 0\r\nconnection: close\r\n\r\n",
             rb_u);
    snprintf(rb_r, sizeof(rb_r),
             "HTTP/1.1 302 Found\r\nlocation: %s\r\n"
             "content-length: 0\r\nconnection: close\r\n\r\n",
             ra_u);
    Handler hra, hrb;
    memset(&hra, 0, sizeof(hra));
    hra.reply = (unsigned char *)ra_r;
    hra.reply_len = strlen(ra_r);
    memset(&hrb, 0, sizeof(hrb));
    hrb.reply = (unsigned char *)rb_r;
    hrb.reply_len = strlen(rb_r);
    LoopServer sra = spawn_server_fd(ra_l, ra_p, &hra, 2);
    LoopServer srb = spawn_server_fd(rb_l, rb_p, &hrb, 2);
    define_string(L, "url", ra_u);
    o = parity_call(L, "(list url :max-redirects 1)",
                    "max-redirects limit");
    ASSERT_EQ(nth(o, 0), lisp_intern(L, "error"));
    ASSERT_EQ(nth(o, 1), lisp_intern(L, "network-error"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(o, 2)), "too many redirects (limit 1)");
    ASSERT_EQ(nth(o, 3), lisp_make_keyword(L, ":redirect"));
    server_expect_ok(sra);
    server_expect_ok(srb);

    /* :max-body cap error. */
    const unsigned char long_body[] = "0123456789";
    rlen = make_reply(reply, sizeof(reply), "HTTP/1.1 200 OK", "",
                      long_body, sizeof(long_body) - 1);
    memset(&h, 0, sizeof(h));
    h.reply = reply;
    h.reply_len = rlen;
    srv = server_start_n(&h, 2);
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/big", srv.port);
    define_string(L, "url", url);
    o = parity_call(L, "(list url :max-body 4)", "max-body limit");
    ASSERT_EQ(nth(o, 0), lisp_intern(L, "error"));
    ASSERT_EQ(nth(o, 1), lisp_intern(L, "network-error"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(o, 2)), "response body exceeds the cap");
    ASSERT_EQ(nth(o, 3), lisp_make_keyword(L, ":body-limit"));
    server_expect_ok(srv);

    /* :output to an output string port. */
    const unsigned char out_body[] = "outbody";
    rlen = make_reply(reply, sizeof(reply), "HTTP/1.1 200 OK", "",
                      out_body, sizeof(out_body) - 1);
    memset(&h, 0, sizeof(h));
    h.expect_path = "/out";
    h.reply = reply;
    h.reply_len = rlen;
    srv = server_start_n(&h, 2);
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/out", srv.port);
    define_string(L, "url", url);
    o = eval_ok(
        L,
        "(progn "
        "  (define p1 (open-output-string)) "
        "  (define p2 (open-output-string)) "
        "  (define b (http:request url :output p1)) "
        "  (define a (request-async-ok? (list url :output p2))) "
        "  (list (equal? (alist-get 'status b) (alist-get 'status a)) "
        "        (null? (alist-get 'body b)) "
        "        (null? (alist-get 'body a)) "
        "        (equal? (get-output-string p1) \"outbody\") "
        "        (equal? (get-output-string p2) \"outbody\")))");
    for (int i = 0; i < 5; i++)
        ASSERT_EQ(nth(o, i), LISP_TRUE);
    server_expect_ok(srv);

    /* :output to a file stream. */
    const char *out1_path = "http_lisp_async_out1.tmp";
    const char *out2_path = "http_lisp_async_out2.tmp";
    remove(out1_path);
    remove(out2_path);
    const unsigned char file_body[] = "filebody";
    rlen = make_reply(reply, sizeof(reply), "HTTP/1.1 200 OK", "",
                      file_body, sizeof(file_body) - 1);
    memset(&h, 0, sizeof(h));
    h.expect_path = "/fileout";
    h.reply = reply;
    h.reply_len = rlen;
    srv = server_start_n(&h, 2);
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/fileout", srv.port);
    define_string(L, "url", url);
    define_string(L, "out1", out1_path);
    define_string(L, "out2", out2_path);
    o = eval_ok(
        L,
        "(progn "
        "  (define b (let ((f (fs:open out1 \"w\"))) "
        "             (unwind-protect (http:request url :output f) "
        "               (close f)))) "
        "  (define a (let ((f (fs:open out2 \"w\"))) "
        "             (unwind-protect "
        "               (request-async-ok? (list url :output f)) "
        "               (close f)))) "
        "  (list (equal? (alist-get 'status b) (alist-get 'status a)) "
        "        (null? (alist-get 'body b)) "
        "        (null? (alist-get 'body a)) "
        "        (equal? (utf8->string-lossy (fs:read-file out1)) \"filebody\") "
        "        (equal? (fs:read-file out1) (fs:read-file out2))))");
    for (int i = 0; i < 5; i++)
        ASSERT_EQ(nth(o, i), LISP_TRUE);
    server_expect_ok(srv);
    remove(out1_path);
    remove(out2_path);

    /* :output write failure (read-only file stream) matches the blocking
       stream-error. */
    const char *ro_path = "http_lisp_ro_out.tmp";
    FILE *rof = fopen(ro_path, "wb");
    ASSERT_NOT_NULL(rof);
    fputs("seed", rof);
    fclose(rof);
    define_string(L, "ro-path", ro_path);
    const unsigned char ro_body[] = "body";
    rlen = make_reply(reply, sizeof(reply), "HTTP/1.1 200 OK", "",
                      ro_body, sizeof(ro_body) - 1);
    memset(&h, 0, sizeof(h));
    h.expect_path = "/roout";
    h.reply = reply;
    h.reply_len = rlen;
    srv = server_start_n(&h, 2);
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/roout", srv.port);
    define_string(L, "url", url);
    o = eval_ok(
        L,
        "(progn "
        "  (define f1 (fs:open ro-path \"r\")) "
        "  (define f2 (fs:open ro-path \"r\")) "
        "  (define rb (outcome (lambda () (http:request url :output f1)))) "
        "  (define ra (outcome (lambda () (request-async-ok? "
        "     (list url :output f2))))) "
        "  (close f1) "
        "  (close f2) "
        "  (list (equal? rb ra) rb ra))");
    ASSERT_EQ(nth(o, 0), LISP_TRUE);
    LispObject *rb = nth(o, 1);
    ASSERT_EQ(nth(rb, 0), lisp_intern(L, "error"));
    ASSERT_EQ(nth(rb, 1), lisp_intern(L, "stream-error"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(rb, 2)),
                  "http:request: output stream write failed");
    server_expect_ok(srv);
    remove(ro_path);

    /* Invalid URL and :max-body 0 refused (validation, no I/O). */
    o = parity_call(L, "(list \"not-a-url\")", "invalid URL");
    ASSERT_EQ(nth(o, 0), lisp_intern(L, "error"));
    ASSERT_EQ(nth(o, 1), lisp_intern(L, "network-error"));
    ASSERT_EQ(nth(o, 3), lisp_make_keyword(L, ":url"));
    o = parity_call(L, "(list \"http://127.0.0.1:1/\" :max-body 0)",
                    "max-body 0 refused");
    ASSERT_EQ(nth(o, 0), lisp_intern(L, "error"));
    ASSERT_EQ(nth(o, 1), lisp_intern(L, "program-error"));

    /* Inactivity :timeout error. */
    memset(&h, 0, sizeof(h));
    h.expect_path = "/timeout";
    h.reply = reply;
    h.reply_len = rlen;
    h.stall_before_reply_ms = 200;
    srv = server_start_n(&h, 2);
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/timeout", srv.port);
    define_string(L, "url", url);
    o = parity_call(L, "(list url :timeout 50)", "inactivity timeout");
    ASSERT_EQ(nth(o, 0), lisp_intern(L, "error"));
    ASSERT_EQ(nth(o, 1), lisp_intern(L, "network-error"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(o, 2)), "request timed out after 50 ms");
    ASSERT_EQ(nth(o, 3), lisp_make_keyword(L, ":timeout"));
    server_expect_ok(srv);

    /* :timeout 0 disables the inactivity budget; the stalled reply still
       completes. */
    const unsigned char ok_body[] = "ok";
    rlen = make_reply(reply, sizeof(reply), "HTTP/1.1 200 OK", "", ok_body,
                      sizeof(ok_body) - 1);
    memset(&h, 0, sizeof(h));
    h.expect_path = "/timeout0";
    h.reply = reply;
    h.reply_len = rlen;
    h.stall_before_reply_ms = 120;
    srv = server_start_n(&h, 2);
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/timeout0", srv.port);
    define_string(L, "url", url);
    o = parity_call(L, "(list url :timeout 0)", "timeout 0 disabled budget");
    ASSERT_EQ(nth(o, 0), lisp_intern(L, "ok"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(o, 4)), "ok");
    server_expect_ok(srv);

    ASSERT_NULL(L->open_handles);
    assert_clean(L);
    lisp_free(L);
}

/* Direct request-handle loop without fibers: cooperative stepping with
 * net:wait, poll-table contract, and pending progress while another request
 * stalls. */
static void test_http_request_async_direct_loop(void)
{
    static const unsigned char fast_body[] = "fast";
    static const unsigned char slow_body[] = "slow";
    unsigned char fast_reply[512];
    unsigned char slow_reply[512];
    size_t fast_len = make_reply(fast_reply, sizeof(fast_reply),
                                 "HTTP/1.1 200 OK", "", fast_body,
                                 sizeof(fast_body) - 1);
    size_t slow_len = make_reply(slow_reply, sizeof(slow_reply),
                                 "HTTP/1.1 200 OK", "", slow_body,
                                 sizeof(slow_body) - 1);
    Handler hf, hs;
    memset(&hf, 0, sizeof(hf));
    hf.expect_path = "/fast";
    hf.reply = fast_reply;
    hf.reply_len = fast_len;
    memset(&hs, 0, sizeof(hs));
    hs.expect_path = "/slow";
    hs.reply = slow_reply;
    hs.reply_len = slow_len;
    hs.stall_before_reply_ms = 5000;
    LoopServer fast = server_start(&hf);
    LoopServer slow = server_start(&hs);

    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_http(L, 0);
    lisp_register_net(L, 0);
    char slow_url[128], fast_url[128];
    snprintf(slow_url, sizeof(slow_url), "http://127.0.0.1:%d/slow",
             slow.port);
    snprintf(fast_url, sizeof(fast_url), "http://127.0.0.1:%d/fast",
             fast.port);
    define_string(L, "slow-url", slow_url);
    define_string(L, "fast-url", fast_url);

    /* Poll table contract on a request handle: ready == (wait_ms == 0)
       while pending, the request socket is reported, and a finished request
       is ready with no wait target/deadline. The stream handle follows the
       same contract. */
    Handler hp;
    memset(&hp, 0, sizeof(hp));
    const unsigned char ok_body[] = "ok";
    unsigned char ok_reply[512];
    size_t ok_len = make_reply(ok_reply, sizeof(ok_reply), "HTTP/1.1 200 OK",
                               "", ok_body, sizeof(ok_body) - 1);
    hp.reply = ok_reply;
    hp.reply_len = ok_len;
    LoopServer psrv = server_start(&hp);
    char purl[128];
    snprintf(purl, sizeof(purl), "http://127.0.0.1:%d/poll", psrv.port);
    define_string(L, "poll-url", purl);

    LispObject *rq = eval_ok(
        L, "(progn (define rq (http:request poll-url :async #t)) rq)");
    ASSERT_EQ(LISP_TYPE(rq), LISP_HANDLE);
    const LispHandlePoll *rpoll = LISP_HANDLE_POLL(rq);
    ASSERT_NOT_NULL(rpoll);
    void *rptr = LISP_HANDLE_PTR(rq);
    ASSERT_NOT_NULL(rptr);
    eval_ok(L, "(http:step rq)");
    int rready = rpoll->ready(rptr);
    int rwait = rpoll->wait_ms(rptr);
    ASSERT_EQ(rready, rwait == 0 ? 1 : 0);
    unsigned rinterest = 0;
    intptr_t rsrc = rpoll->source(rptr, &rinterest);
    ASSERT_TRUE((rsrc >= 0 && rinterest != 0) ||
                (rsrc < 0 && rinterest == 0));
    eval_ok(L,
            "(let loop () "
            "  (let ((r (http:step rq))) "
            "    (if (eq? r :pending) (progn (net:wait (list rq) 1000) (loop)) r)))");
    ASSERT_EQ(rpoll->ready(rptr), 1);
    ASSERT_EQ(rpoll->wait_ms(rptr), -1);
    unsigned rinterest2 = 1;
    ASSERT_EQ(rpoll->source(rptr, &rinterest2), -1);
    ASSERT_EQ(rinterest2, 0);
    eval_ok(L, "(http:close rq)");
    ASSERT_NULL(L->open_handles);
    server_expect_ok(psrv);

    /* Stream handle contract for comparison. */
    LoopServer pstream_srv = server_start(&hp);
    snprintf(purl, sizeof(purl), "http://127.0.0.1:%d/polls",
             pstream_srv.port);
    define_string(L, "poll-url", purl);
    LispObject *st = eval_ok(L, "(progn (define st (http:open poll-url)) st)");
    ASSERT_EQ(LISP_TYPE(st), LISP_HANDLE);
    const LispHandlePoll *spoll = LISP_HANDLE_POLL(st);
    ASSERT_NOT_NULL(spoll);
    void *sptr = LISP_HANDLE_PTR(st);
    ASSERT_NOT_NULL(sptr);
    eval_ok(L, "(http:response st)");
    eval_ok(L,
            "(let loop () "
            "  (let ((c (http:read st))) (if (null? c) nil (loop))))");
    ASSERT_EQ(spoll->ready(sptr), 1);
    ASSERT_EQ(spoll->wait_ms(sptr), -1);
    unsigned sinterest = 1;
    ASSERT_EQ(spoll->source(sptr, &sinterest), -1);
    ASSERT_EQ(sinterest, 0);
    eval_ok(L, "(http:close st)");
    server_expect_ok(pstream_srv);

    /* Cooperative loop: the fast request completes while the stalled one
       stays pending. drive advances one handle until it finishes or its next
       step is no longer due (the handle parks on a socket/readiness wait). */
    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define (drive h) "
        "    (let loop () "
        "      (let ((r (http:step h))) "
        "        (cond "
        "          ((not (eq? r :pending)) r) "
        "          ((null? (net:wait (list h) 0)) :pending) "
        "          (#t (loop)))))) "
        "  (define slow (http:request slow-url :async #t)) "
        "  (define fast (http:request fast-url :async #t)) "
        "  (define t0 (current-time-ms)) "
        "  (define slow-r (drive slow)) "
        "  (define slow-ms (- (current-time-ms) t0)) "
        "  (define t1 (current-time-ms)) "
        "  (define fast-r :pending) "
        "  (define tries 0) "
        "  (let loop () "
        "    (when (and (eq? fast-r :pending) (< tries 200)) "
        "      (set! tries (+ tries 1)) "
        "      (net:wait (list slow fast) 20) "
        "      (set! fast-r (drive fast)) "
        "      (loop))) "
        "  (define fast-ms (- (current-time-ms) t1)) "
        "  (http:close slow) "
        "  (http:close fast) "
        "  (list (eq? slow-r :pending) (< slow-ms 400) (< fast-ms 800) "
        "        (if (eq? fast-r :pending) 'no (alist-get 'status fast-r)) "
        "        (if (eq? fast-r :pending) nil (alist-get 'body fast-r))))");
    ASSERT_EQ(nth(out, 0), LISP_TRUE);
    ASSERT_EQ(nth(out, 1), LISP_TRUE);
    ASSERT_EQ(nth(out, 2), LISP_TRUE);
    ASSERT_EQ(LISP_INT_VAL(nth(out, 3)), 200);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 4)), "fast");
    ASSERT_NULL(L->open_handles);
    server_stop(slow);
    server_expect_ok(fast);
    assert_clean(L);
    lisp_free(L);
}

/* Request handles inside fibers: two concurrent requests, with-timeout
 * cancellation, exit cleanup, interpreter isolation and GC/lisp_free. */
static void test_http_request_async_fibers(void)
{
    static const unsigned char fast_body[] = "fast";
    static const unsigned char slow_body[] = "slow";
    unsigned char fast_reply[512];
    unsigned char slow_reply[512];
    size_t fast_len = make_reply(fast_reply, sizeof(fast_reply),
                                 "HTTP/1.1 200 OK", "", fast_body,
                                 sizeof(fast_body) - 1);
    size_t slow_len = make_reply(slow_reply, sizeof(slow_reply),
                                 "HTTP/1.1 200 OK", "", slow_body,
                                 sizeof(slow_body) - 1);
    Handler hf, hsl;
    memset(&hf, 0, sizeof(hf));
    hf.expect_path = "/fast";
    hf.reply = fast_reply;
    hf.reply_len = fast_len;
    memset(&hsl, 0, sizeof(hsl));
    hsl.expect_path = "/slow";
    hsl.reply = slow_reply;
    hsl.reply_len = slow_len;
    hsl.stall_before_reply_ms = 150;
    LoopServer fast = server_start(&hf);
    LoopServer slow = server_start(&hsl);

    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_http(L, 0);
    lisp_register_net(L, 0);
    load_async_lib(L);
    char fast_url[128], slow_url[128];
    snprintf(fast_url, sizeof(fast_url), "http://127.0.0.1:%d/fast",
             fast.port);
    snprintf(slow_url, sizeof(slow_url), "http://127.0.0.1:%d/slow",
             slow.port);
    define_string(L, "fast-url", fast_url);
    define_string(L, "slow-url", slow_url);

    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define (fetch-direct url) "
        "    (let ((h (http:request url :async #t))) "
        "      (unwind-protect "
        "        (let loop () "
        "          (let ((r (http:step h))) "
        "            (if (eq? r :pending) "
        "              (progn (await h) (loop)) "
        "              (list (alist-get 'status r) (alist-get 'body r))))) "
        "        (http:close h)))) "
        "  (define slow-done #f) "
        "  (define fast-saw-slow-busy #f) "
        "  (define result (run (lambda () "
        "    (let ((f1 (spawn (lambda () "
        "                (let ((v (fetch-direct slow-url))) "
        "                  (set! slow-done #t) v)))) "
        "          (f2 (spawn (lambda () (fetch-direct fast-url))))) "
        "      (let ((fast (join f2))) "
        "        (set! fast-saw-slow-busy (not slow-done)) "
        "        (list fast (join f1))))))) "
        "  (list result fast-saw-slow-busy (length async::*ops*)))");
    LispObject *result = nth(out, 0);
    LispObject *fast_res = nth(result, 0);
    LispObject *slow_res = nth(result, 1);
    ASSERT_EQ(LISP_INT_VAL(nth(fast_res, 0)), 200);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(fast_res, 1)), "fast");
    ASSERT_EQ(LISP_INT_VAL(nth(slow_res, 0)), 200);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(slow_res, 1)), "slow");
    ASSERT_EQ(nth(out, 1), LISP_TRUE);
    ASSERT_EQ(LISP_INT_VAL(nth(out, 2)), 0);
    ASSERT_NULL(L->open_handles);
    server_expect_ok(fast);
    server_expect_ok(slow);
    assert_clean(L);

    /* with-timeout cancels the fiber at await; unwind-protect closes the
       request handle, freeing the request and dropping waits. */
    Handler hstall;
    memset(&hstall, 0, sizeof(hstall));
    hstall.expect_path = "/stall";
    hstall.reply = slow_reply;
    hstall.reply_len = slow_len;
    hstall.stall_before_reply_ms = 5000;
    LoopServer stalled = server_start(&hstall);
    snprintf(slow_url, sizeof(slow_url), "http://127.0.0.1:%d/stall",
             stalled.port);
    define_string(L, "stall-url", slow_url);
    out = eval_ok(
        L,
        "(progn "
        "  (define r (run (lambda () "
        "    (condition-case e (with-timeout 30 (fetch-direct stall-url)) "
        "      (timeout-error (error-type e)))))) "
        "  (list r (length async::*ops*)))");
    ASSERT_EQ(nth(out, 0), lisp_intern(L, "timeout-error"));
    ASSERT_EQ(LISP_INT_VAL(nth(out, 1)), 0);
    ASSERT_NULL(L->open_handles);
    server_stop(stalled);
    assert_clean(L);

    /* exit unwinds the cleanup and closes the pending request handle. */
    LoopServer stalled2 = server_start(&hstall);
    snprintf(slow_url, sizeof(slow_url), "http://127.0.0.1:%d/stall2",
             stalled2.port);
    define_string(L, "stall-url", slow_url);
    eval_ok(L, "(define exit-h nil)");
    LispObject *exit_out = NULL;
    ASSERT_EQ(lisp_try_eval_string(
                  L,
                  "(run (lambda () "
                  "  (set! exit-h (http:request stall-url :async #t)) "
                  "  (http:step exit-h) "
                  "  (unwind-protect (exit 7) (http:close exit-h))))",
                  &exit_out),
              LISP_EXIT);
    ASSERT_EQ(LISP_INT_VAL(exit_out), 7);
    ASSERT_EQ(eval_ok(L, "(%handle-open? exit-h)"), NIL);
    ASSERT_NULL(L->open_handles);
    ASSERT_EQ(LISP_INT_VAL(eval_ok(L, "(length async::*ops*)")), 0);
    server_stop(stalled2);
    assert_clean(L);

    /* Per-interpreter isolation: closing one interpreter's request leaves
       the other interpreter's handle open and steppable. */
    LoopServer s1 = server_start(&hstall);
    LoopServer s2 = server_start(&hstall);
    Lisp *L1 = lisp_new();
    Lisp *L2 = lisp_new();
    ASSERT_NOT_NULL(L1);
    ASSERT_NOT_NULL(L2);
    lisp_register_http(L1, 0);
    lisp_register_http(L2, 0);
    snprintf(slow_url, sizeof(slow_url), "http://127.0.0.1:%d/iso1",
             s1.port);
    define_string(L1, "url", slow_url);
    snprintf(slow_url, sizeof(slow_url), "http://127.0.0.1:%d/iso2",
             s2.port);
    define_string(L2, "url", slow_url);
    LispObject *o1 = eval_ok(
        L1, "(progn (define h (http:request url :async #t)) (http:step h))");
    LispObject *o2 = eval_ok(
        L2, "(progn (define h (http:request url :async #t)) (http:step h))");
    ASSERT_EQ(o1, lisp_make_keyword(L1, ":pending"));
    ASSERT_EQ(o2, lisp_make_keyword(L2, ":pending"));
    eval_ok(L1, "(http:close h)");
    ASSERT_NULL(L1->open_handles);
    ASSERT_NOT_NULL(L2->open_handles);
    ASSERT_EQ(eval_ok(L2, "(http:step h)"), lisp_make_keyword(L2, ":pending"));
    eval_ok(L2, "(http:close h)");
    ASSERT_NULL(L2->open_handles);
    server_stop(s1);
    server_stop(s2);
    assert_clean(L1);
    assert_clean(L2);
    lisp_free(L1);
    lisp_free(L2);

    /* lisp_free() and the GC finalizer close an in-flight request (the
       server sees EOF only when the request's connection is released). */
    Handler heof;
    memset(&heof, 0, sizeof(heof));
    heof.wait_eof = 1;

    LoopServer sfree = server_start(&heof);
    snprintf(slow_url, sizeof(slow_url), "http://127.0.0.1:%d/free",
             sfree.port);
    Lisp *Lf = lisp_new();
    ASSERT_NOT_NULL(Lf);
    lisp_register_http(Lf, 0);
    lisp_register_net(Lf, 0);
    define_string(Lf, "url", slow_url);
    eval_ok(Lf,
            "(progn "
            "  (define h (http:request url :async #t)) "
            "  (let loop ((i 0)) "
            "    (when (< i 5) "
            "      (http:step h) "
            "      (net:wait (list h) 20) "
            "      (loop (+ i 1)))))");
    lisp_free(Lf);
    server_expect_ok(sfree);

    LoopServer sgc = server_start(&heof);
    snprintf(slow_url, sizeof(slow_url), "http://127.0.0.1:%d/gc", sgc.port);
    Lisp *Lg = lisp_new();
    ASSERT_NOT_NULL(Lg);
    lisp_register_http(Lg, 0);
    lisp_register_net(Lg, 0);
    define_string(Lg, "url", slow_url);
    LispObject *dropped = eval_ok(
        Lg,
        "(progn "
        "  (define h (http:request url :async #t)) "
        "  (let loop ((i 0)) "
        "    (when (< i 5) "
        "      (http:step h) "
        "      (net:wait (list h) 20) "
        "      (loop (+ i 1)))) "
        "  (set! h nil) "
        "  'dropped)");
    ASSERT_EQ(dropped, lisp_intern(Lg, "dropped"));
    scrub_stack();
    for (int i = 0; i < 5; i++) {
        GC_gcollect();
        GC_invoke_finalizers();
    }
    server_expect_ok(sgc);
    lisp_free(Lg);

    assert_clean(L);
    lisp_free(L);
}

#endif /* !_WIN32 */

int main(void)
{
    printf("test_http_lisp:\n");
    RUN_TEST(test_http_grant_and_validation);
    RUN_TEST(test_http_request_async_validation);
#ifndef _WIN32
    RUN_TEST(test_http_request_loopback_text);
    RUN_TEST(test_http_request_binary_and_output);
    RUN_TEST(test_http_request_status_and_body_limit);
    RUN_TEST(test_http_max_body_semantics);
    RUN_TEST(test_http_stream_split_utf8);
    RUN_TEST(test_http_stream_early_close);
    RUN_TEST(test_http_redirect_and_secret_headers);
    RUN_TEST(test_http_stream_net_wait);
    RUN_TEST(test_http_stream_nonblocking_step);
    RUN_TEST(test_http_stream_cancel);
    RUN_TEST(test_http_request_async_parity_matrix);
    RUN_TEST(test_http_request_async_direct_loop);
    RUN_TEST(test_http_request_async_fibers);
#endif
    TEST_SUMMARY();
}
