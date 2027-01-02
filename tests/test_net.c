/* test_net.c - net module: generic handles, TCP/TLS connections and STARTTLS
 * injection guards. Loopback servers are POSIX-only, like test_http.c.
 */

#include "flare_testkit.h"

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "../include/lisp.h"
#include "../include/ditty/tls.h"
#include "../include/ditty/net.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef DITTY_TEST_SRCDIR
#define DITTY_TEST_SRCDIR ".."
#endif

#ifndef _WIN32
#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

/* ---------------------------------------------------------------- */
/* Offline tests: generic handles, grants, TLS config text           */
/* ---------------------------------------------------------------- */

static int g_close_calls;

static void count_close(void *ptr)
{
    (void)ptr;
    g_close_calls++;
}

static void test_handle_close_and_free(void)
{
    g_close_calls = 0;
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    int payload = 7;
    LispObject *h = lisp_make_handle(L, "test-handle", &payload, count_close);
    ASSERT_EQ(LISP_TYPE(h), LISP_HANDLE);
    ASSERT_STR_EQ(LISP_HANDLE_TYPE(h), "test-handle");
    ASSERT_TRUE(LISP_HANDLE_PTR(h) == &payload);
    ASSERT_TRUE(!LISP_HANDLE_CLOSED(h));
    ASSERT_STR_EQ(lisp_print(h), "#<handle test-handle>");

    ASSERT_EQ(lisp_handle_close(h), 1);
    ASSERT_EQ(lisp_handle_close(h), 0); /* idempotent */
    ASSERT_EQ(g_close_calls, 1);
    ASSERT_TRUE(LISP_HANDLE_CLOSED(h));
    ASSERT_STR_EQ(lisp_print(h), "#<handle test-handle (closed)>");

    /* lisp_free() closes an open handle; its finalizer later is a no-op. */
    LispObject *h2 = lisp_make_handle(L, "test-handle", &payload, count_close);
    (void)h2;
    ASSERT_EQ(g_close_calls, 1);
    lisp_free(L);
    ASSERT_EQ(g_close_calls, 2);
    ASSERT_TRUE(LISP_HANDLE_CLOSED(h2));
    for (int i = 0; i < 3; i++) {
        GC_gcollect();
        GC_invoke_finalizers();
    }
    ASSERT_EQ(g_close_calls, 2);
}

static int g_finalizer_close_calls;

static void finalizer_close(void *ptr)
{
    (void)ptr;
    g_finalizer_close_calls++;
}

static __attribute__((noinline)) void make_dropped_handle(Lisp *L)
{
    LispObject *h = lisp_make_handle(L, "drop-me", (void *)1, finalizer_close);
    (void)h;
}

static __attribute__((noinline)) void scrub_stack(void)
{
    volatile char z[65536];
    for (size_t i = 0; i < sizeof(z); i++)
        z[i] = 0;
}

static void test_handle_gc_finalizer_closes(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    g_finalizer_close_calls = 0;
    make_dropped_handle(L);
    scrub_stack();
    for (int i = 0; i < 5; i++) {
        GC_gcollect();
        GC_invoke_finalizers();
    }
    ASSERT_EQ(g_finalizer_close_calls, 1);
    lisp_free(L);
    ASSERT_EQ(g_finalizer_close_calls, 1);
}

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

static void test_net_closed_handle_signals(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_net(L, 0);
    LispObject *h = lisp_make_handle(L, "net-connection", NULL, NULL);
    env_define(lisp_env(L), LISP_SYM_VAL(lisp_intern(L, "c")), h, pkg_user);

    ASSERT_EQ(eval_ok(L, "(net:connection? c)"), LISP_TRUE);
    LispObject *out = eval_ok(
        L,
        "(condition-case e (net:read c) "
        "(network-error (list (error-type e) (error-data e))))");
    ASSERT_EQ(LISP_TYPE(out), LISP_CONS);
    ASSERT_EQ(LISP_CAR(out), sym_network_error);
    ASSERT_EQ(LISP_CAR(LISP_CDR(out)), lisp_make_keyword(L, ":closed"));
    ASSERT_EQ(eval_ok(L, "(null? (net:close c))"), LISP_TRUE);
    lisp_free(L);
}

static void test_net_wait_validation(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_net(L, 0);

    ASSERT_EQ(eval_ok(L, "(bound? 'net:wait)"), LISP_TRUE);
    ASSERT_EQ(eval_ok(L, "(string? (documentation 'net:wait))"), LISP_TRUE);

    int payload = 1;
    LispObject *plain = lisp_make_handle(L, "plain", &payload, NULL);
    env_define(lisp_env(L), LISP_SYM_VAL(lisp_intern(L, "plain")), plain,
               pkg_user);

    /* Empty handle list just times out. */
    ASSERT_EQ(eval_ok(L, "(net:wait nil 0)"), NIL);
    ASSERT_EQ(eval_ok(L, "(net:wait nil 10)"), NIL);

    static const char *const cases[] = {
        "(net:wait)",
        "(net:wait 42 0)",
        "(net:wait (list 42) 0)",
        "(net:wait plain 0)",
        "(net:wait (list plain) 0)",
        "(net:wait (cons plain 42) 0)",
        "(net:wait nil -1)",
        "(net:wait nil \"x\")",
        "(net:wait nil 0 0)",
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); i++) {
        char code[256];
        snprintf(code, sizeof(code),
                 "(condition-case e %s (error 'caught))", cases[i]);
        ASSERT_EQ(eval_ok(L, code), lisp_intern(L, "caught"));
    }
    lisp_free(L);
}

static void test_net_grant_and_tls_config(void)
{
    Lisp *plain = lisp_new();
    Lisp *granted = lisp_new();
    ASSERT_NOT_NULL(plain);
    ASSERT_NOT_NULL(granted);
    lisp_register_net(granted, 0);

    ASSERT_EQ(eval_ok(plain, "(bound? 'net:connect)"), NIL);
    ASSERT_EQ(eval_ok(granted, "(bound? 'net:connect)"), LISP_TRUE);
    ASSERT_EQ(eval_ok(granted, "(bound? 'connect)"), NIL);

    char err[160] = "";
    DittyTlsConfig *cfg = lisp_tls_config(granted, err, sizeof(err));
    const char *backend = ditty_tls_backend();
    if (backend) {
        ASSERT_STR_EQ(backend, "mbedtls");
        ASSERT_NOT_NULL(cfg);
        ASSERT_EQ(lisp_tls_config(granted, err, sizeof(err)), cfg);
        /* Each interpreter owns its own default config. */
        ASSERT_TRUE(lisp_tls_config(plain, err, sizeof(err)) != cfg);
    } else {
        ASSERT_NULL(cfg);
        ASSERT_TRUE(err[0] != '\0');
        LispObject *out = eval_ok(granted, "(net:tls-backend)");
        ASSERT_EQ(out, NIL);
        out = eval_ok(granted,
                      "(condition-case e (net:connect \"127.0.0.1\" 1 :tls #t) "
                      "(network-error (error-data e)))");
        ASSERT_EQ(out, lisp_make_keyword(granted, ":tls"));
    }

    /* PEM text: valid cert parses; garbage fails; TLS-disabled stub fails. */
    err[0] = '\0';
    DittyTlsConfig *bad =
        ditty_tls_config_new_pem("not a certificate", err, sizeof(err));
    ASSERT_NULL(bad);
    ASSERT_TRUE(err[0] != '\0');
#ifdef DITTY_TLS_MBEDTLS
    char cert_path[512];
    snprintf(cert_path, sizeof(cert_path),
             "%s/tests/fixtures/http_test_cert.pem", DITTY_TEST_SRCDIR);
    FILE *f = fopen(cert_path, "rb");
    ASSERT_NOT_NULL(f);
    char pem[4096];
    size_t n = fread(pem, 1, sizeof(pem) - 1, f);
    fclose(f);
    pem[n] = '\0';
    ASSERT_TRUE(n > 0);
    cfg = ditty_tls_config_new_pem(pem, err, sizeof(err));
    ASSERT_NOT_NULL(cfg);
    ditty_tls_config_free(cfg);
#endif

    lisp_free(plain);
    lisp_free(granted);
}

/* terminal:event-loop re-signals the user's Ctrl-C instead of returning it
 * as an ordinary loop error. The :on-start thunk signals the interrupt, so
 * no terminal input is needed. The opts alist is built with cons so the
 * thunk is a lambda value rather than quoted data. */
static void test_terminal_loop_resignals_interrupt(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    const char *dir = DITTY_TEST_SRCDIR "/lisp";
    lisp_set_load_path(L, &dir, 1);
    lisp_register_tty(L);
    LispObject *out = NULL;
    ASSERT_EQ(lisp_try_eval_string(
                  L,
                  "(progn (require 'terminal) "
                  "  (condition-case e "
                  "    (terminal:event-loop "
                  "      (lambda (ev) nil) "
                  "      (list (cons :on-start "
                  "                  (lambda () "
                  "                    (signal 'interrupt-error \"Interrupted\"))) "
                  "            '(:probe) '(:keyboard))) "
                  "    (interrupt-error (error-type e))))",
                  &out),
              LISP_OK);
    ASSERT_EQ(out, sym_interrupt_error);
    lisp_free(L);
}

/* ---------------------------------------------------------------- */
/* Loopback TCP/TLS tests (POSIX)                                    */
/* ---------------------------------------------------------------- */

#ifndef _WIN32

typedef struct Server
{
    pid_t pid;
    int port;
} Server;

static int write_all(int fd, const void *p, size_t n)
{
    const char *b = p;
    while (n > 0) {
        ssize_t w = send(fd, b, n, 0);
        if (w <= 0)
            return -1;
        b += w;
        n -= (size_t)w;
    }
    return 0;
}

static int read_exact(int fd, void *p, size_t n)
{
    char *b = p;
    size_t got = 0;
    while (got < n) {
        ssize_t r = recv(fd, b + got, n - got, 0);
        if (r <= 0)
            return -1;
        got += (size_t)r;
    }
    return 0;
}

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
    ASSERT_EQ(listen(lfd, 4), 0);
    socklen_t alen = sizeof(a);
    ASSERT_EQ(getsockname(lfd, (struct sockaddr *)&a, &alen), 0);
    *port_out = ntohs(a.sin_port);
    return lfd;
}

typedef int (*ConnHandler)(int fd);

static Server server_start(ConnHandler handler)
{
    int port = 0;
    int lfd = listen_loopback(&port);
    pid_t pid = fork();
    ASSERT_TRUE(pid >= 0);
    if (pid == 0) {
        signal(SIGPIPE, SIG_IGN);
        alarm(10);
        int cfd = accept(lfd, NULL, NULL);
        int rc = 1;
        if (cfd >= 0) {
            rc = handler(cfd);
            close(cfd);
        }
        close(lfd);
        _exit(rc == 0 ? 0 : 1);
    }
    close(lfd);
    Server s = { pid, port };
    return s;
}

static void server_wait_ok(Server s)
{
    int st = 0;
    waitpid(s.pid, &st, 0);
    ASSERT_TRUE(WIFEXITED(st) && WEXITSTATUS(st) == 0);
}

static void server_kill(Server s)
{
    kill(s.pid, SIGTERM);
    int st = 0;
    waitpid(s.pid, &st, 0);
}

/* Receive 5 bytes "PING\n", reply with a CRLF line plus binary leftovers,
 * then expect the 5-byte bytevector and answer "ok\n". */
static int handler_plain(int fd)
{
    unsigned char ping[5];
    if (read_exact(fd, ping, sizeof(ping)) != 0)
        return 1;
    if (memcmp(ping, "PING\n", 5) != 0)
        return 1;
    static const unsigned char reply[] = { 'p', 'o', 'n', 'g', '\r', '\n',
                                           0xff, 0x00, 't', 'a', 'i', 'l' };
    if (write_all(fd, reply, sizeof(reply)) != 0)
        return 1;
    static const unsigned char expect[5] = { 1, 2, 0, 255, 10 };
    unsigned char got[5];
    if (read_exact(fd, got, sizeof(got)) != 0)
        return 1;
    if (memcmp(got, expect, sizeof(expect)) != 0)
        return 1;
    if (write_all(fd, "ok\n", 3) != 0)
        return 1;
    return 0;
}

static void test_plain_loopback(void)
{
    Server srv = server_start(handler_plain);
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_net(L, 0);
    define_int(L, "port", srv.port);

    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define c (net:connect \"127.0.0.1\" port :timeout 2000)) "
        "  (define w1 (net:write c \"PING\\n\" :timeout 2000)) "
        "  (define line1 (net:read-line c :timeout 2000)) "
        "  (define b1 (net:read c :max 3 :timeout 2000)) "
        "  (define b2 (net:read c :max 100 :timeout 2000)) "
        "  (define w2 (net:write c #u8(1 2 0 255 10) :timeout 2000)) "
        "  (define line2 (net:read-line c :timeout 2000)) "
        "  (define eof (net:read c :max 10 :timeout 2000)) "
        "  (define is-conn (net:connection? c)) "
        "  (net:close c) "
        "  (define closed (condition-case e (net:read c) "
        "                  (network-error (error-data e)))) "
        "  (define closed-wait (condition-case e (net:wait (list c) 0) "
        "                        (network-error (error-data e)))) "
        "  (list w1 line1 b1 b2 w2 line2 eof is-conn closed closed-wait))");

    ASSERT_EQ(LISP_INT_VAL(nth(out, 0)), 5);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 1)), "pong");

    LispObject *b1 = nth(out, 2);
    static const unsigned char want1[] = { 0xff, 0x00, 't' };
    ASSERT_EQ(LISP_TYPE(b1), LISP_BYTEVECTOR);
    ASSERT_EQ(LISP_BYTEVECTOR_LEN(b1), sizeof(want1));
    ASSERT_MEM_EQ(LISP_BYTEVECTOR_DATA(b1), want1, sizeof(want1));

    LispObject *b2 = nth(out, 3);
    static const unsigned char want2[] = { 'a', 'i', 'l' };
    ASSERT_EQ(LISP_TYPE(b2), LISP_BYTEVECTOR);
    ASSERT_EQ(LISP_BYTEVECTOR_LEN(b2), sizeof(want2));
    ASSERT_MEM_EQ(LISP_BYTEVECTOR_DATA(b2), want2, sizeof(want2));

    ASSERT_EQ(LISP_INT_VAL(nth(out, 4)), 5);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 5)), "ok");
    ASSERT_EQ(nth(out, 6), NIL);       /* EOF */
    ASSERT_EQ(nth(out, 7), LISP_TRUE); /* still a connection handle */
    ASSERT_EQ(nth(out, 8), lisp_make_keyword(L, ":closed"));
    ASSERT_EQ(nth(out, 9), lisp_make_keyword(L, ":closed"));

    server_wait_ok(srv);
    lisp_free(L);
}

static int drain_until_eof(int fd)
{
    char buf[64];
    while (recv(fd, buf, sizeof(buf), 0) > 0) {
    }
    return 0;
}

/* Server A: waits for "1", replies "A1\n"; waits for "2", replies "A2\n". */
static int handler_wait_a(int fd)
{
    char b;
    if (read_exact(fd, &b, 1) != 0 || b != '1')
        return 1;
    if (write_all(fd, "A1\n", 3) != 0)
        return 1;
    if (read_exact(fd, &b, 1) != 0 || b != '2')
        return 1;
    if (write_all(fd, "A2\n", 3) != 0)
        return 1;
    return drain_until_eof(fd);
}

/* Server B: sends "B1\n" at once; waits for "2", replies "B2\n". */
static int handler_wait_b(int fd)
{
    if (write_all(fd, "B1\n", 3) != 0)
        return 1;
    char b;
    if (read_exact(fd, &b, 1) != 0 || b != '2')
        return 1;
    if (write_all(fd, "B2\n", 3) != 0)
        return 1;
    return drain_until_eof(fd);
}

static void test_net_wait_two_connections(void)
{
    Server sa = server_start(handler_wait_a);
    Server sb = server_start(handler_wait_b);
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_net(L, 0);
    define_int(L, "porta", sa.port);
    define_int(L, "portb", sb.port);

    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define c1 (net:connect \"127.0.0.1\" porta :timeout 2000)) "
        "  (define c2 (net:connect \"127.0.0.1\" portb :timeout 2000)) "
        "  (define r1 (net:wait (list c1 c2) 2000)) "
        "  (define b1 (net:read-line c2 :timeout 2000)) "
        "  (net:write c1 \"1\" :timeout 2000) "
        "  (define r2 (net:wait (list c1 c2) 2000)) "
        "  (define a1 (net:read-line c1 :timeout 2000)) "
        "  (define t0 (current-time-ms)) "
        "  (define r3 (net:wait (list c1 c2) 60)) "
        "  (define elapsed (- (current-time-ms) t0)) "
        "  (net:write c1 \"2\" :timeout 2000) "
        "  (net:write c2 \"2\" :timeout 2000) "
        "  (define got (let loop ((ready nil)) "
        "    (if (= (length ready) 2) ready "
        "        (loop (append ready "
        "          (net:wait (filter (lambda (h) (not (memq h ready))) "
        "                            (list c1 c2)) 2000)))))) "
        "  (define both (net:wait (list c1 c2) 0)) "
        "  (define a2 (net:read-line c1 :timeout 2000)) "
        "  (define b2 (net:read-line c2 :timeout 2000)) "
        "  (net:close c1) (net:close c2) "
        "  (list (length r1) (eq? (car r1) c2) b1 "
        "        (length r2) (eq? (car r2) c1) a1 "
        "        r3 elapsed "
        "        (length got) "
        "        (length both) "
        "        (eq? (car both) c1) (eq? (cadr both) c2) "
        "        a2 b2))");

    ASSERT_EQ(LISP_INT_VAL(nth(out, 0)), 1);
    ASSERT_EQ(nth(out, 1), LISP_TRUE);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 2)), "B1");
    ASSERT_EQ(LISP_INT_VAL(nth(out, 3)), 1);
    ASSERT_EQ(nth(out, 4), LISP_TRUE);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 5)), "A1");
    ASSERT_EQ(nth(out, 6), NIL); /* timeout with nothing ready */
    ASSERT_TRUE(LISP_INT_VAL(nth(out, 7)) >= 50);
    ASSERT_EQ(LISP_INT_VAL(nth(out, 8)), 2);
    ASSERT_EQ(LISP_INT_VAL(nth(out, 9)), 2);
    ASSERT_EQ(nth(out, 10), LISP_TRUE);
    ASSERT_EQ(nth(out, 11), LISP_TRUE);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 12)), "A2");
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 13)), "B2");

    server_wait_ok(sa);
    server_wait_ok(sb);
    lisp_free(L);
}

/* The server replies only after the client's key handler sends "GO", so a
 * loop that blocked on the socket alone would never deliver the key. */
static int handler_key_gated(int fd)
{
    char go[2];
    if (read_exact(fd, go, 2) != 0)
        return 1;
    if (memcmp(go, "GO", 2) != 0)
        return 1;
    if (write_all(fd, "reply\n", 6) != 0)
        return 1;
    return drain_until_eof(fd);
}

static void test_terminal_loop_key_during_slow_response(void)
{
    Server srv = server_start(handler_key_gated);

    int saved_stdin = dup(STDIN_FILENO);
    ASSERT_TRUE(saved_stdin >= 0);
    int pfd[2];
    ASSERT_EQ(pipe(pfd), 0);
    ASSERT_EQ(dup2(pfd[0], STDIN_FILENO), STDIN_FILENO);
    close(pfd[0]);
    ASSERT_EQ(write(pfd[1], "k", 1), 1);
    /* Keep the write end open: a closed pipe would report EOF forever. */

    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_net(L, 0);
    lisp_register_tty(L);
    const char *lisp_dir = DITTY_TEST_SRCDIR "/lisp";
    lisp_set_load_path(L, &lisp_dir, 1);
    define_int(L, "port", srv.port);
    char code[4096];
    snprintf(code, sizeof(code),
             "(progn "
             "  (require 'terminal) "
             "  (use-package 'terminal) "
             "  (define c (net:connect \"127.0.0.1\" port :timeout 2000)) "
             "  (define events nil) "
             "  (define reply nil) "
             "  (event-loop "
             "    (lambda (ev) "
             "      (cond "
             "        ((key-event? ev) "
             "         (set! events (cons (key-name ev) events)) "
             "         (net:write c \"GO\" :timeout 2000) nil) "
             "        ((equal? (cdr (assoc 'type ev)) 'handle-ready) "
             "         (set! events (cons 'ready events)) "
             "         (set! reply (net:read-line c :timeout 2000)) 'stop) "
             "        (#t nil))) "
             "    (list (cons :probe #f) (cons :tty-p #f) "
             "          (cons :handles (lambda () (list c))))) "
             "  (net:close c) "
             "  (set! events (reverse events)) "
             "  (list (length events) (car events) (cadr events) reply))");
    LispObject *out = eval_ok(L, code);

    ASSERT_EQ(LISP_INT_VAL(nth(out, 0)), 2);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 1)), "k");
    ASSERT_EQ(nth(out, 2), lisp_intern(L, "ready"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 3)), "reply");

    close(pfd[1]);
    ASSERT_EQ(dup2(saved_stdin, STDIN_FILENO), STDIN_FILENO);
    close(saved_stdin);
    server_wait_ok(srv);
    lisp_free(L);
}

static int handler_wait_eof(int fd)
{
    char b;
    ssize_t r = recv(fd, &b, 1, 0);
    return r == 0 ? 0 : 1;
}

static void test_connection_gc_finalizer(void)
{
    Server srv = server_start(handler_wait_eof);
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_net(L, 0);
    define_int(L, "port", srv.port);
    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define c (net:connect \"127.0.0.1\" port :timeout 2000)) "
        "  (set! c nil) "
        "  'dropped)");
    ASSERT_EQ(out, lisp_intern(L, "dropped"));
    scrub_stack();
    for (int i = 0; i < 5; i++) {
        GC_gcollect();
        GC_invoke_finalizers();
    }
    /* The finalizer closed the socket (plain close hook, no GC/Lisp). */
    server_wait_ok(srv);
    lisp_free(L);
}

static int handler_silent(int fd)
{
    (void)fd;
    /* Keep the connection open without sending anything until killed. */
    for (;;)
        pause();
    return 0;
}

#define STEP_BIG_LEN (16 * 1024 * 1024)

/* Plain write-step server: consumes "hi", sends readable bytes while the
 * client's big write is pending, pauses, then drains the big payload and
 * replies "ok\n". */
static int handler_step_drain(int fd)
{
    char hi[2];
    if (read_exact(fd, hi, sizeof(hi)) != 0 || memcmp(hi, "hi", 2) != 0)
        return 1;
    if (write_all(fd, "hello\n", 6) != 0)
        return 1;
    usleep(400000);
    size_t left = STEP_BIG_LEN;
    char buf[4096];
    while (left > 0) {
        size_t n = left < sizeof(buf) ? left : sizeof(buf);
        if (read_exact(fd, buf, n) != 0)
            return 1;
        left -= n;
    }
    if (write_all(fd, "ok\n", 3) != 0)
        return 1;
    return drain_until_eof(fd);
}

static int handler_sleep_drain_eof(int fd)
{
    usleep(200000);
    char buf[4096];
    while (recv(fd, buf, sizeof(buf), 0) > 0) {
    }
    return 0;
}

static int handler_close_rst(int fd)
{
    struct linger lg;
    lg.l_onoff = 1;
    lg.l_linger = 0;
    (void)setsockopt(fd, SOL_SOCKET, SO_LINGER, (const void *)&lg, sizeof(lg));
    return 0;
}

static void test_read_timeouts(void)
{
    Server srv = server_start(handler_silent);
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_net(L, 0);
    define_int(L, "port", srv.port);

    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define c (net:connect \"127.0.0.1\" port :timeout 2000)) "
        "  (define r0 (net:read c :max 10 :timeout 0)) "
        "  (define r1 (net:read c :max 10 :timeout 100)) "
        "  (define r2 (net:read-line c :timeout 100)) "
        "  (define still (net:connection? c)) "
        "  (net:close c) "
        "  (list r0 r1 r2 still))");
    LispObject *timeout_sym = lisp_intern(L, "timeout");
    ASSERT_EQ(nth(out, 0), timeout_sym);
    ASSERT_EQ(nth(out, 1), timeout_sym);
    ASSERT_EQ(nth(out, 2), timeout_sym);
    ASSERT_EQ(nth(out, 3), LISP_TRUE);

    /* A write that times out closes the connection and signals :timeout. */
    out = eval_ok(
        L,
        "(progn "
        "  (define wc (net:connect \"127.0.0.1\" port :timeout 2000)) "
        "  (define big (make-bytevector 16777216)) "
        "  (define kind (condition-case e (net:write wc big :timeout 200) "
        "                 (network-error (error-data e)))) "
        "  (define after (condition-case e (net:read wc) "
        "                  (network-error (error-data e)))) "
        "  (list kind after))");
    ASSERT_EQ(nth(out, 0), lisp_make_keyword(L, ":timeout"));
    ASSERT_EQ(nth(out, 1), lisp_make_keyword(L, ":closed"));

    server_kill(srv);
    lisp_free(L);
}

/* Set the host interrupt flag and pass its argument through. Evaluating it
 * as the last argument of a call leaves the flag set when the builtin runs,
 * which is exactly the state a signal handler or another thread produces. */
static LispObject *arm_interrupt_builtin(Lisp *L, LispObject *args,
                                         Environment *env)
{
    (void)env;
    lisp_interrupt(L);
    return args == NIL ? NIL : lisp_car(args);
}

/* A pending interrupt must surface as interrupt-error from a blocking net
 * call instead of being cleared and swallowed there. */
static void test_interrupt_raises_from_read(void)
{
    Server srv = server_start(handler_silent);
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_net(L, 0);
    define_int(L, "port", srv.port);
    env_define(lisp_env(L), LISP_SYM_VAL(lisp_intern(L, "arm")),
               lisp_make_builtin(arm_interrupt_builtin, "arm"), pkg_user);
    eval_ok(L,
            "(progn (define c (net:connect \"127.0.0.1\" port :timeout 2000)) c)");

    LispObject *out = eval_ok(
        L,
        "(condition-case e (net:read c :timeout (arm 2000)) "
        "  (interrupt-error 'caught))");
    ASSERT_EQ(out, lisp_intern(L, "caught"));
    out = eval_ok(
        L,
        "(condition-case e (net:read-line c :timeout (arm 2000)) "
        "  (interrupt-error 'caught))");
    ASSERT_EQ(out, lisp_intern(L, "caught"));
    eval_ok(L, "(net:close c)");
    server_kill(srv);
    lisp_free(L);
}

/* ---------------------------------------------------------------- */
/* net:write-step: validation, pending engine, timeout, cancel      */
/* ---------------------------------------------------------------- */

static void test_write_step_validation(void)
{
    Server srv = server_start(handler_wait_eof);
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_net(L, 0);
    define_int(L, "port", srv.port);

    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define c (net:connect \"127.0.0.1\" port :timeout 2000)) "
        "  (define closed (net:connect \"127.0.0.1\" 1 :async #t :timeout 0)) "
        "  (net:close closed) "
        "  (define (err thunk) "
        "    (condition-case e (progn (thunk) 'no-error) "
        "      (error (list (error-type e) (error-message e))))) "
        "  (define bad nil) "
        "  (for-each (lambda (row) "
        "      (let ((a (err (car row))) (b (err (cadr row)))) "
        "        (unless (equal? a b) "
        "          (set! bad (cons (list (car row) a b) bad))))) "
        "    (list "
        "      (list (lambda () (net:write)) (lambda () (net:write-step))) "
        "      (list (lambda () (net:write 42 \"x\")) "
        "            (lambda () (net:write-step 42 \"x\"))) "
        "      (list (lambda () (net:write c 42)) "
        "            (lambda () (net:write-step c 42))) "
        "      (list (lambda () (net:write c nil)) "
        "            (lambda () (net:write-step c nil))) "
        "      (list (lambda () (net:write c \"x\" :bogus 1)) "
        "            (lambda () (net:write-step c \"x\" :bogus 1))) "
        "      (list (lambda () (net:write c \"x\" :timeout)) "
        "            (lambda () (net:write-step c \"x\" :timeout))) "
        "      (list (lambda () (net:write c \"x\" :timeout -1)) "
        "            (lambda () (net:write-step c \"x\" :timeout -1))) "
        "      (list (lambda () (net:write c \"x\" :timeout \"5\")) "
        "            (lambda () (net:write-step c \"x\" :timeout \"5\"))) "
        "      (list (lambda () (net:write closed \"x\")) "
        "            (lambda () (net:write-step closed \"x\"))) "
        "      (list (lambda () (net:write closed \"\")) "
        "            (lambda () (net:write-step closed \"\"))))) "
        "  (define empty-w (net:write c \"\")) "
        "  (define empty-s (net:write-step c \"\")) "
        "  (define missing (err (lambda () (net:write c)))) "
        "  (define no-pending "
        "    (condition-case e (net:write-step c) "
        "      (program-error (error-message e)))) "
        "  (define closed-step "
        "    (condition-case e (net:write-step closed \"x\") "
        "      (network-error (list (error-data e) (error-message e))))) "
        "  (net:close c) "
        "  (list (null? bad) bad empty-w empty-s missing no-pending "
        "        closed-step))");
    ASSERT_EQ(nth(out, 0), LISP_TRUE);
    ASSERT_EQ(nth(out, 2), lisp_make_integer(0));
    ASSERT_EQ(nth(out, 3), lisp_make_integer(0));
    LispObject *missing = nth(out, 4);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(missing, 1)), "net:write requires data");
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 5)),
                  "net:write-step: no write is pending");
    LispObject *closed_step = nth(out, 6);
    ASSERT_EQ(nth(closed_step, 0), lisp_make_keyword(L, ":closed"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(closed_step, 1)),
                  "net:write: connection is closed");

    server_wait_ok(srv);
    lisp_free(L);
}

static void test_write_step_small_and_pending(void)
{
    Server srv = server_start(handler_step_drain);
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_net(L, 0);
    define_int(L, "port", srv.port);

    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define c (net:connect \"127.0.0.1\" port :timeout 2000)) "
        "  (define small (net:write-step c \"hi\" :timeout 2000)) "
        "  (define no-pending "
        "    (condition-case e (net:write-step c) "
        "      (program-error (error-message e)))) "
        "  (define big (make-bytevector 16777216)) "
        "  (define t0 (current-time-ms)) "
        "  (define first (net:write-step c big :timeout 5000)) "
        "  (define elapsed (- (current-time-ms) t0)) "
        "  (define step-res (net:step c)) "
        "  (list small no-pending first elapsed step-res c))");

    ASSERT_EQ(nth(out, 0), lisp_make_integer(2));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 1)),
                  "net:write-step: no write is pending");
    ASSERT_EQ(nth(out, 2), lisp_make_keyword(L, ":pending"));
    ASSERT_TRUE(LISP_INT_VAL(nth(out, 3)) < 2000);
    ASSERT_EQ(nth(out, 4), lisp_make_keyword(L, ":connected"));

    /* While a write is pending the handle's poll table never reports ready
       through buffered read data: its source is the socket with write
       interest and its wait_ms is the write deadline (socket writability is
       a wait result, not ready()). */
    LispObject *conn = nth(out, 5);
    ASSERT_EQ(LISP_TYPE(conn), LISP_HANDLE);
    const LispHandlePoll *poll = LISP_HANDLE_POLL(conn);
    ASSERT_NOT_NULL(poll);
    void *ptr = LISP_HANDLE_PTR(conn);
    ASSERT_NOT_NULL(ptr);
    ASSERT_TRUE(!poll->ready || !poll->ready(ptr));
    unsigned interest = 0;
    intptr_t src = poll->source ? poll->source(ptr, &interest) : -1;
    ASSERT_TRUE(src >= 0);
    ASSERT_EQ(interest, DITTY_IO_WRITE);
    ASSERT_TRUE(poll->wait_ms && poll->wait_ms(ptr) > 0);

    out = eval_ok(
        L,
        "(progn "
        "  (define rejections "
        "    (list "
        "      (condition-case e (net:read c) "
        "        (program-error (error-message e))) "
        "      (condition-case e (net:read-line c) "
        "        (program-error (error-message e))) "
        "      (condition-case e (net:start-tls c) "
        "        (program-error (error-message e))) "
        "      (condition-case e (net:write c \"x\") "
        "        (program-error (error-message e))) "
        "      (condition-case e (net:write-step c \"x\") "
        "        (program-error (error-message e))))) "
        "  (define final "
        "    (let loop ((r (net:write-step c)) (tries 0)) "
        "      (cond ((not (eq? r :pending)) r) "
        "            ((>= tries 200) 'stuck) "
        "            (#t (net:wait (list c) 100) "
        "                (loop (net:write-step c) (+ tries 1)))))) "
        "  (define hello (net:read-line c :timeout 2000)) "
        "  (define ack (net:read-line c :timeout 2000)) "
        "  (net:close c) "
        "  (list rejections final hello ack))");

    LispObject *rej = nth(out, 0);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(rej, 0)),
                  "net:read: a write is pending on this connection");
    ASSERT_STR_EQ(LISP_STR_VAL(nth(rej, 1)),
                  "net:read-line: a write is pending on this connection");
    ASSERT_STR_EQ(LISP_STR_VAL(nth(rej, 2)),
                  "net:start-tls: a write is pending on this connection");
    ASSERT_STR_EQ(LISP_STR_VAL(nth(rej, 3)),
                  "net:write: a write is already pending on this connection");
    ASSERT_STR_EQ(LISP_STR_VAL(nth(rej, 4)),
                  "net:write: a write is already pending on this connection");
    ASSERT_EQ(LISP_INT_VAL(nth(out, 1)), STEP_BIG_LEN);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 2)), "hello");
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 3)), "ok");

    server_wait_ok(srv);
    lisp_free(L);
}

static void test_write_step_timeout_and_close(void)
{
    Server s1 = server_start(handler_silent);
    Server s2 = server_start(handler_silent);
    Server s3 = server_start(handler_silent);
    Server s4 = server_start(handler_silent);
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_net(L, 0);
    define_int(L, "port1", s1.port);
    define_int(L, "port2", s2.port);
    define_int(L, "port3", s3.port);
    define_int(L, "port4", s4.port);

    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define big (make-bytevector 16777216)) "
        "  (define c1 (net:connect \"127.0.0.1\" port1 :timeout 2000)) "
        "  (define e1 (condition-case e (net:write-step c1 big :timeout 0) "
        "               (network-error (list (error-data e) "
        "                                    (error-message e))))) "
        "  (define closed1 (condition-case e (net:write-step c1 \"x\") "
        "                    (network-error (error-data e)))) "
        "  (define zero1 (condition-case e (net:write-step c1 \"\") "
        "                  (network-error (error-data e)))) "
        "  (define c2 (net:connect \"127.0.0.1\" port2 :timeout 2000)) "
        "  (define small (net:write-step c2 \"hi\" :timeout 0)) "
        "  (net:close c2) "
        "  (define c3 (net:connect \"127.0.0.1\" port3 :timeout 2000)) "
        "  (define first3 (net:write-step c3 big :timeout 100)) "
        "  (define t0 (current-time-ms)) "
        "  (define ready3 (net:wait (list c3) 500)) "
        "  (define e3 "
        "    (let loop () "
        "      (let ((r (condition-case e (net:write-step c3) "
        "                 (network-error (list (error-data e) "
        "                                      (error-message e)))))) "
        "        (if (and (eq? r :pending) "
        "                 (< (- (current-time-ms) t0) 2000)) "
        "          (progn (net:wait (list c3) 20) (loop)) "
        "          r)))) "
        "  (define elapsed (- (current-time-ms) t0)) "
        "  (define closed3 (condition-case e (net:write-step c3 \"x\") "
        "                    (network-error (error-data e)))) "
        "  (define zero3 (condition-case e (net:write-step c3 \"\") "
        "                  (network-error (error-data e)))) "
        "  (define c4 (net:connect \"127.0.0.1\" port4 :timeout 2000)) "
        "  (define block-err "
        "    (condition-case e (net:write c4 big :timeout 0) "
        "      (network-error (list (error-data e) (error-message e))))) "
        "  (define parity (equal? e1 block-err)) "
        "  (list e1 closed1 zero1 small first3 "
        "        (and (= (length ready3) 1) (eq? (car ready3) c3)) "
        "        elapsed e3 closed3 zero3 parity))");

    LispObject *e1 = nth(out, 0);
    ASSERT_EQ(nth(e1, 0), lisp_make_keyword(L, ":timeout"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(e1, 1)),
                  "net:write timed out after 0 ms; connection closed");
    ASSERT_EQ(nth(out, 1), lisp_make_keyword(L, ":closed"));
    ASSERT_EQ(nth(out, 2), lisp_make_keyword(L, ":closed"));
    ASSERT_EQ(nth(out, 3), lisp_make_integer(2));
    ASSERT_EQ(nth(out, 4), lisp_make_keyword(L, ":pending"));
    ASSERT_EQ(nth(out, 5), LISP_TRUE);
    ASSERT_TRUE(LISP_INT_VAL(nth(out, 6)) >= 50);
    ASSERT_TRUE(LISP_INT_VAL(nth(out, 6)) < 1000);
    LispObject *e3 = nth(out, 7);
    ASSERT_EQ(nth(e3, 0), lisp_make_keyword(L, ":timeout"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(e3, 1)),
                  "net:write timed out after 100 ms; connection closed");
    ASSERT_EQ(nth(out, 8), lisp_make_keyword(L, ":closed"));
    ASSERT_EQ(nth(out, 9), lisp_make_keyword(L, ":closed"));
    ASSERT_EQ(nth(out, 10), LISP_TRUE);

    server_kill(s1);
    server_kill(s2);
    server_kill(s3);
    server_kill(s4);
    lisp_free(L);
}

static void test_write_step_socket_error(void)
{
    Server srv = server_start(handler_close_rst);
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_net(L, 0);
    define_int(L, "port", srv.port);

    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define c (net:connect \"127.0.0.1\" port :timeout 2000)) "
        "  (define big (make-bytevector 16777216)) "
        "  (net:wait (list c) 50) "
        "  (define outcome "
        "    (let loop ((n 0)) "
        "      (if (>= n 50) "
        "        (list 'stuck :pending) "
        "        (let ((r (condition-case e "
        "                   (if (= n 0) "
        "                     (net:write-step c big :timeout 1000) "
        "                     (net:write-step c)) "
        "                   (network-error (list 'error (error-data e) "
        "                                        (error-message e)))))) "
        "          (cond ((pair? r) r) "
        "                ((eq? r :pending) "
        "                 (net:wait (list c) 50) "
        "                 (loop (+ n 1))) "
        "                (#t (list 'done r))))))) "
        "  (define after "
        "    (condition-case e (net:write-step c \"x\") "
        "      (network-error (error-data e)))) "
        "  (list outcome after))");

    LispObject *outcome = nth(out, 0);
    ASSERT_EQ(nth(outcome, 0), lisp_intern(L, "error"));
    ASSERT_EQ(nth(outcome, 1), lisp_make_keyword(L, ":socket"));
    ASSERT_EQ(LISP_TYPE(nth(outcome, 2)), LISP_STRING);
    ASSERT_EQ(nth(out, 1), lisp_make_keyword(L, ":closed"));
    server_wait_ok(srv);
    lisp_free(L);
}

static void test_write_step_connect_parity(void)
{
    Server srv = server_start(handler_plain);
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_net(L, 0);
    define_int(L, "port", srv.port);

    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define c (net:connect \"127.0.0.1\" port :async #t :timeout 5000)) "
        "  (define first (net:write-step c \"PING\\n\" :timeout 5000)) "
        "  (define final "
        "    (let loop ((r first) (n 0)) "
        "      (cond ((not (eq? r :pending)) r) "
        "            ((>= n 500) 'stuck) "
        "            (#t (net:wait (list c) 50) "
        "                (net:step c) "
        "                (loop (net:write-step c) (+ n 1)))))) "
        "  (define line1 (net:read-line c :timeout 5000)) "
        "  (define b1 (net:read c :max 3 :timeout 5000)) "
        "  (define b2 (net:read c :max 100 :timeout 5000)) "
        "  (define w2 (net:write-step c #u8(1 2 0 255 10) :timeout 5000)) "
        "  (define line2 (net:read-line c :timeout 5000)) "
        "  (define first-ok (or (eq? first :pending) (= first 5))) "
        "  (net:close c) "
        "  (list first-ok final line1 b1 b2 w2 line2))");
    ASSERT_EQ(nth(out, 0), LISP_TRUE);
    ASSERT_EQ(LISP_INT_VAL(nth(out, 1)), 5);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 2)), "pong");
    ASSERT_EQ(LISP_BYTEVECTOR_LEN(nth(out, 3)), 3);
    ASSERT_EQ(LISP_BYTEVECTOR_LEN(nth(out, 4)), 3);
    ASSERT_EQ(nth(out, 5), lisp_make_integer(5));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 6)), "ok");
    server_wait_ok(srv);

    /* A refused async dial latches :socket; a pending write's continuation
       raises the latched error and keeps the handle open as a tombstone. */
    out = eval_ok(
        L,
        "(progn "
        "  (define bad (net:connect \"127.0.0.1\" 1 :async #t :timeout 5000)) "
        "  (define b1 "
        "    (let loop ((n 0)) "
        "      (if (>= n 100) "
        "        (list 'stuck :pending) "
        "        (let ((r (condition-case e "
        "                   (if (= n 0) "
        "                     (net:write-step bad \"x\" :timeout 5000) "
        "                     (net:write-step bad)) "
        "                   (network-error (list 'error (error-data e)))))) "
        "          (cond ((pair? r) r) "
        "                ((eq? r :pending) "
        "                 (net:wait (list bad) 50) "
        "                 (loop (+ n 1))) "
        "                (#t (list 'done r))))))) "
        "  (define open-after (%handle-open? bad)) "
        "  (define b-after "
        "    (condition-case e (net:write-step bad) "
        "      (network-error (list (error-data e) (%handle-open? bad))))) "
        "  (net:close bad) "
        "  (list b1 open-after b-after))");
    LispObject *b1 = nth(out, 0);
    ASSERT_EQ(nth(b1, 0), lisp_intern(L, "error"));
    LispObject *kind = nth(b1, 1);
    ASSERT_TRUE(kind == lisp_make_keyword(L, ":socket") ||
                kind == lisp_make_keyword(L, ":timeout"));
    ASSERT_EQ(nth(out, 1), LISP_TRUE);
    LispObject *b_after = nth(out, 2);
    ASSERT_TRUE(nth(b_after, 0) == lisp_make_keyword(L, ":socket") ||
                nth(b_after, 0) == lisp_make_keyword(L, ":timeout"));
    ASSERT_EQ(nth(b_after, 1), LISP_TRUE);

    lisp_free(L);
}

static void test_write_step_cancel_and_interrupt(void)
{
    Server s1 = server_start(handler_silent);
    Server s2 = server_start(handler_silent);
    Server s3 = server_start(handler_silent);
    Server s4 = server_start(handler_silent);
    Server s5 = server_start(handler_sleep_drain_eof);
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_net(L, 0);
    define_int(L, "p1", s1.port);
    define_int(L, "p2", s2.port);
    define_int(L, "p3", s3.port);
    define_int(L, "p4", s4.port);
    define_int(L, "p5", s5.port);
    env_define(lisp_env(L), LISP_SYM_VAL(lisp_intern(L, "arm")),
               lisp_make_builtin(arm_interrupt_builtin, "arm"), pkg_user);

    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define big (make-bytevector 16777216)) "
        "  (define c1 (net:connect \"127.0.0.1\" p1 :timeout 2000)) "
        "  (define p1r (net:write-step c1 big :timeout 5000)) "
        "  (net:cancel c1) "
        "  (define open1 (%handle-open? c1)) "
        "  (define cont1 "
        "    (condition-case e (net:write-step c1) "
        "      (network-error (list (error-data e) (string? (error-message e)))))) "
        "  (define start1 "
        "    (condition-case e (net:write-step c1 \"x\") "
        "      (network-error (error-data e)))) "
        "  (net:close c1) "
        "  (define c2 (net:connect \"127.0.0.1\" p2 :timeout 2000)) "
        "  (define p2r (net:write-step c2 big :timeout 5000)) "
        "  (net:close c2) "
        "  (define cont2 "
        "    (condition-case e (net:write-step c2) "
        "      (network-error (error-data e)))) "
        "  (define c3 (net:connect \"127.0.0.1\" p3 :timeout 2000)) "
        "  (define p3r (net:write-step c3 big :timeout 5000)) "
        "  (define intr3 "
        "    (condition-case e (net:write-step (arm c3)) "
        "      (interrupt-error 'caught))) "
        "  (define open3 (%handle-open? c3)) "
        "  (define c4 (net:connect \"127.0.0.1\" p4 :timeout 2000)) "
        "  (define intr4 "
        "    (condition-case e (net:write-step c4 \"x\" :timeout (arm 0)) "
        "      (interrupt-error 'caught))) "
        "  (define open4 (%handle-open? c4)) "
        "  (define c5 (net:connect \"127.0.0.1\" p5 :timeout 2000)) "
        "  (define p5r (net:write-step c5 big :timeout 5000)) "
        "  (set! c5 nil) "
        "  (list p1r open1 cont1 start1 p2r cont2 p3r intr3 open3 "
        "        intr4 open4 p5r))");

    ASSERT_EQ(nth(out, 0), lisp_make_keyword(L, ":pending"));
    ASSERT_EQ(nth(out, 1), LISP_TRUE);
    LispObject *cont1 = nth(out, 2);
    ASSERT_EQ(nth(cont1, 0), lisp_make_keyword(L, ":cancelled"));
    ASSERT_EQ(nth(cont1, 1), LISP_TRUE);
    ASSERT_EQ(nth(out, 3), lisp_make_keyword(L, ":cancelled"));
    ASSERT_EQ(nth(out, 4), lisp_make_keyword(L, ":pending"));
    ASSERT_EQ(nth(out, 5), lisp_make_keyword(L, ":closed"));
    ASSERT_EQ(nth(out, 6), lisp_make_keyword(L, ":pending"));
    ASSERT_EQ(nth(out, 7), lisp_intern(L, "caught"));
    ASSERT_EQ(nth(out, 8), NIL);
    ASSERT_EQ(nth(out, 9), lisp_intern(L, "caught"));
    ASSERT_EQ(nth(out, 10), NIL);
    ASSERT_EQ(nth(out, 11), lisp_make_keyword(L, ":pending"));

    /* Dropping the last reference to a handle with a pending write must run
       the close hook and free wbuf (ASan/LSan clean). */
    scrub_stack();
    for (int i = 0; i < 5; i++) {
        GC_gcollect();
        GC_invoke_finalizers();
    }
    server_wait_ok(s5);
    server_kill(s1);
    server_kill(s2);
    server_kill(s3);
    server_kill(s4);
    lisp_free(L);
}

/* net:connect :async #t returns a connecting handle immediately; net:wait
 * plus an operation step it to connected without blocking the caller. */
static void test_async_connect_plain(void)
{
    Server srv = server_start(handler_plain);
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_net(L, 0);
    define_int(L, "port", srv.port);

    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define t0 (current-time-ms)) "
        "  (define c (net:connect \"127.0.0.1\" port :async #t :timeout 5000)) "
        "  (define connect-ms (- (current-time-ms) t0)) "
        "  (define was-connecting (net:connecting? c)) "
        "  (define tries 0) "
        "  (let loop () "
        "    (when (and (net:connecting? c) (< tries 500)) "
        "      (net:wait (list c) 50) "
        "      (net:read c :max 10 :timeout 0) "
        "      (set! tries (+ tries 1)) "
        "      (loop))) "
        "  (define connected (not (net:connecting? c))) "
        "  (define w1 (net:write c \"PING\\n\" :timeout 2000)) "
        "  (define line1 (net:read-line c :timeout 2000)) "
        "  (define b1 (net:read c :max 3 :timeout 2000)) "
        "  (define b2 (net:read c :max 100 :timeout 2000)) "
        "  (define w2 (net:write c #u8(1 2 0 255 10) :timeout 2000)) "
        "  (define line2 (net:read-line c :timeout 2000)) "
        "  (define eof (net:read c :max 10 :timeout 2000)) "
        "  (net:close c) "
        "  (list was-connecting (< connect-ms 200) connected w1 line1 b2 "
        "        w2 line2 eof))");
    ASSERT_EQ(nth(out, 0), LISP_TRUE); /* connecting right after connect */
    ASSERT_EQ(nth(out, 1), LISP_TRUE); /* returned without dialing */
    ASSERT_EQ(nth(out, 2), LISP_TRUE); /* reached connected */
    ASSERT_EQ(LISP_INT_VAL(nth(out, 3)), 5);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 4)), "pong");
    LispObject *b2 = nth(out, 5);
    ASSERT_EQ(LISP_TYPE(b2), LISP_BYTEVECTOR);
    ASSERT_EQ(LISP_BYTEVECTOR_LEN(b2), 3);
    ASSERT_MEM_EQ(LISP_BYTEVECTOR_DATA(b2), "ail", 3);
    ASSERT_EQ(LISP_INT_VAL(nth(out, 6)), 5);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 7)), "ok");
    ASSERT_EQ(nth(out, 8), NIL);
    server_wait_ok(srv);
    lisp_free(L);
}

static int handler_ping_pong_once(int fd)
{
    char ping[5];
    if (read_exact(fd, ping, sizeof(ping)) != 0)
        return 1;
    if (memcmp(ping, "PING\n", 5) != 0)
        return 1;
    if (write_all(fd, "pong\n", 5) != 0)
        return 1;
    return drain_until_eof(fd);
}

/* net:step advances an async dial without reading or writing user data. */
static void test_net_step_loopback(void)
{
    Server srv = server_start(handler_ping_pong_once);
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_net(L, 0);
    define_int(L, "port", srv.port);

    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define c (net:connect \"127.0.0.1\" port :async #t :timeout 5000)) "
        "  (define s1 (net:step c)) "
        "  (let loop () "
        "    (when (net:connecting? c) "
        "      (net:wait (list c) 50) "
        "      (set! s1 (net:step c)) "
        "      (loop))) "
        "  (define s2 (net:step c)) "
        "  (define noop (net:step c)) "
        "  (net:write c \"PING\\n\" :timeout 2000) "
        "  (define line (net:read-line c :timeout 2000)) "
        "  (net:close c) "
        "  (define closed (condition-case e (net:step c) "
        "                  (network-error (error-data e)))) "
        "  (define nonconn (condition-case e (net:step 42) "
        "                   (type-error 'type))) "
        "  (list s1 s2 noop line closed nonconn))");
    ASSERT_EQ(nth(out, 0), lisp_make_keyword(L, ":connected"));
    ASSERT_EQ(nth(out, 1), lisp_make_keyword(L, ":connected"));
    ASSERT_EQ(nth(out, 2), lisp_make_keyword(L, ":connected"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 3)), "pong");
    ASSERT_EQ(nth(out, 4), lisp_make_keyword(L, ":closed"));
    ASSERT_EQ(nth(out, 5), lisp_intern(L, "type"));
    server_wait_ok(srv);
    lisp_free(L);
}

/* net:cancel on a connected handle: the handle stays open and ready, every
 * operation reports :cancelled, a second cancel is a no-op, and close frees
 * it like any other handle. */
static void test_net_cancel_connected(void)
{
    Server srv = server_start(handler_silent);
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_net(L, 0);
    define_int(L, "port", srv.port);

    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define c (net:connect \"127.0.0.1\" port :timeout 2000)) "
        "  (define c1 (net:cancel c)) "
        "  (define c2 (net:cancel c)) "
        "  (define connecting (net:connecting? c)) "
        "  (define woke (length (net:wait (list c) 0))) "
        "  (define rd (condition-case e (net:read c) "
        "               (network-error (error-data e)))) "
        "  (define rl (condition-case e (net:read-line c) "
        "               (network-error (error-data e)))) "
        "  (define wr (condition-case e (net:write c \"x\") "
        "               (network-error (error-data e)))) "
        "  (define st (condition-case e (net:start-tls c) "
        "               (network-error (error-data e)))) "
        "  (define closed (null? (net:close c))) "
        "  (define after (condition-case e (net:read c) "
        "                  (network-error (error-data e)))) "
        "  (list c1 c2 connecting woke rd rl wr st closed after))");
    ASSERT_EQ(nth(out, 0), NIL);
    ASSERT_EQ(nth(out, 1), NIL);
    ASSERT_EQ(nth(out, 2), NIL);
    ASSERT_EQ(LISP_INT_VAL(nth(out, 3)), 1);
    ASSERT_EQ(nth(out, 4), lisp_make_keyword(L, ":cancelled"));
    ASSERT_EQ(nth(out, 5), lisp_make_keyword(L, ":cancelled"));
    ASSERT_EQ(nth(out, 6), lisp_make_keyword(L, ":cancelled"));
    ASSERT_EQ(nth(out, 7), lisp_make_keyword(L, ":cancelled"));
    ASSERT_EQ(nth(out, 8), LISP_TRUE);
    ASSERT_EQ(nth(out, 9), lisp_make_keyword(L, ":closed"));
    server_kill(srv);
    lisp_free(L);
}

/* A failed async connect latches :socket on the handle; the handle is a
 * tombstone (operations report the error, cancel does not overwrite it)
 * until net:close. The refusal arrives asynchronously (one probe may still
 * report "in progress" after the first step), so step until it lands. */
static void test_async_connect_refused(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_net(L, 0);

    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define c (net:connect \"127.0.0.1\" 1 :async #t :timeout 10000)) "
        "  (define was-connecting (net:connecting? c)) "
        "  (define t0 (current-time-ms)) "
        "  (define kind nil) "
        "  (let loop () "
        "    (when (and (or (null? kind) (eq? kind 'timeout)) "
        "               (< (- (current-time-ms) t0) 6000)) "
        "      (net:wait (list c) 20) "
        "      (set! kind (condition-case e (net:read c :max 10 :timeout 0) "
        "                   (network-error (error-data e)))) "
        "      (loop))) "
        "  (define still (net:connecting? c)) "
        "  (define ready (length (net:wait (list c) 0))) "
        "  (define cancel (net:cancel c)) "
        "  (define again (condition-case e (net:read c) "
        "                  (network-error (error-data e)))) "
        "  (define closed (null? (net:close c))) "
        "  (list was-connecting kind still ready cancel again closed))");
    ASSERT_EQ(nth(out, 0), LISP_TRUE);
    ASSERT_EQ(nth(out, 1), lisp_make_keyword(L, ":socket"));
    ASSERT_EQ(nth(out, 2), NIL);
    ASSERT_EQ(LISP_INT_VAL(nth(out, 3)), 1);
    ASSERT_EQ(nth(out, 4), NIL); /* cancel is a no-op on a terminal handle */
    ASSERT_EQ(nth(out, 5), lisp_make_keyword(L, ":socket"));
    ASSERT_EQ(nth(out, 6), LISP_TRUE);
    lisp_free(L);
}

#if defined(DITTY_TLS_MBEDTLS)

/* A TLS handshake against a silent listener stays in the connecting state:
 * it can be cancelled (the handle wakes its waiter and reports :cancelled)
 * or left to its connect budget (:timeout), and it never holds another
 * handle in the same net:wait. */
static void test_async_connect_tls_pending_and_cancel(void)
{
    Server srv = server_start(handler_silent);
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_net(L, 0);
    define_int(L, "port", srv.port);

    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define c (net:connect \"127.0.0.1\" port :tls #t :async #t "
        "                        :timeout 5000)) "
        "  (define starts-connecting (net:connecting? c)) "
        "  (define tries 0) "
        "  (let loop () "
        "    (when (< tries 5) "
        "      (net:wait (list c) 20) "
        "      (net:read c :max 10 :timeout 0) "
        "      (set! tries (+ tries 1)) "
        "      (loop))) "
        "  (define still-connecting (net:connecting? c)) "
        "  (define cancelled (net:cancel c)) "
        "  (define now-connecting (net:connecting? c)) "
        "  (define woke (length (net:wait (list c) 0))) "
        "  (define rd (condition-case e (net:read c) "
        "               (network-error (error-data e)))) "
        "  (define wr (condition-case e (net:write c \"x\") "
        "               (network-error (error-data e)))) "
        "  (define st (condition-case e (net:start-tls c) "
        "               (network-error (error-data e)))) "
        "  (define cancel2 (net:cancel c)) "
        "  (net:close c) "
        "  (define after-close (condition-case e (net:cancel c) "
        "                        (network-error (error-data e)))) "
        "  (define q-after-close (net:connecting? c)) "
        "  (list starts-connecting still-connecting cancelled now-connecting "
        "        woke rd wr st cancel2 after-close q-after-close))");
    ASSERT_EQ(nth(out, 0), LISP_TRUE);
    ASSERT_EQ(nth(out, 1), LISP_TRUE); /* handshake still pending */
    ASSERT_EQ(nth(out, 2), NIL);
    ASSERT_EQ(nth(out, 3), NIL);
    ASSERT_EQ(LISP_INT_VAL(nth(out, 4)), 1);
    ASSERT_EQ(nth(out, 5), lisp_make_keyword(L, ":cancelled"));
    ASSERT_EQ(nth(out, 6), lisp_make_keyword(L, ":cancelled"));
    ASSERT_EQ(nth(out, 7), lisp_make_keyword(L, ":cancelled"));
    ASSERT_EQ(nth(out, 8), NIL);
    ASSERT_EQ(nth(out, 9), lisp_make_keyword(L, ":closed"));
    ASSERT_EQ(nth(out, 10), NIL);
    server_kill(srv);

    /* The connect budget expires on its own: net:wait wakes when the
     * deadline is due and the next step reports :timeout. */
    srv = server_start(handler_silent);
    define_int(L, "port", srv.port);
    out = eval_ok(
        L,
        "(progn "
        "  (define c (net:connect \"127.0.0.1\" port :tls #t :async #t "
        "                        :timeout 150)) "
        "  (define t0 (current-time-ms)) "
        "  (define kind nil) "
        "  (define tries 0) "
        "  (let loop () "
        "    (when (and (or (null? kind) (eq? kind 'timeout)) (< tries 200)) "
        "      (net:wait (list c) 50) "
        "      (set! kind (condition-case e (net:read c :timeout 0) "
        "                   (network-error (error-data e)))) "
        "      (set! tries (+ tries 1)) "
        "      (loop))) "
        "  (define waited (- (current-time-ms) t0)) "
        "  (define connecting (net:connecting? c)) "
        "  (define kind2 (condition-case e (net:read c) "
        "                  (network-error (error-data e)))) "
        "  (net:close c) "
        "  (list kind (< waited 1500) connecting kind2))");
    ASSERT_EQ(nth(out, 0), lisp_make_keyword(L, ":timeout"));
    ASSERT_EQ(nth(out, 1), LISP_TRUE);
    ASSERT_EQ(nth(out, 2), NIL);
    ASSERT_EQ(nth(out, 3), lisp_make_keyword(L, ":timeout"));
    server_kill(srv);
    lisp_free(L);
}

/* Acceptance: one stalled TLS handshake in a net:wait list must not delay a
 * healthy async connect in the same list. */
static void test_net_wait_stalled_handshake_does_not_block(void)
{
    Server silent = server_start(handler_silent);
    Server plain = server_start(handler_plain);
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_net(L, 0);
    define_int(L, "slow-port", silent.port);
    define_int(L, "fast-port", plain.port);

    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define h1 (net:connect \"127.0.0.1\" slow-port :tls #t :async #t)) "
        "  (define h2 (net:connect \"127.0.0.1\" fast-port :async #t "
        "                          :timeout 5000)) "
        "  (define t0 (current-time-ms)) "
        "  (define connected nil) "
        "  (define tries 0) "
        "  (let loop () "
        "    (when (and (not connected) (< tries 50)) "
        "      (net:wait (list h1 h2) 100) "
        "      (net:read h2 :max 10 :timeout 0) "
        "      (set! connected (not (net:connecting? h2))) "
        "      (set! tries (+ tries 1)) "
        "      (loop))) "
        "  (define elapsed (- (current-time-ms) t0)) "
        "  (define h1-still (net:connecting? h1)) "
        "  (define w1 (net:write h2 \"PING\\n\" :timeout 2000)) "
        "  (define line1 (net:read-line h2 :timeout 2000)) "
        "  (define b1 (net:read h2 :max 3 :timeout 2000)) "
        "  (define b2 (net:read h2 :max 100 :timeout 2000)) "
        "  (define w2 (net:write h2 #u8(1 2 0 255 10) :timeout 2000)) "
        "  (define line2 (net:read-line h2 :timeout 2000)) "
        "  (define eof (net:read h2 :max 10 :timeout 2000)) "
        "  (net:close h1) "
        "  (net:close h2) "
        "  (list connected (< elapsed 1000) h1-still line1 line2 eof))");
    ASSERT_EQ(nth(out, 0), LISP_TRUE);
    ASSERT_EQ(nth(out, 1), LISP_TRUE);
    ASSERT_EQ(nth(out, 2), LISP_TRUE);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 3)), "pong");
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 4)), "ok");
    ASSERT_EQ(nth(out, 5), NIL);
    server_kill(silent);
    server_wait_ok(plain);
    lisp_free(L);
}

#endif /* DITTY_TLS_MBEDTLS */

static int handler_inject_leftover(int fd)
{
    const char *msg = "line\r\nLEFT";
    if (write_all(fd, msg, strlen(msg)) != 0)
        return 1;
    char buf[64];
    while (recv(fd, buf, sizeof(buf), 0) > 0) {
    }
    return 0;
}

static int handler_inject_socket(int fd)
{
    const char *msg = "INJECT\r\n";
    if (write_all(fd, msg, strlen(msg)) != 0)
        return 1;
    char buf[64];
    while (recv(fd, buf, sizeof(buf), 0) > 0) {
    }
    return 0;
}

static void test_starttls_injection_guards(void)
{
    /* Plaintext still in the connection's shared read buffer. */
    Server srv = server_start(handler_inject_leftover);
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_net(L, 0);
    lisp_register_os(L);
    define_int(L, "port", srv.port);
    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define c (net:connect \"127.0.0.1\" port :timeout 2000)) "
        "  (define line (net:read-line c :timeout 2000)) "
        "  (define kind (condition-case e (net:start-tls c :timeout 500) "
        "                 (network-error (error-data e)))) "
        "  (net:close c) "
        "  (list line kind))");
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 0)), "line");
    /* Without a TLS backend, start-tls reports :tls before inspecting buffers. */
    const char *guard_kind = ditty_tls_backend() ? ":protocol" : ":tls";
    ASSERT_EQ(nth(out, 1), lisp_make_keyword(L, guard_kind));
    server_kill(srv);

    /* Plaintext arrived but is still pending in the socket. */
    srv = server_start(handler_inject_socket);
    define_int(L, "port", srv.port);
    out = eval_ok(
        L,
        "(progn "
        "  (define c2 (net:connect \"127.0.0.1\" port :timeout 2000)) "
        "  (os:sleep 100) "
        "  (define kind2 (condition-case e (net:start-tls c2 :timeout 500) "
        "                  (network-error (error-data e)))) "
        "  (net:close c2) "
        "  kind2)");
    ASSERT_EQ(out, lisp_make_keyword(L, guard_kind));
    server_kill(srv);

    lisp_free(L);
}

/* ---- Local TLS server (mbedTLS builds) ---- */

#if defined(DITTY_TLS_MBEDTLS)
#include <mbedtls/version.h>
#if MBEDTLS_VERSION_NUMBER < 0x04000000
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#endif
#include <mbedtls/net_sockets.h>
#include <mbedtls/pk.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <psa/crypto.h>

typedef struct TlsServer
{
    pid_t pid;
    int port;
} TlsServer;

static TlsServer tls_server_start(const char *cert, const char *key,
                                  const char *reply)
{
    int port = 0;
    int lfd = listen_loopback(&port);
    pid_t pid = fork();
    ASSERT_TRUE(pid >= 0);
    if (pid == 0) {
        signal(SIGPIPE, SIG_IGN);
        alarm(10);
        int cfd = accept(lfd, NULL, NULL);
        if (cfd < 0) {
            close(lfd);
            _exit(2);
        }
        int ok = 0;
        mbedtls_ssl_context ssl;
        mbedtls_ssl_config conf;
        mbedtls_x509_crt srvcert;
        mbedtls_pk_context pkey;
#if MBEDTLS_VERSION_NUMBER < 0x04000000
        mbedtls_entropy_context entropy;
        mbedtls_ctr_drbg_context drbg;
#endif
        mbedtls_ssl_init(&ssl);
        mbedtls_ssl_config_init(&conf);
        mbedtls_x509_crt_init(&srvcert);
        mbedtls_pk_init(&pkey);
        int ret = psa_crypto_init() == PSA_SUCCESS ? 0 : -1;
#if MBEDTLS_VERSION_NUMBER < 0x04000000
        mbedtls_entropy_init(&entropy);
        mbedtls_ctr_drbg_init(&drbg);
        if (ret == 0)
            ret = mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &entropy,
                                        (const unsigned char *)"net-test", 8);
#endif
        if (ret == 0)
            ret = mbedtls_x509_crt_parse_file(&srvcert, cert);
        if (ret == 0) {
#if MBEDTLS_VERSION_NUMBER >= 0x03000000 && MBEDTLS_VERSION_NUMBER < 0x04000000
            ret = mbedtls_pk_parse_keyfile(&pkey, key, NULL,
                                           mbedtls_ctr_drbg_random, &drbg);
#else
            ret = mbedtls_pk_parse_keyfile(&pkey, key, NULL);
#endif
        }
        if (ret == 0)
            ret = mbedtls_ssl_config_defaults(
                &conf, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_STREAM,
                MBEDTLS_SSL_PRESET_DEFAULT);
        if (ret == 0) {
#if MBEDTLS_VERSION_NUMBER < 0x04000000
            mbedtls_ssl_conf_rng(&conf, mbedtls_ctr_drbg_random, &drbg);
#endif
            ret = mbedtls_ssl_conf_own_cert(&conf, &srvcert, &pkey);
        }
        if (ret == 0)
            ret = mbedtls_ssl_setup(&ssl, &conf);
        mbedtls_net_context net;
        net.fd = cfd;
        if (ret == 0)
            mbedtls_ssl_set_bio(&ssl, &net, mbedtls_net_send,
                                mbedtls_net_recv, NULL);
        while (ret == 0) {
            ret = mbedtls_ssl_handshake(&ssl);
            if (ret != MBEDTLS_ERR_SSL_WANT_READ &&
                ret != MBEDTLS_ERR_SSL_WANT_WRITE)
                break;
        }
        if (ret == 0) {
            size_t len = strlen(reply);
            size_t off = 0;
            while (off < len) {
                int w = mbedtls_ssl_write(
                    &ssl, (const unsigned char *)reply + off, len - off);
                if (w <= 0)
                    break;
                off += (size_t)w;
            }
            ok = off == len;
            (void)mbedtls_ssl_close_notify(&ssl);
        }
        mbedtls_ssl_free(&ssl);
        mbedtls_ssl_config_free(&conf);
        mbedtls_x509_crt_free(&srvcert);
        mbedtls_pk_free(&pkey);
#if MBEDTLS_VERSION_NUMBER < 0x04000000
        mbedtls_ctr_drbg_free(&drbg);
        mbedtls_entropy_free(&entropy);
#endif
        close(cfd);
        close(lfd);
        _exit(ok ? 0 : 1);
    }
    close(lfd);
    TlsServer s = { pid, port };
    return s;
}

static void tls_server_wait_ok(TlsServer s)
{
    int st = 0;
    waitpid(s.pid, &st, 0);
    ASSERT_TRUE(WIFEXITED(st) && WEXITSTATUS(st) == 0);
}

static void tls_server_kill(TlsServer s)
{
    kill(s.pid, SIGTERM);
    int st = 0;
    waitpid(s.pid, &st, 0);
}

/* TLS server for cooperative writes: handshake, pause (so the client's big
 * write fills the send window and reports :pending), then drain the payload
 * and reply "ok\n". */
static TlsServer tls_drain_server_start(const char *cert, const char *key)
{
    int port = 0;
    int lfd = listen_loopback(&port);
    pid_t pid = fork();
    ASSERT_TRUE(pid >= 0);
    if (pid == 0) {
        signal(SIGPIPE, SIG_IGN);
        alarm(10);
        int cfd = accept(lfd, NULL, NULL);
        if (cfd < 0) {
            close(lfd);
            _exit(2);
        }
        int ok = 0;
        mbedtls_ssl_context ssl;
        mbedtls_ssl_config conf;
        mbedtls_x509_crt srvcert;
        mbedtls_pk_context pkey;
#if MBEDTLS_VERSION_NUMBER < 0x04000000
        mbedtls_entropy_context entropy;
        mbedtls_ctr_drbg_context drbg;
#endif
        mbedtls_ssl_init(&ssl);
        mbedtls_ssl_config_init(&conf);
        mbedtls_x509_crt_init(&srvcert);
        mbedtls_pk_init(&pkey);
        int ret = psa_crypto_init() == PSA_SUCCESS ? 0 : -1;
#if MBEDTLS_VERSION_NUMBER < 0x04000000
        mbedtls_entropy_init(&entropy);
        mbedtls_ctr_drbg_init(&drbg);
        if (ret == 0)
            ret = mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &entropy,
                                        (const unsigned char *)"net-test", 8);
#endif
        if (ret == 0)
            ret = mbedtls_x509_crt_parse_file(&srvcert, cert);
        if (ret == 0) {
#if MBEDTLS_VERSION_NUMBER >= 0x03000000 && MBEDTLS_VERSION_NUMBER < 0x04000000
            ret = mbedtls_pk_parse_keyfile(&pkey, key, NULL,
                                           mbedtls_ctr_drbg_random, &drbg);
#else
            ret = mbedtls_pk_parse_keyfile(&pkey, key, NULL);
#endif
        }
        if (ret == 0)
            ret = mbedtls_ssl_config_defaults(
                &conf, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_STREAM,
                MBEDTLS_SSL_PRESET_DEFAULT);
        if (ret == 0) {
#if MBEDTLS_VERSION_NUMBER < 0x04000000
            mbedtls_ssl_conf_rng(&conf, mbedtls_ctr_drbg_random, &drbg);
#endif
            ret = mbedtls_ssl_conf_own_cert(&conf, &srvcert, &pkey);
        }
        if (ret == 0)
            ret = mbedtls_ssl_setup(&ssl, &conf);
        mbedtls_net_context net;
        net.fd = cfd;
        if (ret == 0)
            mbedtls_ssl_set_bio(&ssl, &net, mbedtls_net_send,
                                mbedtls_net_recv, NULL);
        while (ret == 0) {
            ret = mbedtls_ssl_handshake(&ssl);
            if (ret != MBEDTLS_ERR_SSL_WANT_READ &&
                ret != MBEDTLS_ERR_SSL_WANT_WRITE)
                break;
        }
        if (ret == 0) {
            usleep(250000);
            size_t left = STEP_BIG_LEN;
            unsigned char buf[4096];
            while (left > 0) {
                size_t want = left < sizeof(buf) ? left : sizeof(buf);
                int r = mbedtls_ssl_read(&ssl, buf, want);
                if (r == MBEDTLS_ERR_SSL_WANT_READ ||
                    r == MBEDTLS_ERR_SSL_WANT_WRITE)
                    continue;
                if (r <= 0)
                    break;
                left -= (size_t)r;
            }
            if (left == 0) {
                static const char reply[] = "ok\n";
                size_t off = 0;
                while (off < sizeof(reply) - 1) {
                    int w = mbedtls_ssl_write(
                        &ssl,
                        (const unsigned char *)reply + off,
                        sizeof(reply) - 1 - off);
                    if (w == MBEDTLS_ERR_SSL_WANT_READ ||
                        w == MBEDTLS_ERR_SSL_WANT_WRITE)
                        continue;
                    if (w <= 0)
                        break;
                    off += (size_t)w;
                }
                ok = off == sizeof(reply) - 1;
                (void)mbedtls_ssl_close_notify(&ssl);
            }
        }
        mbedtls_ssl_free(&ssl);
        mbedtls_ssl_config_free(&conf);
        mbedtls_x509_crt_free(&srvcert);
        mbedtls_pk_free(&pkey);
#if MBEDTLS_VERSION_NUMBER < 0x04000000
        mbedtls_ctr_drbg_free(&drbg);
        mbedtls_entropy_free(&entropy);
#endif
        close(cfd);
        close(lfd);
        _exit(ok ? 0 : 1);
    }
    close(lfd);
    TlsServer s = { pid, port };
    return s;
}

static char *load_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    ASSERT_NOT_NULL(f);
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    ASSERT_TRUE(n > 0);
    char *buf = malloc((size_t)n + 1);
    ASSERT_NOT_NULL(buf);
    size_t got = fread(buf, 1, (size_t)n, f);
    fclose(f);
    buf[got] = '\0';
    return buf;
}

static void test_net_tls_connect_and_starttls(void)
{
    char cert[512], key[512];
    snprintf(cert, sizeof(cert), "%s/tests/fixtures/http_test_cert.pem",
             DITTY_TEST_SRCDIR);
    snprintf(key, sizeof(key), "%s/tests/fixtures/http_test_key.pem",
             DITTY_TEST_SRCDIR);
    char *pem = load_file(cert);

    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_net(L, 0);

    /* Direct TLS connect with in-memory :ca PEM text. */
    TlsServer srv = tls_server_start(cert, key, "secure\r\n");
    define_int(L, "port", srv.port);
    define_string(L, "ca-pem", pem);
    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define c (net:connect \"localhost\" port :tls #t :ca ca-pem "
        "                        :timeout 5000)) "
        "  (define rw (net:wait (list c) 5000)) "
        "  (define rw-ok (and (= (length rw) 1) (eq? (car rw) c))) "
        "  (define line (net:read-line c :timeout 5000)) "
        "  (define eof (net:read c :max 10 :timeout 2000)) "
        "  (net:close c) "
        "  (list rw-ok line eof))");
    ASSERT_EQ(nth(out, 0), LISP_TRUE);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 1)), "secure");
    ASSERT_EQ(nth(out, 2), NIL);
    tls_server_wait_ok(srv);

    /* Without :ca the self-signed certificate is refused. */
    srv = tls_server_start(cert, key, "nope\r\n");
    define_int(L, "port", srv.port);
    out = eval_ok(
        L,
        "(condition-case e "
        "  (net:connect \"localhost\" port :tls #t :timeout 5000) "
        "  (network-error (error-data e)))");
    ASSERT_EQ(out, lisp_make_keyword(L, ":tls"));
    tls_server_kill(srv);

    /* STARTTLS upgrade on a plain connection. */
    srv = tls_server_start(cert, key, "upgraded\r\n");
    define_int(L, "port", srv.port);
    out = eval_ok(
        L,
        "(progn "
        "  (define s (net:connect \"localhost\" port :timeout 5000)) "
        "  (net:start-tls s :ca ca-pem :timeout 5000) "
        "  (define rw (net:wait (list s) 5000)) "
        "  (define rw-ok (and (= (length rw) 1) (eq? (car rw) s))) "
        "  (define line (net:read-line s :timeout 5000)) "
        "  (define eof (net:read s :max 10 :timeout 2000)) "
        "  (net:close s) "
        "  (list rw-ok line eof))");
    ASSERT_EQ(nth(out, 0), LISP_TRUE);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 1)), "upgraded");
    ASSERT_EQ(nth(out, 2), NIL);
    tls_server_wait_ok(srv);

    /* Non-blocking STARTTLS: :async returns a handshaking handle that
     * net:wait plus an operation step to connected. */
    srv = tls_server_start(cert, key, "upgraded\r\n");
    define_int(L, "port", srv.port);
    out = eval_ok(
        L,
        "(progn "
        "  (define a (net:connect \"localhost\" port :timeout 5000)) "
        "  (net:start-tls a :ca ca-pem :async #t :timeout 5000) "
        "  (define connecting (net:connecting? a)) "
        "  (define got nil) "
        "  (let loop ((tries 0)) "
        "    (when (and (null? got) (< tries 200)) "
        "      (net:wait (list a) 50) "
        "      (let ((r (net:read-line a :timeout 0))) "
        "        (if (eq? r 'timeout) (loop (+ tries 1)) (set! got r))))) "
        "  (define now-connecting (net:connecting? a)) "
        "  (define eof (net:read a :max 10 :timeout 2000)) "
        "  (net:close a) "
        "  (list connecting got now-connecting eof))");
    ASSERT_EQ(nth(out, 0), LISP_TRUE);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 1)), "upgraded");
    ASSERT_EQ(nth(out, 2), NIL);
    ASSERT_EQ(nth(out, 3), NIL);
    tls_server_wait_ok(srv);

    free(pem);
    lisp_free(L);
}

static void test_write_step_tls(void)
{
    char cert[512], key[512];
    snprintf(cert, sizeof(cert), "%s/tests/fixtures/http_test_cert.pem",
             DITTY_TEST_SRCDIR);
    snprintf(key, sizeof(key), "%s/tests/fixtures/http_test_key.pem",
             DITTY_TEST_SRCDIR);
    char *pem = load_file(cert);

    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_net(L, 0);
    define_string(L, "ca-pem", pem);

    /* A small cooperative write over an established TLS connection. */
    TlsServer srv = tls_server_start(cert, key, "secure\r\n");
    define_int(L, "port", srv.port);
    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define c (net:connect \"localhost\" port :tls #t :ca ca-pem "
        "                        :timeout 5000)) "
        "  (define w (net:write-step c \"hello\" :timeout 5000)) "
        "  (define line (net:read-line c :timeout 5000)) "
        "  (net:close c) "
        "  (list w line))");
    ASSERT_EQ(nth(out, 0), lisp_make_integer(5));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 1)), "secure");
    tls_server_wait_ok(srv);

    /* A large TLS write fills the send window, returns :pending (TLS
       WANT_WRITE/WANT_READ retries keep the same buffer), and completes on a
       later continuation after the peer drains. */
    TlsServer drain = tls_drain_server_start(cert, key);
    define_int(L, "dport", drain.port);
    out = eval_ok(
        L,
        "(progn "
        "  (define c (net:connect \"localhost\" dport :tls #t :ca ca-pem "
        "                        :timeout 5000)) "
        "  (define big (make-bytevector 16777216)) "
        "  (define first (net:write-step c big :timeout 5000)) "
        "  (define final "
        "    (let loop ((r first) (tries 0)) "
        "      (cond ((not (eq? r :pending)) r) "
        "            ((>= tries 200) 'stuck) "
        "            (#t (net:wait (list c) 100) "
        "                (loop (net:write-step c) (+ tries 1)))))) "
        "  (define line (net:read-line c :timeout 5000)) "
        "  (net:close c) "
        "  (list first final line))");
    ASSERT_EQ(nth(out, 0), lisp_make_keyword(L, ":pending"));
    ASSERT_EQ(LISP_INT_VAL(nth(out, 1)), STEP_BIG_LEN);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 2)), "ok");
    tls_server_wait_ok(drain);

    /* A TLS handshake that stalls leaves a pending write; the write deadline
       closes the connection with the blocking net:write timeout message. */
    Server silent = server_start(handler_silent);
    define_int(L, "hport", silent.port);
    out = eval_ok(
        L,
        "(progn "
        "  (define c (net:connect \"127.0.0.1\" hport :tls #t :async #t "
        "                        :timeout 0)) "
        "  (define first (net:write-step c \"hi\" :timeout 100)) "
        "  (define t0 (current-time-ms)) "
        "  (define ready (net:wait (list c) 500)) "
        "  (define err "
        "    (let loop () "
        "      (let ((r (condition-case e (net:write-step c) "
        "                 (network-error (list (error-data e) "
        "                                      (error-message e)))))) "
        "        (if (and (eq? r :pending) "
        "                 (< (- (current-time-ms) t0) 2000)) "
        "          (progn (net:wait (list c) 20) (loop)) "
        "          r)))) "
        "  (define elapsed (- (current-time-ms) t0)) "
        "  (define closed (condition-case e (net:write-step c \"x\") "
        "                  (network-error (error-data e)))) "
        "  (list first (and (= (length ready) 1) (eq? (car ready) c)) "
        "        elapsed err closed))");
    ASSERT_EQ(nth(out, 0), lisp_make_keyword(L, ":pending"));
    ASSERT_EQ(nth(out, 1), LISP_TRUE);
    ASSERT_TRUE(LISP_INT_VAL(nth(out, 2)) >= 50);
    ASSERT_TRUE(LISP_INT_VAL(nth(out, 2)) < 1000);
    LispObject *err = nth(out, 3);
    ASSERT_EQ(nth(err, 0), lisp_make_keyword(L, ":timeout"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(err, 1)),
                  "net:write timed out after 100 ms; connection closed");
    ASSERT_EQ(nth(out, 4), lisp_make_keyword(L, ":closed"));
    server_kill(silent);

    free(pem);
    lisp_free(L);
}
#endif /* DITTY_TLS_MBEDTLS */

#endif /* !_WIN32 */

int main(void)
{
    printf("test_net:\n");
    RUN_TEST(test_handle_close_and_free);
    RUN_TEST(test_handle_gc_finalizer_closes);
    RUN_TEST(test_net_closed_handle_signals);
    RUN_TEST(test_net_wait_validation);
    RUN_TEST(test_net_grant_and_tls_config);
    RUN_TEST(test_terminal_loop_resignals_interrupt);
#ifndef _WIN32
    RUN_TEST(test_plain_loopback);
    RUN_TEST(test_connection_gc_finalizer);
    RUN_TEST(test_read_timeouts);
    RUN_TEST(test_interrupt_raises_from_read);
    RUN_TEST(test_write_step_validation);
    RUN_TEST(test_write_step_small_and_pending);
    RUN_TEST(test_write_step_timeout_and_close);
    RUN_TEST(test_write_step_socket_error);
    RUN_TEST(test_write_step_connect_parity);
    RUN_TEST(test_write_step_cancel_and_interrupt);
    RUN_TEST(test_async_connect_plain);
    RUN_TEST(test_net_step_loopback);
    RUN_TEST(test_net_cancel_connected);
    RUN_TEST(test_async_connect_refused);
    RUN_TEST(test_starttls_injection_guards);
    RUN_TEST(test_net_wait_two_connections);
    RUN_TEST(test_terminal_loop_key_during_slow_response);
#if defined(DITTY_TLS_MBEDTLS)
    RUN_TEST(test_async_connect_tls_pending_and_cancel);
    RUN_TEST(test_net_wait_stalled_handshake_does_not_block);
#endif
#if defined(DITTY_TLS_MBEDTLS)
    RUN_TEST(test_net_tls_connect_and_starttls);
    RUN_TEST(test_write_step_tls);
#endif
#endif
    TEST_SUMMARY();
}
