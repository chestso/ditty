/* test_http_lisp.c - the `http` Lisp module: grants, option validation,
 * error mapping, loopback request/streaming behavior and read-json from a
 * string port. Loopback servers are POSIX-only, like test_http.c.
 */

#include "flare_testkit.h"

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "../include/lisp.h"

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
    ASSERT_EQ(eval_ok(granted, "(bound? 'http:request)"), LISP_TRUE);
    ASSERT_EQ(eval_ok(granted, "(bound? 'http:open)"), LISP_TRUE);
    ASSERT_EQ(eval_ok(granted, "(bound? 'http:response)"), LISP_TRUE);
    ASSERT_EQ(eval_ok(granted, "(bound? 'http:read)"), LISP_TRUE);
    ASSERT_EQ(eval_ok(granted, "(bound? 'http:close)"), LISP_TRUE);
    ASSERT_EQ(eval_ok(granted, "(bound? 'http:cancel)"), LISP_TRUE);
    ASSERT_EQ(eval_ok(granted, "(bound? 'request)"), NIL);
    ASSERT_EQ(eval_ok(granted, "(string? (documentation 'http:request))"),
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
    int stall_before_reply_ms; /* hold the connection open before replying */
    int hold_open_ms;          /* keep the connection open after replying */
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
    if (h->check_body) {
        if ((size_t)cl != h->expect_body_len)
            return 11;
        if (body_len < h->expect_body_len)
            return 12;
        if (h->expect_body_len > 0 &&
            memcmp(body, h->expect_body, h->expect_body_len) != 0)
            return 13;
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

static LoopServer server_start(const Handler *h)
{
    int port = 0;
    int lfd = listen_loopback(&port);
    pid_t pid = fork();
    ASSERT_TRUE(pid >= 0);
    if (pid == 0) {
        signal(SIGPIPE, SIG_IGN);
        alarm(15);
        int cfd = accept(lfd, NULL, NULL);
        int rc = cfd >= 0 ? serve_conn(cfd, h) : 14;
        if (cfd >= 0)
            close(cfd);
        close(lfd);
        _exit(rc);
    }
    close(lfd);
    LoopServer s = { pid, port };
    return s;
}

static void server_expect_ok(LoopServer s)
{
    int st = 0;
    waitpid(s.pid, &st, 0);
    ASSERT_TRUE(WIFEXITED(st) && WEXITSTATUS(st) == 0);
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

#endif /* !_WIN32 */

int main(void)
{
    printf("test_http_lisp:\n");
    RUN_TEST(test_http_grant_and_validation);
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
#endif
    TEST_SUMMARY();
}
