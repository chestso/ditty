/* test_async_io.c - Stage 3 scheduler waits, waitable-handle awaits, the
 * async-io wrappers and the §5 fiber app.
 *
 * Cross-platform tests use a fake pollable handle created through the public
 * lisp_make_handle_poll API and driven by test builtins, plus a fake Lisp
 * clock. Loopback TCP/HTTP/TLS tests are POSIX-only, like test_net.c and
 * test_http_lisp.c.
 */

#include "flare_testkit.h"

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "../include/lisp.h"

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
#include <strings.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

/* ---------------------------------------------------------------- */
/* Shared helpers                                                   */
/* ---------------------------------------------------------------- */

static LispObject *eval_ok(Lisp *L, const char *code)
{
    LispObject *out = NULL;
    LispStatus st = lisp_try_eval_string(L, code, &out);
    if (st != LISP_OK) {
        fprintf(stderr, "  FAIL: eval failed (%s): %s\n", code,
                lisp_error_report(out));
        abort();
    }
    return out;
}

static void assert_clean(Lisp *L)
{
    ASSERT_NULL(L->machine);
    ASSERT_NULL(L->call_stack);
    ASSERT_EQ(L->call_stack_depth, 0);
    ASSERT_NULL(L->eval_frame);
    ASSERT_NULL(L->macro_expansion);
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
/* Fake waitable handle and test builtins                           */
/* ---------------------------------------------------------------- */

typedef struct FakeWait
{
    int ready;
    int wait_ms;
} FakeWait;

static long g_fake_close_calls;

static int fake_poll_ready(void *ptr)
{
    FakeWait *st = ptr;
    return st && st->ready ? 1 : 0;
}

static intptr_t fake_poll_source(void *ptr, unsigned *interest)
{
    (void)ptr;
    if (interest)
        *interest = 0;
    return -1;
}

static int fake_poll_wait_ms(void *ptr)
{
    FakeWait *st = ptr;
    return st ? st->wait_ms : -1;
}

static const LispHandlePoll fake_poll = {
    fake_poll_ready,
    fake_poll_source,
    fake_poll_wait_ms,
};

static void fake_close(void *ptr)
{
    (void)ptr;
    g_fake_close_calls++;
}

static long long g_test_clock_ms = 1000;

static LispObject *builtin_test_make_wait_handle(Lisp *L, LispObject *args,
                                                 Environment *env)
{
    (void)env;
    int wait_ms = -1;
    if (args != NIL && LISP_TYPE(lisp_car(args)) == LISP_INTEGER)
        wait_ms = (int)LISP_INT_VAL(lisp_car(args));
    FakeWait *st = GC_malloc(sizeof(FakeWait));
    st->ready = 0;
    st->wait_ms = wait_ms;
    return lisp_make_handle_poll(L, "test-wait", st, fake_close, &fake_poll);
}

static LispObject *builtin_test_make_plain_handle(Lisp *L, LispObject *args,
                                                  Environment *env)
{
    (void)args;
    (void)env;
    int *p = GC_malloc(sizeof(int));
    *p = 1;
    return lisp_make_handle(L, "test-plain", p, NULL);
}

static FakeWait *fake_from_handle(LispObject *h)
{
    if (h == NULL || LISP_TYPE(h) != LISP_HANDLE)
        return NULL;
    return (FakeWait *)LISP_HANDLE_PTR(h);
}

static LispObject *builtin_test_fake_ready(Lisp *L, LispObject *args,
                                           Environment *env)
{
    (void)L;
    (void)env;
    if (args == NIL || lisp_cdr(args) == NIL)
        return NIL;
    LispObject *h = lisp_car(args);
    FakeWait *st = fake_from_handle(h);
    if (st)
        st->ready = lisp_is_truthy(lisp_car(lisp_cdr(args)));
    return h;
}

static LispObject *builtin_test_fake_wait_ms(Lisp *L, LispObject *args,
                                             Environment *env)
{
    (void)L;
    (void)env;
    if (args == NIL || lisp_cdr(args) == NIL)
        return NIL;
    LispObject *h = lisp_car(args);
    FakeWait *st = fake_from_handle(h);
    if (st && LISP_TYPE(lisp_car(lisp_cdr(args))) == LISP_INTEGER)
        st->wait_ms = (int)LISP_INT_VAL(lisp_car(lisp_cdr(args)));
    return h;
}

static LispObject *builtin_test_fake_close(Lisp *L, LispObject *args,
                                           Environment *env)
{
    (void)L;
    (void)env;
    if (args != NIL)
        lisp_handle_close(lisp_car(args));
    return NIL;
}

static LispObject *builtin_test_fake_close_count(Lisp *L, LispObject *args,
                                                 Environment *env)
{
    (void)args;
    (void)env;
    return lisp_make_integer(g_fake_close_calls);
}

static LispObject *builtin_test_clock(Lisp *L, LispObject *args,
                                      Environment *env)
{
    (void)args;
    (void)env;
    return lisp_make_integer(g_test_clock_ms);
}

static LispObject *builtin_test_advance_clock(Lisp *L, LispObject *args,
                                              Environment *env)
{
    (void)env;
    if (args != NIL && LISP_TYPE(lisp_car(args)) == LISP_INTEGER)
        g_test_clock_ms += LISP_INT_VAL(lisp_car(args));
    return lisp_make_integer(g_test_clock_ms);
}

static LispObject *builtin_test_trigger_interrupt(Lisp *L, LispObject *args,
                                                  Environment *env)
{
    (void)args;
    (void)env;
    lisp_interrupt(L);
    return NIL;
}

static LispObject *builtin_test_nested_eval(Lisp *L, LispObject *args,
                                            Environment *env)
{
    LispObject *expr = lisp_car(args);
    return lisp_eval(L, expr, env);
}

static void define_builtins(Lisp *L)
{
    env_define_local(lisp_env(L),
                     LISP_SYM_VAL(lisp_intern(L, "test-make-wait-handle")),
                     lisp_make_builtin(builtin_test_make_wait_handle,
                                       "test-make-wait-handle"),
                     NULL);
    env_define_local(lisp_env(L),
                     LISP_SYM_VAL(lisp_intern(L, "test-make-plain-handle")),
                     lisp_make_builtin(builtin_test_make_plain_handle,
                                       "test-make-plain-handle"),
                     NULL);
    env_define_local(lisp_env(L), LISP_SYM_VAL(lisp_intern(L, "test-fake-ready!")),
                     lisp_make_builtin(builtin_test_fake_ready, "test-fake-ready!"),
                     NULL);
    env_define_local(lisp_env(L),
                     LISP_SYM_VAL(lisp_intern(L, "test-fake-wait-ms!")),
                     lisp_make_builtin(builtin_test_fake_wait_ms,
                                       "test-fake-wait-ms!"),
                     NULL);
    env_define_local(lisp_env(L), LISP_SYM_VAL(lisp_intern(L, "test-fake-close!")),
                     lisp_make_builtin(builtin_test_fake_close, "test-fake-close!"),
                     NULL);
    env_define_local(lisp_env(L),
                     LISP_SYM_VAL(lisp_intern(L, "test-fake-close-count")),
                     lisp_make_builtin(builtin_test_fake_close_count,
                                       "test-fake-close-count"),
                     NULL);
    env_define_local(lisp_env(L), LISP_SYM_VAL(lisp_intern(L, "test-clock")),
                     lisp_make_builtin(builtin_test_clock, "test-clock"), NULL);
    env_define_local(lisp_env(L), LISP_SYM_VAL(lisp_intern(L, "test-advance-clock")),
                     lisp_make_builtin(builtin_test_advance_clock,
                                       "test-advance-clock"),
                     NULL);
    env_define_local(lisp_env(L),
                     LISP_SYM_VAL(lisp_intern(L, "test-trigger-interrupt")),
                     lisp_make_builtin(builtin_test_trigger_interrupt,
                                       "test-trigger-interrupt"),
                     NULL);
    env_define_local(lisp_env(L), LISP_SYM_VAL(lisp_intern(L, "test-nested-eval")),
                     lisp_make_builtin(builtin_test_nested_eval,
                                       "test-nested-eval"),
                     NULL);
}

#define LOAD_ASYNC_IO                              \
    "(progn (require 'async) (require 'async-io) " \
    "(use-package 'async) (use-package 'async-io))"

static void setup_lisp(Lisp *L)
{
    const char *dirs[] = { DITTY_TEST_SRCDIR "/lisp" };
    lisp_set_load_path(L, dirs, 1);
    define_builtins(L);
    eval_ok(L, LOAD_ASYNC_IO);
}

static void setup_net_lisp(Lisp *L)
{
    lisp_register_net(L, 0);
    setup_lisp(L);
}

static void setup_http_lisp(Lisp *L)
{
    lisp_register_http(L, 0);
    setup_lisp(L);
}

static void setup_full_lisp(Lisp *L)
{
    lisp_register_net(L, 0);
    lisp_register_http(L, 0);
    lisp_register_tty(L);
    setup_lisp(L);
}

static void use_fake_clock(Lisp *L)
{
    g_test_clock_ms = 1000;
    eval_ok(L, "(set! async::*clock* test-clock)");
}

static void assert_ops_empty(Lisp *L)
{
    LispObject *out = eval_ok(L, "(length async::*ops*)");
    ASSERT_EQ(LISP_TYPE(out), LISP_INTEGER);
    ASSERT_EQ(LISP_INT_VAL(out), 0);
}

/* ---------------------------------------------------------------- */
/* Grants and load independence                                     */
/* ---------------------------------------------------------------- */

static void test_grants_and_load_independence(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    setup_lisp(L);

    ASSERT_EQ(eval_ok(L, "(provided? 'async)"), LISP_TRUE);
    ASSERT_EQ(eval_ok(L, "(provided? 'async-io)"), LISP_TRUE);
    ASSERT_EQ(eval_ok(L, "(bound? 'net:wait)"), NIL);
    ASSERT_EQ(eval_ok(L, "(bound? 'net:step)"), NIL);
    ASSERT_EQ(eval_ok(L, "(bound? 'net:write-step)"), NIL);
    ASSERT_EQ(eval_ok(L, "(bound? 'http:read)"), NIL);
    ASSERT_EQ(eval_ok(L, "(bound? 'http:request)"), NIL);
    ASSERT_EQ(eval_ok(L, "(bound? 'http:step)"), NIL);
    ASSERT_EQ(eval_ok(L, "(bound? 'tty:wait)"), NIL);
    ASSERT_EQ(eval_ok(L, "(bound? 'async-io:http-read)"), LISP_TRUE);
    ASSERT_EQ(eval_ok(L, "(bound? 'async-io:http-request)"), LISP_TRUE);
    assert_clean(L);

    static const char *const cases[] = {
        "(async-io:http-request)",
        "(async-io:http-request \"not-a-url\")",
        "(async-io:http-response 42)",
        "(async-io:http-read 42)",
        "(async-io:net-connect \"127.0.0.1\" 1)",
        "(async-io:net-read 42)",
        "(async-io:net-read-line 42)",
        "(async-io:net-start-tls 42)",
        "(async-io:net-write 42)",
        "(async-io:tty-read-byte)",
        "(async-io:tty-wait-resize)",
    };
    static const char *const messages[] = {
        "async-io:http-request: the http module is not granted",
        "async-io:http-request: the http module is not granted",
        "async-io:http-response: the http module is not granted",
        "async-io:http-read: the http module is not granted",
        "async-io:net-connect: the net module is not granted",
        "async-io:net-read: the net module is not granted",
        "async-io:net-read-line: the net module is not granted",
        "async-io:net-start-tls: the net module is not granted",
        "async-io:net-write: the net module is not granted",
        "async-io:tty-read-byte: the tty module is not granted",
        "async-io:tty-wait-resize: the tty module is not granted",
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); i++) {
        char code[256];
        snprintf(code, sizeof(code),
                 "(condition-case e %s "
                 "  (program-error (list (error-type e) (error-message e))))",
                 cases[i]);
        LispObject *out = eval_ok(L, code);
        ASSERT_EQ(nth(out, 0), lisp_intern(L, "program-error"));
        ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 1)), messages[i]);
        assert_clean(L);
    }

    /* A host handle with no net/http grant has no wait provider. */
    LispObject *out = eval_ok(
        L,
        "(progn (test-fake-ready! (test-make-wait-handle) #t) "
        " (define h (test-make-wait-handle)) "
        " (condition-case e (%wait-handles (list h) 0 \"async:run\") "
        "   (program-error (error-message e))))");
    ASSERT_STR_EQ(LISP_STR_VAL(out),
                  "async:run: no handle wait provider; grant net or http");
    assert_clean(L);

    /* A wait record registered through the private helper makes run() itself
       report the missing provider. */
    out = eval_ok(
        L,
        "(progn "
        "  (define h2 (test-make-wait-handle)) "
        "  (condition-case e "
        "    (run (lambda () "
        "      (let* ((f (%fiber-current)) "
        "             (p (async::make-promise-raw)) "
        "             (op (async::add-wait! :handle h2 p nil f))) "
        "        (await p)))) "
        "    (program-error (error-message e))))");
    ASSERT_STR_EQ(LISP_STR_VAL(out),
                  "async:run: no handle wait provider; grant net or http");
    assert_clean(L);

    lisp_free(L);
}

/* Terminal wait without the tty grant is a scheduler program-error. */
static void test_run_terminal_wait_without_tty_grant(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    setup_net_lisp(L);

    LispObject *out = eval_ok(
        L,
        "(condition-case e "
        "  (run (lambda () (async::await-tty :input))) "
        "  (program-error (list (error-type e) (error-message e))))");
    ASSERT_EQ(nth(out, 0), lisp_intern(L, "program-error"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 1)),
                  "async:run: terminal waits need the tty module");
    assert_clean(L);
    lisp_free(L);
}

/* ---------------------------------------------------------------- */
/* Fake-handle await: immediate results and barriers                */
/* ---------------------------------------------------------------- */

static void test_handle_await_immediate_and_barriers(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    setup_net_lisp(L);

    /* A pending fake handle with timeout 0 polls and returns 'timeout even
       outside a fiber. */
    eval_ok(L, "(define h (test-make-wait-handle))");
    LispObject *out = eval_ok(L, "(await h 0)");
    ASSERT_EQ(out, lisp_intern(L, "timeout"));
    assert_clean(L);

    /* Pending await outside a fiber: program-error, no record left. */
    out = eval_ok(
        L,
        "(condition-case e (await h) "
        "  (program-error (list (error-type e) (error-message e))))");
    ASSERT_EQ(nth(out, 0), lisp_intern(L, "program-error"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 1)), "async:await: no running fiber");
    assert_ops_empty(L);
    assert_clean(L);

    /* Pending handle in a macro expansion island names the boundary. */
    eval_ok(L, "(defmacro await-fake-island () (await h))");
    out = eval_ok(
        L,
        "(run (lambda () (condition-case e (await-fake-island) "
        "  (program-error (error-message e)))))");
    ASSERT_STR_EQ(LISP_STR_VAL(out),
                  "async:await: cannot suspend across C boundary "
                  "'await-fake-island'");
    assert_ops_empty(L);
    assert_clean(L);

    /* Ready handle returns immediately anywhere (even outside a fiber). */
    eval_ok(L, "(test-fake-ready! h #t)");
    ASSERT_EQ(eval_ok(L, "(eq? h (await h))"), LISP_TRUE);
    ASSERT_EQ(eval_ok(L, "(eq? h (await h 0))"), LISP_TRUE);
    assert_clean(L);

    /* Closed handle returns immediately; next op would see :closed. */
    eval_ok(L, "(test-fake-close! h)");
    ASSERT_EQ(eval_ok(L, "(%handle-open? h)"), NIL);
    ASSERT_EQ(eval_ok(L, "(eq? h (await h))"), LISP_TRUE);
    ASSERT_EQ(eval_ok(L, "(eq? h (await h 0))"), LISP_TRUE);
    assert_ops_empty(L);
    assert_clean(L);

    /* A non-waitable handle: type-error from the shared wait validation. */
    eval_ok(L, "(define ph (test-make-plain-handle))");
    out = eval_ok(
        L,
        "(condition-case e (await ph) "
        "  (type-error (list (error-type e) (error-message e))))");
    ASSERT_EQ(nth(out, 0), lisp_intern(L, "type-error"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 1)),
                  "async:await: handle type \"test-plain\" is not waitable");
    /* Closed plain handle counts as ready (checked before waitability). */
    eval_ok(L, "(test-fake-close! ph)");
    ASSERT_EQ(eval_ok(L, "(eq? ph (await ph))"), LISP_TRUE);
    assert_ops_empty(L);
    assert_clean(L);

    /* %handle? distinguishes handles from everything else. */
    ASSERT_EQ(eval_ok(L, "(%handle? h)"), LISP_TRUE);
    ASSERT_EQ(eval_ok(L, "(%handle? 42)"), NIL);
    ASSERT_EQ(eval_ok(L, "(%handle? nil)"), NIL);
    ASSERT_EQ(eval_ok(L, "(%handle-open? 42)"), NIL);

    lisp_free(L);
}

/* ---------------------------------------------------------------- */
/* Fake-handle await: timeout, ready-wins, multi-waiter, close       */
/* ---------------------------------------------------------------- */

static void test_handle_await_timeout_and_ready_wins(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    setup_net_lisp(L);
    use_fake_clock(L);

    eval_ok(L, "(define h (test-make-wait-handle))");
    eval_ok(L, "(define polls 0)");
    eval_ok(L, "(define seen-ms nil)");
    eval_ok(L, "(define seen-count 0)");
    eval_ok(L, "(define result nil)");

    eval_ok(
        L,
        "(set! result "
        "  (run (lambda () (await h 25)) "
        "    (list (cons :poll-fn "
        "      (lambda (handles ms) "
        "        (set! polls (+ polls 1)) "
        "        (set! seen-ms ms) "
        "        (set! seen-count (length handles)) "
        "        (test-advance-clock ms) "
        "        nil)))))");
    ASSERT_EQ(eval_ok(L, "result"), lisp_intern(L, "timeout"));
    ASSERT_EQ(eval_ok(L, "polls"), lisp_make_integer(1));
    ASSERT_EQ(eval_ok(L, "seen-ms"), lisp_make_integer(25));
    ASSERT_EQ(eval_ok(L, "seen-count"), lisp_make_integer(1));
    ASSERT_EQ(eval_ok(L, "(test-clock)"), lisp_make_integer(1025));
    assert_ops_empty(L);
    assert_clean(L);

    /* Ready wins over an expiry at the same instant. */
    g_test_clock_ms = 2000;
    eval_ok(L, "(define h2 (test-make-wait-handle))");
    eval_ok(
        L,
        "(set! result "
        "  (run (lambda () (let ((v (await h2 25))) (eq? v h2))) "
        "    (list (cons :poll-fn "
        "      (lambda (handles ms) "
        "        (test-advance-clock ms) "
        "        (test-fake-ready! h2 #t) "
        "        handles)))))");
    ASSERT_EQ(eval_ok(L, "result"), LISP_TRUE);
    ASSERT_EQ(eval_ok(L, "(test-clock)"), lisp_make_integer(2025));
    assert_ops_empty(L);
    assert_clean(L);

    lisp_free(L);
}

static void test_handle_await_multi_waiter_and_close(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    setup_net_lisp(L);
    g_fake_close_calls = 0;

    /* Several fibers awaiting one handle all resume when it becomes ready. */
    eval_ok(L, "(define h (test-make-wait-handle))");
    eval_ok(L, "(define polls 0)");
    eval_ok(L, "(define result nil)");
    eval_ok(
        L,
        "(set! result "
        "  (run (lambda () "
        "         (let ((f1 (spawn (lambda () (await h) 'one))) "
        "               (f2 (spawn (lambda () (await h) 'two)))) "
        "           (list (join f1) (join f2)))) "
        "    (list (cons :poll-fn "
        "      (lambda (handles ms) "
        "        (set! polls (+ polls 1)) "
        "        (test-fake-ready! h #t) "
        "        handles)))))");
    ASSERT_EQ(eval_ok(L, "(car result)"), lisp_intern(L, "one"));
    ASSERT_EQ(eval_ok(L, "(cadr result)"), lisp_intern(L, "two"));
    ASSERT_EQ(eval_ok(L, "polls"), lisp_make_integer(1));
    assert_ops_empty(L);
    assert_clean(L);

    /* Close while two fibers wait: the scheduler never passes the closed
       handle to the provider; both waits settle as ready. */
    eval_ok(L, "(define h2 (test-make-wait-handle))");
    eval_ok(L, "(define polls 0)");
    eval_ok(L, "(define closed-once #f)");
    eval_ok(
        L,
        "(set! result "
        "  (run (lambda () "
        "         (let ((f1 (spawn (lambda () (eq? h2 (await h2))))) "
        "               (f2 (spawn (lambda () (eq? h2 (await h2)))))) "
        "           (list (join f1) (join f2)))) "
        "    (list (cons :poll-fn "
        "      (lambda (handles ms) "
        "        (set! polls (+ polls 1)) "
        "        (unless closed-once "
        "          (set! closed-once #t) "
        "          (test-fake-close! h2)) "
        "        nil)))))");
    ASSERT_EQ(eval_ok(L, "(car result)"), LISP_TRUE);
    ASSERT_EQ(eval_ok(L, "(cadr result)"), LISP_TRUE);
    ASSERT_EQ(eval_ok(L, "polls"), lisp_make_integer(1));
    ASSERT_EQ(eval_ok(L, "(%handle-open? h2)"), NIL);
    ASSERT_EQ(g_fake_close_calls, 1);
    assert_ops_empty(L);
    assert_clean(L);

    lisp_free(L);
}

/* ---------------------------------------------------------------- */
/* Cancel and with-timeout drop waits and keep caller handles open   */
/* ---------------------------------------------------------------- */

static void test_handle_await_cancel_and_with_timeout(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    setup_net_lisp(L);
    use_fake_clock(L);
    g_fake_close_calls = 0;

    eval_ok(L, "(define h (test-make-wait-handle))");
    eval_ok(L, "(define cleaned #f)");
    eval_ok(
        L,
        "(define f (spawn (lambda () "
        "  (unwind-protect (await h) (set! cleaned #t)))))");
    eval_ok(L, "(drain)");
    ASSERT_EQ(eval_ok(L, "(fiber-state f)"), lisp_make_keyword(L, ":suspended"));
    ASSERT_EQ(eval_ok(L, "(length async::*ops*)"), lisp_make_integer(1));
    assert_clean(L);

    eval_ok(L, "(cancel f)");
    ASSERT_EQ(eval_ok(L, "(fiber-state f)"), lisp_make_keyword(L, ":rejected"));
    ASSERT_EQ(eval_ok(L, "cleaned"), LISP_TRUE);
    ASSERT_EQ(eval_ok(L, "(%handle-open? h)"), LISP_TRUE);
    ASSERT_EQ(eval_ok(L, "(test-fake-close-count)"), lisp_make_integer(0));
    ASSERT_EQ(eval_ok(
                  L,
                  "(progn (define caught nil) "
                  " (condition-case e (join f) (cancel-error (set! caught e))) "
                  " (eq? caught (%fiber-error f)))"),
              LISP_TRUE);
    assert_ops_empty(L);
    assert_clean(L);

    /* with-timeout around a handle wait: timeout-error, cleanup ran, wait
       dropped, caller's handle still open. */
    eval_ok(L, "(define h2 (test-make-wait-handle))");
    eval_ok(L, "(define cleaned2 #f)");
    eval_ok(
        L,
        "(define result "
        "  (run (lambda () "
        "         (condition-case e "
        "           (with-timeout 20 "
        "             (unwind-protect (await h2) (set! cleaned2 #t))) "
        "           (timeout-error (error-type e)))) "
        "    (list (cons :poll-fn "
        "      (lambda (handles ms) (test-advance-clock ms) nil)))))");
    ASSERT_EQ(eval_ok(L, "result"), lisp_intern(L, "timeout-error"));
    ASSERT_EQ(eval_ok(L, "cleaned2"), LISP_TRUE);
    ASSERT_EQ(eval_ok(L, "(%handle-open? h2)"), LISP_TRUE);
    ASSERT_EQ(eval_ok(L, "(test-fake-close-count)"), lisp_make_integer(0));
    assert_ops_empty(L);
    assert_clean(L);

    lisp_free(L);
}

/* ---------------------------------------------------------------- */
/* Background waits persist across run calls                        */
/* ---------------------------------------------------------------- */

static void test_handle_await_background_persistence(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    setup_net_lisp(L);

    eval_ok(L, "(define h (test-make-wait-handle))");
    eval_ok(L, "(define bg (spawn (lambda () (await h) 'bg-done)))");
    ASSERT_EQ(eval_ok(L, "(run (lambda () 'root-done))"),
              lisp_intern(L, "root-done"));
    ASSERT_EQ(eval_ok(L, "(fiber-state bg)"), lisp_make_keyword(L, ":suspended"));
    ASSERT_EQ(eval_ok(L, "(length async::*ops*)"), lisp_make_integer(1));
    assert_clean(L);

    LispObject *out = eval_ok(
        L,
        "(run (lambda () (join bg)) "
        "  (list (cons :poll-fn "
        "    (lambda (handles ms) (test-fake-ready! h #t) handles))))");
    ASSERT_EQ(out, lisp_intern(L, "bg-done"));
    ASSERT_EQ(eval_ok(L, "(fiber-state bg)"), lisp_make_keyword(L, ":fulfilled"));
    assert_ops_empty(L);
    assert_clean(L);

    lisp_free(L);
}

/* ---------------------------------------------------------------- */
/* Interrupt during the scheduler wait                              */
/* ---------------------------------------------------------------- */

static void test_handle_await_interrupt(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    setup_net_lisp(L);

    eval_ok(L, "(define h (test-make-wait-handle))");
    eval_ok(L, "(define int-f (spawn (lambda () (await h) 'int-done)))");

    LispObject *out = NULL;
    ASSERT_EQ(lisp_try_eval_string(
                  L,
                  "(run (lambda () (join int-f)) "
                  "  (list (cons :poll-fn "
                  "    (lambda (handles ms) (test-trigger-interrupt) nil))))",
                  &out),
              LISP_SIGNALED);
    ASSERT_EQ(LISP_TYPE(out), LISP_ERROR);
    ASSERT_EQ(LISP_ERROR_TYPE(out), sym_interrupt_error);
    ASSERT_EQ(L->interrupted, 0);
    assert_clean(L);

    ASSERT_EQ(eval_ok(L, "(fiber-state int-f)"),
              lisp_make_keyword(L, ":suspended"));
    ASSERT_EQ(eval_ok(L, "(length async::*ops*)"), lisp_make_integer(1));

    out = eval_ok(
        L,
        "(run (lambda () (join int-f)) "
        "  (list (cons :poll-fn "
        "    (lambda (handles ms) (test-fake-ready! h #t) handles))))");
    ASSERT_EQ(out, lisp_intern(L, "int-done"));
    ASSERT_EQ(eval_ok(L, "(fiber-state int-f)"),
              lisp_make_keyword(L, ":fulfilled"));
    assert_ops_empty(L);
    assert_clean(L);

    lisp_free(L);
}

/* ---------------------------------------------------------------- */
/* exit in a fiber: cleanups run, waits dropped, LISP_EXIT carries  */
/* ---------------------------------------------------------------- */

static void test_handle_await_exit_unwinds_cleanups(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    setup_net_lisp(L);
    g_fake_close_calls = 0;

    eval_ok(L, "(define exit-h (test-make-wait-handle))");
    eval_ok(L, "(define exit-cleaned #f)");
    eval_ok(L, "(define exit-f nil)");

    LispObject *out = NULL;
    ASSERT_EQ(lisp_try_eval_string(
                  L,
                  "(run (lambda () "
                  "  (set! exit-f (spawn (lambda () "
                  "    (unwind-protect (exit 5) "
                  "      (progn (set! exit-cleaned #t) "
                  "             (test-fake-close! exit-h)))))) "
                  "  (join exit-f)))",
                  &out),
              LISP_EXIT);
    ASSERT_EQ(LISP_INT_VAL(out), 5);
    assert_clean(L);

    ASSERT_EQ(eval_ok(L, "exit-cleaned"), LISP_TRUE);
    ASSERT_EQ(eval_ok(L, "(fiber-state exit-f)"), lisp_make_keyword(L, ":aborted"));
    ASSERT_EQ(eval_ok(L, "(%handle-open? exit-h)"), NIL);
    ASSERT_EQ(eval_ok(L, "(test-fake-close-count)"), lisp_make_integer(1));
    assert_ops_empty(L);

    lisp_free(L);
}

/* ---------------------------------------------------------------- */
/* run with waits and timers; legacy :wait-fn path                  */
/* ---------------------------------------------------------------- */

static void test_run_waits_and_timers(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    setup_net_lisp(L);
    use_fake_clock(L);

    eval_ok(L, "(define h (test-make-wait-handle))");
    eval_ok(L, "(define bg (spawn (lambda () (await h) 'bg-done)))");
    eval_ok(L, "(define polls 0)");
    eval_ok(L, "(define seen-ms nil)");
    eval_ok(L, "(define seen-count 0)");
    eval_ok(
        L,
        "(define result "
        "  (run (lambda () (await (delay 10)) 'root-done) "
        "    (list (cons :poll-fn "
        "      (lambda (handles ms) "
        "        (set! polls (+ polls 1)) "
        "        (set! seen-ms ms) "
        "        (set! seen-count (length handles)) "
        "        (test-advance-clock ms) "
        "        nil)))))");
    ASSERT_EQ(eval_ok(L, "result"), lisp_intern(L, "root-done"));
    ASSERT_EQ(eval_ok(L, "polls"), lisp_make_integer(1));
    ASSERT_EQ(eval_ok(L, "seen-ms"), lisp_make_integer(10));
    ASSERT_EQ(eval_ok(L, "seen-count"), lisp_make_integer(1));
    ASSERT_EQ(eval_ok(L, "(test-clock)"), lisp_make_integer(1010));
    /* The background fiber and its wait survive the run. */
    ASSERT_EQ(eval_ok(L, "(fiber-state bg)"), lisp_make_keyword(L, ":suspended"));
    ASSERT_EQ(eval_ok(L, "(length async::*ops*)"), lisp_make_integer(1));
    eval_ok(L, "(cancel bg)");
    assert_ops_empty(L);
    assert_clean(L);

    /* Legacy :wait-fn with waits pending: wait-fn runs, then a zero-timeout
       poll of the default provider settles ready handles. */
    eval_ok(L, "(define h2 (test-make-wait-handle))");
    eval_ok(L, "(define calls 0)");
    eval_ok(L, "(define wf-ms 'unset)");
    eval_ok(
        L,
        "(define result2 "
        "  (run (lambda () (eq? h2 (await h2))) "
        "    (list (cons :wait-fn "
        "      (lambda (ms) "
        "        (set! calls (+ calls 1)) "
        "        (set! wf-ms ms) "
        "        (test-fake-ready! h2 #t))))))");
    ASSERT_EQ(eval_ok(L, "result2"), LISP_TRUE);
    ASSERT_EQ(eval_ok(L, "calls"), lisp_make_integer(1));
    ASSERT_EQ(eval_ok(L, "wf-ms"), NIL);
    assert_ops_empty(L);
    assert_clean(L);

    lisp_free(L);
}

/* ---------------------------------------------------------------- */
/* Per-interpreter isolation and the C API driving run()            */
/* ---------------------------------------------------------------- */

static void test_interpreters_do_not_share_waits(void)
{
    Lisp *a = lisp_new();
    Lisp *b = lisp_new();
    ASSERT_NOT_NULL(a);
    ASSERT_NOT_NULL(b);
    setup_net_lisp(a);
    setup_net_lisp(b);

    eval_ok(a, "(define h (test-make-wait-handle))");
    eval_ok(a, "(define f (spawn (lambda () (await h))))");
    eval_ok(a, "(drain)");
    ASSERT_EQ(eval_ok(a, "(length async::*ops*)"), lisp_make_integer(1));
    ASSERT_EQ(eval_ok(b, "(length async::*ops*)"), lisp_make_integer(0));
    assert_clean(a);
    assert_clean(b);

    eval_ok(a, "(cancel f)");
    assert_ops_empty(a);
    lisp_free(a);
    lisp_free(b);
}

static void test_c_api_drives_run_with_wrapper(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    setup_http_lisp(L);

    eval_ok(L,
            "(progn "
            "  (define closed-stream (http:open \"http://127.0.0.1:1/\")) "
            "  (http:close closed-stream))");
    LispObject *fn = eval_ok(
        L,
        "(lambda () "
        "  (run (lambda () "
        "    (condition-case e (async-io:http-read closed-stream) "
        "      (network-error (error-data e))))))");
    LispObject *out = NULL;
    ASSERT_EQ(lisp_try_apply(L, fn, NIL, lisp_env(L), &out), LISP_OK);
    ASSERT_EQ(out, lisp_make_keyword(L, ":closed"));
    assert_clean(L);

    lisp_free(L);
}

#ifndef _WIN32

/* ---------------------------------------------------------------- */
/* Loopback server harness                                          */
/* ---------------------------------------------------------------- */

typedef struct TestServer
{
    pid_t pid;
    int port;
} TestServer;

static int write_all_fd(int fd, const void *p, size_t n)
{
    const char *b = p;
    while (n > 0) {
        ssize_t w = send(fd, b, n, 0);
        if (w <= 0)
            return 1;
        b += w;
        n -= (size_t)w;
    }
    return 0;
}

static int read_exact_fd(int fd, void *p, size_t n)
{
    char *b = p;
    size_t got = 0;
    while (got < n) {
        ssize_t r = recv(fd, b + got, n - got, 0);
        if (r <= 0)
            return 1;
        got += (size_t)r;
    }
    return 0;
}

static int drain_eof_fd(int fd)
{
    char buf[256];
    while (recv(fd, buf, sizeof(buf), 0) > 0) {
    }
    return 0;
}

static int read_http_head_fd(int fd)
{
    char buf[8192];
    size_t len = 0;
    while (len < sizeof(buf)) {
        ssize_t r = recv(fd, buf + len, sizeof(buf) - len, 0);
        if (r <= 0)
            return 1;
        len += (size_t)r;
        for (size_t i = 0; i + 3 < len; i++) {
            if (buf[i] == '\r' && buf[i + 1] == '\n' &&
                buf[i + 2] == '\r' && buf[i + 3] == '\n')
                return 0;
        }
    }
    return 1;
}

static int listen_loopback_fd(int *port_out)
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

/* Fork a server that serves N connections sequentially on LFD (closing LFD
 * in the parent). */
static TestServer spawn_server_fd(int lfd, int port, int (*handler)(int),
                                  int n)
{
    pid_t pid = fork();
    ASSERT_TRUE(pid >= 0);
    if (pid == 0) {
        signal(SIGPIPE, SIG_IGN);
        alarm(8);
        int rc = 0;
        for (int i = 0; i < n; i++) {
            int cfd = accept(lfd, NULL, NULL);
            if (cfd < 0) {
                rc = 1;
                break;
            }
            rc = handler(cfd);
            close(cfd);
            if (rc != 0)
                break;
        }
        close(lfd);
        _exit(rc == 0 ? 0 : 1);
    }
    close(lfd);
    TestServer s = { pid, port };
    return s;
}

static TestServer server_start_n(int (*handler)(int), int n)
{
    int port = 0;
    int lfd = listen_loopback_fd(&port);
    return spawn_server_fd(lfd, port, handler, n);
}

static TestServer server_start(int (*handler)(int))
{
    return server_start_n(handler, 1);
}

static void server_wait_ok(TestServer s)
{
    int st = 0;
    waitpid(s.pid, &st, 0);
    ASSERT_TRUE(WIFEXITED(st) && WEXITSTATUS(st) == 0);
}

static void server_kill(TestServer s)
{
    kill(s.pid, SIGTERM);
    int st = 0;
    waitpid(s.pid, &st, 0);
}

#define WRAPPER_BIG_LEN (16 * 1024 * 1024)

/* ---- net handlers ---- */

static int handler_net_pong(int fd)
{
    char ping[5];
    if (read_exact_fd(fd, ping, sizeof(ping)) != 0)
        return 1;
    if (memcmp(ping, "PING\n", 5) != 0)
        return 1;
    return write_all_fd(fd, "pong\nline\n", 10);
}

static int handler_silent_until_eof(int fd)
{
    return drain_eof_fd(fd);
}

static int handler_net_late_write(int fd)
{
    usleep(150000);
    return write_all_fd(fd, "late\n", 5);
}

static int handler_net_partial_line(int fd)
{
    if (write_all_fd(fd, "par", 3) != 0)
        return 1;
    usleep(120000);
    return write_all_fd(fd, "tial\n", 5);
}

static int handler_net_write_ok(int fd)
{
    char hello[5];
    if (read_exact_fd(fd, hello, sizeof(hello)) != 0)
        return 1;
    if (memcmp(hello, "hello", 5) != 0)
        return 1;
    if (write_all_fd(fd, "done\n", 5) != 0)
        return 1;
    return drain_eof_fd(fd);
}

/* Non-reading peer: the client's big write stays pending until the deadline
 * or until the server starts draining after the pause. */
static int handler_net_write_drain(int fd)
{
    usleep(250000);
    size_t left = WRAPPER_BIG_LEN;
    char buf[4096];
    while (left > 0) {
        size_t n = left < sizeof(buf) ? left : sizeof(buf);
        if (read_exact_fd(fd, buf, n) != 0)
            return 1;
        left -= n;
    }
    if (write_all_fd(fd, "ok\n", 3) != 0)
        return 1;
    return drain_eof_fd(fd);
}

static int handler_net_write_silent(int fd)
{
    (void)fd;
    for (;;)
        pause();
    return 0;
}

static int handler_tls_garbage(int fd)
{
    /* Wait for the client's TLS ClientHello first: bytes already pending
       before the handshake starts would be caught by the STARTTLS
       plaintext guard instead of failing the handshake. */
    char buf[512];
    if (recv(fd, buf, sizeof(buf), 0) <= 0)
        return 0;
    static const char junk[] = "HTTP/1.1 200 OK\r\n\r\nnot tls\r\n";
    (void)write_all_fd(fd, junk, sizeof(junk) - 1);
    return drain_eof_fd(fd);
}

/* ---- HTTP handler ---- */

typedef struct HttpCfg
{
    const char *status;
    const char *headers;
    const unsigned char *body;
    size_t body_len;
    int stall_ms;
    int split_after_headers;
    int split_body;
    int split_body_at;
    int split_pause_ms;
    int wait_eof;
} HttpCfg;

static HttpCfg g_http_cfg;

static void http_cfg_reset(void)
{
    memset(&g_http_cfg, 0, sizeof(g_http_cfg));
}

static int handler_http_cfg(int fd)
{
    if (read_http_head_fd(fd) != 0)
        return 0;
    if (g_http_cfg.stall_ms > 0)
        usleep((useconds_t)g_http_cfg.stall_ms * 1000);
    if (g_http_cfg.wait_eof)
        return drain_eof_fd(fd);

    unsigned char reply[16384];
    int n = snprintf((char *)reply, sizeof(reply),
                     "HTTP/1.1 %s\r\n%scontent-length: %zu\r\n"
                     "connection: close\r\n\r\n",
                     g_http_cfg.status ? g_http_cfg.status : "200 OK",
                     g_http_cfg.headers ? g_http_cfg.headers : "",
                     g_http_cfg.body_len);
    if (n <= 0 || (size_t)n + g_http_cfg.body_len > sizeof(reply))
        return 1;
    if (g_http_cfg.body_len > 0)
        memcpy(reply + n, g_http_cfg.body, g_http_cfg.body_len);
    size_t total = (size_t)n + g_http_cfg.body_len;
    size_t split = total;
    if (g_http_cfg.split_after_headers && (size_t)n < total)
        split = (size_t)n;
    if (g_http_cfg.split_body &&
        (size_t)g_http_cfg.split_body_at < g_http_cfg.body_len)
        split = (size_t)n + (size_t)g_http_cfg.split_body_at;
    if (split < total) {
        if (write_all_fd(fd, reply, split) != 0)
            return 1;
        if (g_http_cfg.split_pause_ms > 0)
            usleep((useconds_t)g_http_cfg.split_pause_ms * 1000);
        if (write_all_fd(fd, reply + split, total - split) != 0)
            return 1;
    } else {
        if (write_all_fd(fd, reply, total) != 0)
            return 1;
    }
    return 0;
}

static void define_url(Lisp *L, const char *name, int port, const char *path)
{
    char url[128];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d%s", port, path);
    define_string(L, name, url);
}

static void define_bool(Lisp *L, const char *name, int value)
{
    env_define(lisp_env(L), LISP_SYM_VAL(lisp_intern(L, name)),
               value ? LISP_TRUE : NIL, pkg_user);
}

/* ---- Additional HTTP handlers for the collected-request parity tests ---- */

/* Read bytes one at a time up to the CRLFCRLF head terminator so no body
 * bytes are consumed by the head read. */
static int read_http_head_exact(int fd, char *out, size_t cap, size_t *len_out)
{
    size_t len = 0;
    while (len + 1 < cap) {
        char c;
        ssize_t r = recv(fd, &c, 1, 0);
        if (r <= 0)
            return 1;
        out[len++] = c;
        if (len >= 4 && out[len - 4] == '\r' && out[len - 3] == '\n' &&
            out[len - 2] == '\r' && out[len - 1] == '\n') {
            out[len] = '\0';
            if (len_out)
                *len_out = len;
            return 0;
        }
    }
    return 1;
}

static long head_content_length(const char *head)
{
    const char *p = strchr(head, '\n');
    while (p) {
        p++;
        if (strncasecmp(p, "Content-Length:", 15) == 0) {
            p += 15;
            while (*p == ' ' || *p == '\t')
                p++;
            return strtol(p, NULL, 10);
        }
        p = strchr(p, '\n');
    }
    return -1;
}

/* Echo the request body as the 200 response body (POST body parity). */
static int handler_http_echo_body(int fd)
{
    char head[8192];
    if (read_http_head_exact(fd, head, sizeof(head), NULL) != 0)
        return 1;
    long cl = head_content_length(head);
    if (cl < 0)
        cl = 0;
    unsigned char body[65536];
    if ((size_t)cl > sizeof(body))
        return 1;
    if (cl > 0 && read_exact_fd(fd, body, (size_t)cl) != 0)
        return 1;
    char rhead[256];
    int n = snprintf(rhead, sizeof(rhead),
                     "HTTP/1.1 200 OK\r\ncontent-length: %ld\r\n"
                     "connection: close\r\n\r\n",
                     cl);
    if (n <= 0)
        return 1;
    if (write_all_fd(fd, rhead, (size_t)n) != 0)
        return 1;
    if (cl > 0 && write_all_fd(fd, body, (size_t)cl) != 0)
        return 1;
    return 0;
}

/* 302 handler with optional head checks (redirect/secret-header parity). */
typedef struct RedirectCfg
{
    const char *location;
    const char *expect;
    const char *expect2;
    const char *forbid;
    const char *forbid2;
} RedirectCfg;

static RedirectCfg g_redirect;

static int handler_http_redirect(int fd)
{
    char head[8192];
    if (read_http_head_exact(fd, head, sizeof(head), NULL) != 0)
        return 1;
    if (g_redirect.expect && !strstr(head, g_redirect.expect))
        return 2;
    if (g_redirect.expect2 && !strstr(head, g_redirect.expect2))
        return 3;
    if (g_redirect.forbid && strstr(head, g_redirect.forbid))
        return 4;
    if (g_redirect.forbid2 && strstr(head, g_redirect.forbid2))
        return 5;
    char reply[1024];
    int n = snprintf(reply, sizeof(reply),
                     "HTTP/1.1 302 Found\r\nlocation: %s\r\n"
                     "content-length: 0\r\nconnection: close\r\n\r\n",
                     g_redirect.location ? g_redirect.location : "/");
    if (n <= 0)
        return 1;
    return write_all_fd(fd, reply, (size_t)n);
}

/* 200 final response with optional head checks (cross-origin redirect). */
static int handler_http_final_check(int fd)
{
    char head[8192];
    if (read_http_head_exact(fd, head, sizeof(head), NULL) != 0)
        return 1;
    if (g_redirect.expect && !strstr(head, g_redirect.expect))
        return 2;
    if (g_redirect.expect2 && !strstr(head, g_redirect.expect2))
        return 3;
    if (g_redirect.forbid && strstr(head, g_redirect.forbid))
        return 4;
    if (g_redirect.forbid2 && strstr(head, g_redirect.forbid2))
        return 5;
    static const char body[] = "final";
    char reply[256];
    int n = snprintf(reply, sizeof(reply),
                     "HTTP/1.1 200 OK\r\ncontent-length: %zu\r\n"
                     "connection: close\r\n\r\n%s",
                     sizeof(body) - 1, body);
    if (n <= 0)
        return 1;
    return write_all_fd(fd, reply, (size_t)n);
}

/* Large collected body (the server inherits the parent's buffer at fork). */
static const unsigned char *g_big_body;
static size_t g_big_len;

static int handler_http_big(int fd)
{
    if (read_http_head_fd(fd) != 0)
        return 1;
    char head[256];
    int n = snprintf(head, sizeof(head),
                     "HTTP/1.1 200 OK\r\ncontent-length: %zu\r\n"
                     "connection: close\r\n\r\n",
                     g_big_len);
    if (n <= 0)
        return 1;
    if (write_all_fd(fd, head, (size_t)n) != 0)
        return 1;
    return write_all_fd(fd, g_big_body, g_big_len);
}

/* Outcome/parity helpers for http:request vs async-io:http-request. */
static void define_http_request_helpers(Lisp *L)
{
    eval_ok(
        L,
        "(progn "
        "  (define (request-outcome thunk) "
        "    (condition-case e "
        "      (let ((r (thunk))) "
        "        (list 'ok (alist-get 'status r) (alist-get 'headers r) "
        "              (alist-get 'url r) (alist-get 'body r))) "
        "      (error (list 'error (error-type e) (error-message e) "
        "                   (error-data e))))) "
        "  (define (http-request-parity args) "
        "    (let ((blocking (request-outcome "
        "                     (lambda () (apply http:request args)))) "
        "          (wrapped (request-outcome "
        "                    (lambda () "
        "                      (run (lambda () "
        "                        (apply async-io:http-request args))))))) "
        "      (list blocking wrapped (equal? blocking wrapped)))))");
}

static LispObject *assert_http_request_parity(Lisp *L, const char *args_expr,
                                              const char *what)
{
    char code[4096];
    snprintf(code, sizeof(code), "(http-request-parity %s)", args_expr);
    LispObject *out = eval_ok(L, code);
    if (nth(out, 2) != LISP_TRUE) {
        fprintf(stderr,
                "  FAIL: http-request parity mismatch for %s:\n"
                "    blocking: %s\n    wrapped:  %s\n",
                what, lisp_print(nth(out, 0)), lisp_print(nth(out, 1)));
        abort();
    }
    return nth(out, 0);
}

/* ---------------------------------------------------------------- */
/* Net wrappers and net:step over loopback TCP                      */
/* ---------------------------------------------------------------- */

static void test_net_wrappers_loopback(void)
{
    /* 1. Connect, write, read bytes, read a line, EOF. */
    TestServer srv = server_start(handler_net_pong);
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    setup_net_lisp(L);
    define_int(L, "port", srv.port);

    LispObject *out = eval_ok(
        L,
        "(run (lambda () "
        "  (let ((c (async-io:net-connect \"127.0.0.1\" port))) "
        "    (let ((connecting (net:connecting? c)) "
        "          (w (net:write c \"PING\\n\")) "
        "          (b (async-io:net-read c :max 5)) "
        "          (l (async-io:net-read-line c)) "
        "          (eof (async-io:net-read-line c)) "
        "          (ops (length async::*ops*))) "
        "      (net:close c) "
        "      (list connecting w (bytevector? b) "
        "            (if (bytevector? b) (bytevector-length b) -1) "
        "            (if (bytevector? b) (equal? b #u8(112 111 110 103 10)) #f) "
        "            l eof ops)))))");
    ASSERT_EQ(nth(out, 0), NIL);
    ASSERT_EQ(LISP_INT_VAL(nth(out, 1)), 5);
    ASSERT_EQ(nth(out, 2), LISP_TRUE);
    ASSERT_EQ(LISP_INT_VAL(nth(out, 3)), 5);
    ASSERT_EQ(nth(out, 4), LISP_TRUE);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 5)), "line");
    ASSERT_EQ(nth(out, 6), NIL);
    ASSERT_EQ(LISP_INT_VAL(nth(out, 7)), 0);
    ASSERT_NULL(L->open_handles);
    server_wait_ok(srv);
    assert_clean(L);

    /* 2. Refused connect: exact network-error :socket (or :timeout if the
       refused signal is delayed past the wrapper's deadline), handle closed,
       no wait left. */
    out = eval_ok(
        L,
        "(progn "
        "  (define err (condition-case e "
        "    (run (lambda () (async-io:net-connect \"127.0.0.1\" 1 :timeout 1000))) "
        "    (network-error e))) "
        "  (list (error? err) (error-type err) (error-data err) "
        "        (string? (error-message err)) (length async::*ops*)))");
    ASSERT_EQ(nth(out, 0), LISP_TRUE);
    ASSERT_EQ(nth(out, 1), lisp_intern(L, "network-error"));
    LispObject *kind = nth(out, 2);
    ASSERT_TRUE(kind == lisp_make_keyword(L, ":socket") ||
                kind == lisp_make_keyword(L, ":timeout"));
    ASSERT_EQ(nth(out, 3), LISP_TRUE);
    ASSERT_EQ(LISP_INT_VAL(nth(out, 4)), 0);
    ASSERT_NULL(L->open_handles);
    assert_clean(L);

    /* 3. :timeout 0 runs the synchronous one-step path without suspension
       even outside a fiber. */
    out = eval_ok(
        L,
        "(progn "
        "  (define t0 (current-time-ms)) "
        "  (define err2 (condition-case e "
        "    (async-io:net-connect \"127.0.0.1\" 1 :timeout 0) "
        "    (network-error e))) "
        "  (list (error? err2) (error-type err2) (error-data err2) "
        "        (< (- (current-time-ms) t0) 500)))");
    ASSERT_EQ(nth(out, 0), LISP_TRUE);
    ASSERT_EQ(nth(out, 1), lisp_intern(L, "network-error"));
    kind = nth(out, 2);
    ASSERT_TRUE(kind == lisp_make_keyword(L, ":socket") ||
                kind == lisp_make_keyword(L, ":timeout"));
    ASSERT_EQ(nth(out, 3), LISP_TRUE);
    ASSERT_NULL(L->open_handles);
    assert_clean(L);

    /* 4. Stalled server: net-read :timeout 20 returns 'timeout while a
       sibling fiber's 2 ms timer completes; a later read gets the data. */
    TestServer srv2 = server_start(handler_net_late_write);
    define_int(L, "port2", srv2.port);
    define_bool(L, "fast", 0);
    out = eval_ok(
        L,
        "(progn "
        "  (define c2 (run (lambda () "
        "    (async-io:net-connect \"127.0.0.1\" port2)))) "
        "  (define r (run (lambda () "
        "    (let ((f (spawn (lambda () "
        "                (let ((v (async-io:net-read c2 :timeout 20))) "
        "                  (list v fast))))) "
        "          (g (spawn (lambda () (await (delay 2)) (set! fast #t) 'fast)))) "
        "      (list (join f) (join g)))))) "
        "  (define later (run (lambda () (async-io:net-read c2 :timeout 1000)))) "
        "  (define ok (and (bytevector? later) (= (bytevector-length later) 5) "
        "                  (equal? later #u8(108 97 116 101 10)))) "
        "  (define ops (length async::*ops*)) "
        "  (net:close c2) "
        "  (list (car (car r)) (cadr (car r)) (cadr r) fast ok ops)))");
    ASSERT_EQ(nth(out, 0), lisp_intern(L, "timeout"));
    ASSERT_EQ(nth(out, 1), LISP_TRUE);
    ASSERT_EQ(nth(out, 2), lisp_intern(L, "fast"));
    ASSERT_EQ(nth(out, 3), LISP_TRUE);
    ASSERT_EQ(nth(out, 4), LISP_TRUE);
    ASSERT_EQ(LISP_INT_VAL(nth(out, 5)), 0);
    ASSERT_NULL(L->open_handles);
    server_wait_ok(srv2);
    assert_clean(L);

    /* 5. net-read-line partial-line state survives a timeout. */
    TestServer srv3 = server_start(handler_net_partial_line);
    define_int(L, "port3", srv3.port);
    out = eval_ok(
        L,
        "(run (lambda () "
        "  (let ((c (async-io:net-connect \"127.0.0.1\" port3))) "
        "    (let ((a (async-io:net-read-line c :timeout 20)) "
        "          (b (async-io:net-read-line c :timeout 1000)) "
        "          (ops (length async::*ops*))) "
        "      (net:close c) "
        "      (list a b ops)))))");
    ASSERT_EQ(nth(out, 0), lisp_intern(L, "timeout"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 1)), "partial");
    ASSERT_EQ(LISP_INT_VAL(nth(out, 2)), 0);
    ASSERT_NULL(L->open_handles);
    server_wait_ok(srv3);
    assert_clean(L);

    lisp_free(L);
}

static void test_async_net_write_fiber(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    setup_net_lisp(L);

    /* 1. A small write completes synchronously and returns the byte count. */
    TestServer ok = server_start(handler_net_write_ok);
    define_int(L, "port", ok.port);
    LispObject *out = eval_ok(
        L,
        "(run (lambda () "
        "  (let* ((c (async-io:net-connect \"127.0.0.1\" port)) "
        "         (w (async-io:net-write c \"hello\")) "
        "         (line (async-io:net-read-line c)) "
        "         (ops (length async::*ops*))) "
        "    (net:close c) "
        "    (list w line ops))))");
    ASSERT_EQ(LISP_INT_VAL(nth(out, 0)), 5);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 1)), "done");
    ASSERT_EQ(LISP_INT_VAL(nth(out, 2)), 0);
    ASSERT_NULL(L->open_handles);
    server_wait_ok(ok);
    assert_clean(L);

    /* 2. :timeout 0 parity with blocking net:write on silent peers: small
       fits; big closes and signals the exact timeout message. */
    TestServer s1 = server_start(handler_net_write_silent);
    TestServer s2 = server_start(handler_net_write_silent);
    define_int(L, "p1", s1.port);
    define_int(L, "p2", s2.port);
    out = eval_ok(
        L,
        "(progn "
        "  (define big (make-bytevector 16777216)) "
        "  (define c1 (net:connect \"127.0.0.1\" p1 :timeout 2000)) "
        "  (define small (async-io:net-write c1 \"hi\" :timeout 0)) "
        "  (define block-err "
        "    (condition-case e (net:write c1 big :timeout 0) "
        "      (network-error (list (error-type e) (error-data e) "
        "                           (error-message e))))) "
        "  (define c2 (net:connect \"127.0.0.1\" p2 :timeout 2000)) "
        "  (define wrap-err "
        "    (condition-case e "
        "      (run (lambda () (async-io:net-write c2 big :timeout 0))) "
        "      (network-error (list (error-type e) (error-data e) "
        "                           (error-message e))))) "
        "  (define parity (equal? block-err wrap-err)) "
        "  (define closed1 (not (%handle-open? c1))) "
        "  (define closed2 (not (%handle-open? c2))) "
        "  (list small parity block-err closed1 closed2 "
        "        (length async::*ops*)))");
    ASSERT_EQ(nth(out, 0), lisp_make_integer(2));
    ASSERT_EQ(nth(out, 1), LISP_TRUE);
    LispObject *berr = nth(out, 2);
    ASSERT_EQ(nth(berr, 0), lisp_intern(L, "network-error"));
    ASSERT_EQ(nth(berr, 1), lisp_make_keyword(L, ":timeout"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(berr, 2)),
                  "net:write timed out after 0 ms; connection closed");
    ASSERT_EQ(nth(out, 3), LISP_TRUE);
    ASSERT_EQ(nth(out, 4), LISP_TRUE);
    ASSERT_EQ(LISP_INT_VAL(nth(out, 5)), 0);
    server_kill(s1);
    server_kill(s2);
    assert_clean(L);

    /* 3. A pending write suspends only its fiber: a sibling timer finishes
       while the writer awaits writability, then the continuation completes. */
    TestServer drain = server_start(handler_net_write_drain);
    define_int(L, "p3", drain.port);
    out = eval_ok(
        L,
        "(progn "
        "  (define fast #f) "
        "  (define result "
        "    (run (lambda () "
        "      (let* ((c (async-io:net-connect \"127.0.0.1\" p3)) "
        "             (writer (spawn (lambda () "
        "               (async-io:net-write c (make-bytevector 16777216))))) "
        "             (fastf (spawn (lambda () (await (delay 20)) "
        "                             (set! fast #t) 'fast))) "
        "             (wr (join writer)) "
        "             (fr (join fastf)) "
        "             (line (async-io:net-read-line c)) "
        "             (ops (length async::*ops*))) "
        "        (net:close c) "
        "        (list wr fr fast line ops))))) "
        "  result)");
    ASSERT_EQ(LISP_INT_VAL(nth(out, 0)), WRAPPER_BIG_LEN);
    ASSERT_EQ(nth(out, 1), lisp_intern(L, "fast"));
    ASSERT_EQ(nth(out, 2), LISP_TRUE);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 3)), "ok");
    ASSERT_EQ(LISP_INT_VAL(nth(out, 4)), 0);
    ASSERT_NULL(L->open_handles);
    server_wait_ok(drain);
    assert_clean(L);

    /* 4. The C write deadline wakes the scheduler, closes the connection and
       signals net:write's exact timeout error. */
    TestServer sil = server_start(handler_net_write_silent);
    define_int(L, "p4", sil.port);
    out = eval_ok(
        L,
        "(progn "
        "  (define c (run (lambda () "
        "    (async-io:net-connect \"127.0.0.1\" p4)))) "
        "  (define err "
        "    (condition-case e "
        "      (run (lambda () "
        "        (async-io:net-write c (make-bytevector 16777216) :timeout 100))) "
        "      (network-error (list (error-data e) (error-message e))))) "
        "  (define closed (not (%handle-open? c))) "
        "  (list err closed (length async::*ops*)))");
    LispObject *err = nth(out, 0);
    ASSERT_EQ(nth(err, 0), lisp_make_keyword(L, ":timeout"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(err, 1)),
                  "net:write timed out after 100 ms; connection closed");
    ASSERT_EQ(nth(out, 1), LISP_TRUE);
    ASSERT_EQ(LISP_INT_VAL(nth(out, 2)), 0);
    server_kill(sil);
    assert_clean(L);

    /* 5. with-timeout and fiber cancel unwind through await while pending:
       the wrapper's cleanup closes the connection, no waits remain. */
    TestServer s5 = server_start(handler_net_write_silent);
    TestServer s6 = server_start(handler_net_write_silent);
    define_int(L, "p5", s5.port);
    define_int(L, "p6", s6.port);
    out = eval_ok(
        L,
        "(progn "
        "  (define big (make-bytevector 16777216)) "
        "  (define c5 (run (lambda () "
        "    (async-io:net-connect \"127.0.0.1\" p5)))) "
        "  (define wt "
        "    (run (lambda () "
        "      (condition-case e "
        "        (with-timeout 30 (async-io:net-write c5 big :timeout 5000)) "
        "        (timeout-error (error-type e)))))) "
        "  (define closed5 (not (%handle-open? c5))) "
        "  (define c6 (run (lambda () "
        "    (async-io:net-connect \"127.0.0.1\" p6)))) "
        "  (define canc "
        "    (run (lambda () "
        "      (let ((f (spawn (lambda () "
        "                 (async-io:net-write c6 big :timeout 5000))))) "
        "        (await (delay 20)) "
        "        (cancel f) "
        "        (list (fiber-state f) (not (%handle-open? c6)) "
        "              (length async::*ops*)))))) "
        "  (list wt closed5 canc (length async::*ops*)))");
    ASSERT_EQ(nth(out, 0), lisp_intern(L, "timeout-error"));
    ASSERT_EQ(nth(out, 1), LISP_TRUE);
    LispObject *canc = nth(out, 2);
    ASSERT_EQ(nth(canc, 0), lisp_make_keyword(L, ":rejected"));
    ASSERT_EQ(nth(canc, 1), LISP_TRUE);
    ASSERT_EQ(LISP_INT_VAL(nth(canc, 2)), 0);
    ASSERT_EQ(LISP_INT_VAL(nth(out, 3)), 0);
    ASSERT_NULL(L->open_handles);
    server_kill(s5);
    server_kill(s6);
    assert_clean(L);

    /* 6. net:cancel while a wrapper write is pending raises the latched
       :cancelled and leaves the handle open as a tombstone (not closed by
       the wrapper). */
    TestServer s7 = server_start(handler_net_write_silent);
    define_int(L, "p7", s7.port);
    out = eval_ok(
        L,
        "(progn "
        "  (define big (make-bytevector 16777216)) "
        "  (define c7 (run (lambda () "
        "    (async-io:net-connect \"127.0.0.1\" p7)))) "
        "  (define canc "
        "    (run (lambda () "
        "      (let ((f (spawn (lambda () "
        "                 (condition-case e "
        "                   (async-io:net-write c7 big :timeout 5000) "
        "                   (network-error (list 'err (error-data e)))))))) "
        "        (await (delay 20)) "
        "        (net:cancel c7) "
        "        (let ((r (join f))) "
        "          (list r (%handle-open? c7) (length async::*ops*))))))) "
        "  (net:close c7) "
        "  (list canc (length async::*ops*)))");
    LispObject *canc2 = nth(out, 0);
    LispObject *wr = nth(canc2, 0);
    ASSERT_EQ(nth(wr, 0), lisp_intern(L, "err"));
    ASSERT_EQ(nth(wr, 1), lisp_make_keyword(L, ":cancelled"));
    ASSERT_EQ(nth(canc2, 1), LISP_TRUE);
    ASSERT_EQ(LISP_INT_VAL(nth(canc2, 2)), 0);
    ASSERT_EQ(LISP_INT_VAL(nth(out, 1)), 0);
    ASSERT_NULL(L->open_handles);
    server_kill(s7);
    assert_clean(L);

    lisp_free(L);
}

/* Pending-write state lives on the connection (per interpreter). */
static void test_write_step_per_interpreter(void)
{
    TestServer s1 = server_start(handler_net_write_silent);
    TestServer s2 = server_start(handler_net_write_silent);
    Lisp *L1 = lisp_new();
    Lisp *L2 = lisp_new();
    ASSERT_NOT_NULL(L1);
    ASSERT_NOT_NULL(L2);
    setup_net_lisp(L1);
    setup_net_lisp(L2);
    define_int(L1, "port", s1.port);
    define_int(L2, "port", s2.port);

    LispObject *o1 = eval_ok(
        L1,
        "(progn "
        "  (define c (net:connect \"127.0.0.1\" port :timeout 2000)) "
        "  (net:write-step c (make-bytevector 16777216) :timeout 5000))");
    ASSERT_EQ(o1, lisp_make_keyword(L1, ":pending"));
    LispObject *o2 = eval_ok(
        L2,
        "(progn "
        "  (define c (net:connect \"127.0.0.1\" port :timeout 2000)) "
        "  (net:write-step c (make-bytevector 16777216) :timeout 5000))");
    ASSERT_EQ(o2, lisp_make_keyword(L2, ":pending"));

    eval_ok(L1, "(net:close c)");
    ASSERT_NULL(L1->open_handles);
    ASSERT_EQ(eval_ok(L2, "(net:write-step c)"),
              lisp_make_keyword(L2, ":pending"));
    eval_ok(L2, "(net:close c)");
    ASSERT_NULL(L2->open_handles);
    server_kill(s1);
    server_kill(s2);
    assert_clean(L1);
    assert_clean(L2);
    lisp_free(L1);
    lisp_free(L2);
}

static void test_net_step_direct(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    setup_net_lisp(L);

    /* Connected handle: net:step is :connected and a no-op. */
    TestServer srv = server_start(handler_silent_until_eof);
    define_int(L, "port", srv.port);
    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define c (net:connect \"127.0.0.1\" port :timeout 2000)) "
        "  (define s1 (net:step c)) "
        "  (define s2 (net:step c)) "
        "  (net:close c) "
        "  (list s1 s2))");
    ASSERT_EQ(nth(out, 0), lisp_make_keyword(L, ":connected"));
    ASSERT_EQ(nth(out, 1), lisp_make_keyword(L, ":connected"));
    server_wait_ok(srv);

    /* Fresh async connect: stepping reaches :connected. */
    srv = server_start(handler_silent_until_eof);
    define_int(L, "port", srv.port);
    out = eval_ok(
        L,
        "(progn "
        "  (define a (net:connect \"127.0.0.1\" port :async #t :timeout 2000)) "
        "  (define first (net:step a)) "
        "  (let loop () "
        "    (when (net:connecting? a) "
        "      (net:wait (list a) 50) "
        "      (set! first (net:step a)) "
        "      (loop))) "
        "  (define done (net:step a)) "
        "  (net:close a) "
        "  (list first done))");
    ASSERT_EQ(nth(out, 0), lisp_make_keyword(L, ":connected"));
    ASSERT_EQ(nth(out, 1), lisp_make_keyword(L, ":connected"));
    server_wait_ok(srv);

    /* Validation and closed handle. */
    out = eval_ok(
        L,
        "(progn "
        "  (define bad (condition-case e (net:step 42) "
        "               (type-error (error-message e)))) "
        "  (define cc (net:connect \"127.0.0.1\" 1 :async #t :timeout 0)) "
        "  (net:close cc) "
        "  (define closed (condition-case e (net:step cc) "
        "                  (network-error (error-data e)))) "
        "  (list bad closed))");
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 0)), "net:step requires a net connection");
    ASSERT_EQ(nth(out, 1), lisp_make_keyword(L, ":closed"));
    assert_clean(L);

    lisp_free(L);
}

#if defined(DITTY_TLS_MBEDTLS)
static void test_tls_wrappers_cancel_and_failure(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    setup_net_lisp(L);

    /* 1. with-timeout around a TLS net-connect to a silent listener:
       timeout-error, the wrapper closes the dial handle (server sees EOF),
       no waits left. */
    TestServer srv = server_start(handler_silent_until_eof);
    define_int(L, "port", srv.port);
    LispObject *out = eval_ok(
        L,
        "(run (lambda () "
        "  (condition-case e "
        "    (with-timeout 30 "
        "      (async-io:net-connect \"127.0.0.1\" port :tls #t)) "
        "    (timeout-error (error-type e)))))");
    ASSERT_EQ(out, lisp_intern(L, "timeout-error"));
    ASSERT_EQ(eval_ok(L, "(length async::*ops*)"), lisp_make_integer(0));
    ASSERT_NULL(L->open_handles);
    server_wait_ok(srv);
    assert_clean(L);

    /* 2. with-timeout around net-start-tls on a connected plain socket:
       timeout-error, handle closed. */
    srv = server_start(handler_silent_until_eof);
    define_int(L, "port2", srv.port);
    out = eval_ok(
        L,
        "(progn "
        "  (define c2 (run (lambda () "
        "    (async-io:net-connect \"127.0.0.1\" port2)))) "
        "  (define r2 (run (lambda () "
        "    (condition-case e "
        "      (with-timeout 30 (async-io:net-start-tls c2)) "
        "      (timeout-error (error-type e)))))) "
        "  (define after (condition-case e (net:step c2) "
        "                  (network-error (error-data e)))) "
        "  (list r2 after (length async::*ops*)))");
    ASSERT_EQ(nth(out, 0), lisp_intern(L, "timeout-error"));
    ASSERT_EQ(nth(out, 1), lisp_make_keyword(L, ":closed"));
    ASSERT_EQ(LISP_INT_VAL(nth(out, 2)), 0);
    ASSERT_NULL(L->open_handles);
    server_wait_ok(srv);
    assert_clean(L);

    /* 3. Handshake failure: server sends non-TLS garbage; the wrapper
       signals network-error :tls and closes the handle. */
    srv = server_start(handler_tls_garbage);
    define_int(L, "port3", srv.port);
    out = eval_ok(
        L,
        "(progn "
        "  (define c3 (run (lambda () "
        "    (async-io:net-connect \"127.0.0.1\" port3)))) "
        "  (define r3 (run (lambda () "
        "    (condition-case e (async-io:net-start-tls c3) "
        "      (network-error (error-data e)))))) "
        "  (define after3 (condition-case e (net:step c3) "
        "                   (network-error (error-data e)))) "
        "  (list r3 after3 (length async::*ops*)))");
    ASSERT_EQ(nth(out, 0), lisp_make_keyword(L, ":tls"));
    ASSERT_EQ(nth(out, 1), lisp_make_keyword(L, ":closed"));
    ASSERT_EQ(LISP_INT_VAL(nth(out, 2)), 0);
    ASSERT_NULL(L->open_handles);
    server_wait_ok(srv);
    assert_clean(L);

    /* 4. Pre-handshake validation error leaves the caller's handle open. */

    srv = server_start(handler_silent_until_eof);
    define_int(L, "port4", srv.port);
    out = eval_ok(
        L,
        "(progn "
        "  (define c4 (run (lambda () "
        "    (async-io:net-connect \"127.0.0.1\" port4)))) "
        "  (define r4 (run (lambda () "
        "    (condition-case e (async-io:net-start-tls c4 :server-name \"a..b\") "
        "      (network-error (error-data e)))))) "
        "  (define open4 (%handle-open? c4)) "
        "  (net:close c4) "
        "  (list r4 open4 (length async::*ops*)))");
    ASSERT_EQ(nth(out, 0), lisp_make_keyword(L, ":tls"));
    ASSERT_EQ(nth(out, 1), LISP_TRUE);
    ASSERT_EQ(LISP_INT_VAL(nth(out, 2)), 0);
    ASSERT_NULL(L->open_handles);
    server_wait_ok(srv);
    assert_clean(L);

    lisp_free(L);
}
#endif /* DITTY_TLS_MBEDTLS */

/* ---------------------------------------------------------------- */
/* HTTP wrappers over loopback HTTP                                 */
/* ---------------------------------------------------------------- */

static void test_http_wrappers_stream_and_parity(void)
{
    static const unsigned char hello[] = "hello world";
    /* Server 1: wrapped stream; server 2: blocking raw stream parity. */
    http_cfg_reset();
    g_http_cfg.headers = "Content-Type: text/plain\r\nX-Test: yes\r\n";
    g_http_cfg.body = hello;
    g_http_cfg.body_len = sizeof(hello) - 1;
    TestServer srv1 = server_start(handler_http_cfg);
    TestServer srv2 = server_start(handler_http_cfg);

    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    setup_http_lisp(L);
    define_url(L, "url1", srv1.port, "/text");
    define_url(L, "url2", srv2.port, "/text");

    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define wrapped (run (lambda () "
        "    (let ((s (http:open url1))) "
        "      (unwind-protect "
        "        (let ((head (async-io:http-response s))) "
        "          (let loop ((acc \"\")) "
        "            (let ((c (async-io:http-read s))) "
        "              (if (null? c) "
        "                (list (alist-get 'status head) "
        "                      (alist-get \"x-test\" (alist-get 'headers head)) "
        "                      acc) "
        "                (loop (concat acc c)))))) "
        "        (http:close s)))))) "
        "  (define raw (let ((s (http:open url2))) "
        "    (unwind-protect "
        "      (let ((head (http:response s))) "
        "        (let loop ((acc \"\")) "
        "          (let ((c (http:read s))) "
        "            (if (null? c) "
        "              (list (alist-get 'status head) "
        "                    (alist-get \"x-test\" (alist-get 'headers head)) "
        "                    acc) "
        "              (loop (concat acc c)))))) "
        "      (http:close s)))) "
        "  (list wrapped raw (length async::*ops*)))");
    LispObject *wrapped = nth(out, 0);
    LispObject *raw = nth(out, 1);
    ASSERT_EQ(nth(wrapped, 0), lisp_make_integer(200));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(wrapped, 1)), "yes");
    ASSERT_STR_EQ(LISP_STR_VAL(nth(wrapped, 2)), "hello world");
    ASSERT_EQ(nth(raw, 0), lisp_make_integer(200));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(raw, 1)), "yes");
    ASSERT_STR_EQ(LISP_STR_VAL(nth(raw, 2)), "hello world");
    ASSERT_EQ(LISP_INT_VAL(nth(out, 2)), 0);
    ASSERT_NULL(L->open_handles);
    server_wait_ok(srv1);
    server_wait_ok(srv2);
    assert_clean(L);

    /* Binary body: bytevector chunks then nil. */
    static const unsigned char bin[] = { 255, 0, 13, 10, 65 };
    http_cfg_reset();
    g_http_cfg.body = bin;
    g_http_cfg.body_len = sizeof(bin);
    TestServer srvb = server_start(handler_http_cfg);
    define_url(L, "urlb", srvb.port, "/bin");
    out = eval_ok(
        L,
        "(run (lambda () "
        "  (let ((s (http:open urlb :binary #t))) "
        "    (unwind-protect "
        "      (let ((head (async-io:http-response s))) "
        "        (let ((b1 (async-io:http-read s)) "
        "              (b2 (async-io:http-read s))) "
        "          (list (alist-get 'status head) "
        "                (bytevector? b1) "
        "                (equal? b1 #u8(255 0 13 10 65)) "
        "                (null? b2)))) "
        "      (http:close s)))))");
    ASSERT_EQ(nth(out, 0), lisp_make_integer(200));
    ASSERT_EQ(nth(out, 1), LISP_TRUE);
    ASSERT_EQ(nth(out, 2), LISP_TRUE);
    ASSERT_EQ(nth(out, 3), LISP_TRUE);
    ASSERT_NULL(L->open_handles);
    server_wait_ok(srvb);
    assert_clean(L);

    /* UTF-8 split across two writes (inside é): text chunks reassemble. */
    static const unsigned char utf8_body[] = "h\xC3\xA9llo";
    http_cfg_reset();
    g_http_cfg.body = utf8_body;
    g_http_cfg.body_len = sizeof(utf8_body) - 1;
    g_http_cfg.split_body = 1;
    g_http_cfg.split_body_at = 2; /* after 'h' and the first byte of é */
    g_http_cfg.split_pause_ms = 60;
    TestServer srvu = server_start(handler_http_cfg);
    define_url(L, "urlu", srvu.port, "/utf8");
    out = eval_ok(
        L,
        "(run (lambda () "
        "  (let ((s (http:open urlu))) "
        "    (unwind-protect "
        "      (let ((head (async-io:http-response s))) "
        "        (let loop ((acc \"\")) "
        "          (let ((c (async-io:http-read s))) "
        "            (if (null? c) "
        "              (list (alist-get 'status head) acc) "
        "              (loop (concat acc c)))))) "
        "      (http:close s)))))");
    ASSERT_EQ(nth(out, 0), lisp_make_integer(200));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 1)), "h\xC3\xA9llo");
    ASSERT_NULL(L->open_handles);
    server_wait_ok(srvu);
    assert_clean(L);

    /* Cancelled stream: buffered/cancelled errors surface as :cancelled. */
    out = eval_ok(
        L,
        "(progn "
        "  (define s (http:open \"http://127.0.0.1:1/\")) "
        "  (http:cancel s) "
        "  (define rd (condition-case e (async-io:http-read s) "
        "               (network-error (error-data e)))) "
        "  (define rs (condition-case e (async-io:http-response s) "
        "               (network-error (error-data e)))) "
        "  (http:close s) "
        "  (list rd rs (length async::*ops*)))");
    ASSERT_EQ(nth(out, 0), lisp_make_keyword(L, ":cancelled"));
    ASSERT_EQ(nth(out, 1), lisp_make_keyword(L, ":cancelled"));
    ASSERT_EQ(LISP_INT_VAL(nth(out, 2)), 0);
    ASSERT_NULL(L->open_handles);
    assert_clean(L);

    lisp_free(L);
}

static void test_http_wrappers_timeouts(void)
{
    /* Headers stall 120 ms, then the body pauses another 120 ms. */
    static const unsigned char ok_body[] = "ok";
    http_cfg_reset();
    g_http_cfg.body = ok_body;
    g_http_cfg.body_len = sizeof(ok_body) - 1;
    g_http_cfg.stall_ms = 120;
    g_http_cfg.split_after_headers = 1;
    g_http_cfg.split_pause_ms = 120;
    TestServer srv = server_start(handler_http_cfg);

    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    setup_http_lisp(L);
    define_url(L, "url", srv.port, "/slow");

    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define s (http:open url)) "
        "  (define r0 (async-io:http-response s :timeout 0)) "
        "  (define r1 (run (lambda () (async-io:http-response s :timeout 20)))) "
        "  (define head (run (lambda () (async-io:http-response s :timeout 2000)))) "
        "  (define r2 (async-io:http-read s :timeout 0)) "
        "  (define r3 (run (lambda () (async-io:http-read s :timeout 20)))) "
        "  (define body (run (lambda () "
        "    (let loop ((acc \"\")) "
        "      (let ((c (async-io:http-read s :timeout 2000))) "
        "        (if (null? c) acc (loop (concat acc c)))))))) "
        "  (define ops (length async::*ops*)) "
        "  (http:close s) "
        "  (list r0 r1 (alist-get 'status head) r2 r3 body ops))");
    ASSERT_EQ(nth(out, 0), lisp_intern(L, "timeout"));
    ASSERT_EQ(nth(out, 1), lisp_intern(L, "timeout"));
    ASSERT_EQ(nth(out, 2), lisp_make_integer(200));
    ASSERT_EQ(nth(out, 3), lisp_intern(L, "timeout"));
    ASSERT_EQ(nth(out, 4), lisp_intern(L, "timeout"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 5)), "ok");
    ASSERT_EQ(LISP_INT_VAL(nth(out, 6)), 0);
    ASSERT_NULL(L->open_handles);
    server_wait_ok(srv);
    assert_clean(L);

    /* Request inactivity timeout still raises network-error :timeout through
       the wrapper; the server sees EOF once the stream is closed. */
    http_cfg_reset();
    g_http_cfg.wait_eof = 1;
    TestServer srv2 = server_start(handler_http_cfg);
    define_url(L, "url2", srv2.port, "/silent");
    out = eval_ok(
        L,
        "(progn "
        "  (define s2 (http:open url2 :timeout 50)) "
        "  (define err (run (lambda () "
        "    (condition-case e (async-io:http-response s2) "
        "      (network-error (list (error-data e) (error-message e))))))) "
        "  (http:close s2) "
        "  (list (car err) (string? (cadr err)) (length async::*ops*)))");
    ASSERT_EQ(nth(out, 0), lisp_make_keyword(L, ":timeout"));
    ASSERT_EQ(nth(out, 1), LISP_TRUE);
    ASSERT_EQ(LISP_INT_VAL(nth(out, 2)), 0);
    ASSERT_NULL(L->open_handles);
    server_wait_ok(srv2);
    assert_clean(L);

    lisp_free(L);
}

static void test_http_two_fibers_slow_and_fast(void)
{
    static const unsigned char fast_body[] = "fast";
    static const unsigned char slow_body[] = "slow";

    http_cfg_reset();
    g_http_cfg.body = slow_body;
    g_http_cfg.body_len = sizeof(slow_body) - 1;
    g_http_cfg.stall_ms = 150;
    TestServer slow_srv = server_start(handler_http_cfg);

    http_cfg_reset();
    g_http_cfg.body = fast_body;
    g_http_cfg.body_len = sizeof(fast_body) - 1;
    TestServer fast_srv = server_start(handler_http_cfg);

    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    setup_http_lisp(L);
    define_url(L, "slow-url", slow_srv.port, "/slow");
    define_url(L, "fast-url", fast_srv.port, "/fast");

    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define (fetch-one url) "
        "    (let ((s (http:open url))) "
        "      (unwind-protect "
        "        (let ((head (async-io:http-response s))) "
        "          (let loop ((acc \"\")) "
        "            (let ((c (async-io:http-read s))) "
        "              (if (null? c) "
        "                (list (alist-get 'status head) acc) "
        "                (loop (concat acc c)))))) "
        "        (http:close s)))) "
        "  (define slow-done #f) "
        "  (define fast-saw-slow-busy #f) "
        "  (define result (run (lambda () "
        "    (let ((f1 (spawn (lambda () "
        "                (let ((v (fetch-one slow-url))) "
        "                  (set! slow-done #t) v)))) "
        "          (f2 (spawn (lambda () (fetch-one fast-url))))) "
        "      (let ((fast (join f2))) "
        "        (set! fast-saw-slow-busy (not slow-done)) "
        "        (list fast (join f1))))))) "
        "  (list result fast-saw-slow-busy (length async::*ops*)))");
    LispObject *result = nth(out, 0);
    LispObject *fast = nth(result, 0);
    LispObject *slow = nth(result, 1);
    ASSERT_EQ(nth(fast, 0), lisp_make_integer(200));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(fast, 1)), "fast");
    ASSERT_EQ(nth(slow, 0), lisp_make_integer(200));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(slow, 1)), "slow");
    ASSERT_EQ(nth(out, 1), LISP_TRUE);
    ASSERT_EQ(LISP_INT_VAL(nth(out, 2)), 0);
    ASSERT_NULL(L->open_handles);
    server_wait_ok(fast_srv);
    server_wait_ok(slow_srv);
    assert_clean(L);

    /* with-timeout around a slow fetch: the body's unwind-protect closes the
       stream (server sees EOF), waits are dropped. */
    http_cfg_reset();
    g_http_cfg.wait_eof = 1;
    TestServer slow2 = server_start(handler_http_cfg);
    define_url(L, "slow2-url", slow2.port, "/stall");
    out = eval_ok(
        L,
        "(progn "
        "  (define (slow-fetch) "
        "    (let ((s (http:open slow2-url))) "
        "      (unwind-protect (async-io:http-response s) (http:close s)))) "
        "  (define r (run (lambda () "
        "    (condition-case e (with-timeout 30 (slow-fetch)) "
        "      (timeout-error (error-type e)))))) "
        "  (list r (length async::*ops*)))");
    ASSERT_EQ(nth(out, 0), lisp_intern(L, "timeout-error"));
    ASSERT_EQ(LISP_INT_VAL(nth(out, 1)), 0);
    ASSERT_NULL(L->open_handles);
    server_wait_ok(slow2);
    assert_clean(L);

    lisp_free(L);
}

/* async-io:http-request parity with blocking http:request over loopback
 * HTTP: results and exact error objects for the full option/output matrix. */
static void test_http_request_async_parity_matrix(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_http(L, 0);
    lisp_register_net(L, 0);
    lisp_register_fs(L);
    setup_lisp(L);
    define_http_request_helpers(L);

    LispObject *o;
    char url[128];
    static const unsigned char hello[] = "hello";

    /* 200 text. */
    http_cfg_reset();
    g_http_cfg.headers = "Content-Type: text/plain\r\nX-Test: yes\r\n";
    g_http_cfg.body = hello;
    g_http_cfg.body_len = sizeof(hello) - 1;
    TestServer srv = server_start_n(handler_http_cfg, 2);
    define_url(L, "url", srv.port, "/text");
    o = assert_http_request_parity(L, "(list url)", "200 text");
    ASSERT_EQ(nth(o, 0), lisp_intern(L, "ok"));
    ASSERT_EQ(LISP_INT_VAL(nth(o, 1)), 200);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(o, 4)), "hello");
    server_wait_ok(srv);

    /* 200 binary. */
    static const unsigned char bin[] = { 255, 0, 13, 10, 65 };
    http_cfg_reset();
    g_http_cfg.body = bin;
    g_http_cfg.body_len = sizeof(bin);
    srv = server_start_n(handler_http_cfg, 2);
    define_url(L, "url", srv.port, "/bin");
    o = assert_http_request_parity(L, "(list url :binary #t)", "200 binary");
    ASSERT_EQ(nth(o, 0), lisp_intern(L, "ok"));
    ASSERT_EQ(LISP_TYPE(nth(o, 4)), LISP_BYTEVECTOR);
    ASSERT_MEM_EQ(LISP_BYTEVECTOR_DATA(nth(o, 4)), bin, sizeof(bin));
    server_wait_ok(srv);

    /* 404 and 500 are ordinary results. */
    static const unsigned char missing[] = "missing";
    http_cfg_reset();
    g_http_cfg.status = "404 Not Found";
    g_http_cfg.body = missing;
    g_http_cfg.body_len = sizeof(missing) - 1;
    srv = server_start_n(handler_http_cfg, 2);
    define_url(L, "url", srv.port, "/missing");
    o = assert_http_request_parity(L, "(list url)", "404");
    ASSERT_EQ(nth(o, 0), lisp_intern(L, "ok"));
    ASSERT_EQ(LISP_INT_VAL(nth(o, 1)), 404);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(o, 4)), "missing");
    server_wait_ok(srv);

    static const unsigned char oops[] = "oops";
    http_cfg_reset();
    g_http_cfg.status = "500 Internal Server Error";
    g_http_cfg.body = oops;
    g_http_cfg.body_len = sizeof(oops) - 1;
    srv = server_start_n(handler_http_cfg, 2);
    define_url(L, "url", srv.port, "/boom");
    o = assert_http_request_parity(L, "(list url)", "500");
    ASSERT_EQ(nth(o, 0), lisp_intern(L, "ok"));
    ASSERT_EQ(LISP_INT_VAL(nth(o, 1)), 500);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(o, 4)), "oops");
    server_wait_ok(srv);

    /* POST with string and bytevector bodies (echoed back as the body). */
    srv = server_start_n(handler_http_echo_body, 2);
    define_url(L, "url", srv.port, "/echo");
    o = assert_http_request_parity(L, "(list url :method \"POST\" :body \"abc\")",
                                   "POST string body");
    ASSERT_EQ(nth(o, 0), lisp_intern(L, "ok"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(o, 4)), "abc");
    server_wait_ok(srv);

    srv = server_start_n(handler_http_echo_body, 2);
    define_url(L, "url", srv.port, "/echo-bin");
    o = assert_http_request_parity(
        L,
        "(list url :method \"POST\" :body #u8(0 1 2 255 10 13) :binary #t)",
        "POST bytevector body");
    ASSERT_EQ(nth(o, 0), lisp_intern(L, "ok"));
    ASSERT_EQ(LISP_TYPE(nth(o, 4)), LISP_BYTEVECTOR);
    ASSERT_EQ(LISP_BYTEVECTOR_LEN(nth(o, 4)), 6);
    ASSERT_MEM_EQ(LISP_BYTEVECTOR_DATA(nth(o, 4)), "\0\1\2\xff\n\r", 6);
    server_wait_ok(srv);

    /* Split UTF-8 across response chunks (inside the é). */
    static const unsigned char utf8_body[] = "h\xC3\xA9llo";
    http_cfg_reset();
    g_http_cfg.body = utf8_body;
    g_http_cfg.body_len = sizeof(utf8_body) - 1;
    g_http_cfg.split_body = 1;
    g_http_cfg.split_body_at = 2;
    g_http_cfg.split_pause_ms = 30;
    srv = server_start_n(handler_http_cfg, 2);
    define_url(L, "url", srv.port, "/utf8");
    o = assert_http_request_parity(L, "(list url)", "split UTF-8");
    ASSERT_EQ(nth(o, 0), lisp_intern(L, "ok"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(o, 4)), "h\xC3\xA9llo");
    server_wait_ok(srv);

    /* :max-body cap error. */
    static const unsigned char long_body[] = "0123456789";
    http_cfg_reset();
    g_http_cfg.body = long_body;
    g_http_cfg.body_len = sizeof(long_body) - 1;
    srv = server_start_n(handler_http_cfg, 2);
    define_url(L, "url", srv.port, "/big");
    o = assert_http_request_parity(L, "(list url :max-body 4)",
                                   "max-body limit");
    ASSERT_EQ(nth(o, 0), lisp_intern(L, "error"));
    ASSERT_EQ(nth(o, 1), lisp_intern(L, "network-error"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(o, 2)), "response body exceeds the cap");
    ASSERT_EQ(nth(o, 3), lisp_make_keyword(L, ":body-limit"));
    server_wait_ok(srv);

    /* :max-body nil removes the 4 MiB default cap. */
    const size_t big_len = 4u * 1024u * 1024u + 16u;
    unsigned char *big_body = malloc(big_len);
    ASSERT_NOT_NULL(big_body);
    memset(big_body, 'x', big_len);
    g_big_body = big_body;
    g_big_len = big_len;
    srv = server_start_n(handler_http_big, 2);
    define_url(L, "url", srv.port, "/uncapped");
    o = assert_http_request_parity(L, "(list url :max-body nil :binary #t)",
                                   "max-body nil uncapped");
    ASSERT_EQ(nth(o, 0), lisp_intern(L, "ok"));
    ASSERT_EQ(LISP_TYPE(nth(o, 4)), LISP_BYTEVECTOR);
    ASSERT_EQ(LISP_BYTEVECTOR_LEN(nth(o, 4)), big_len);
    server_wait_ok(srv);
    free(big_body);
    g_big_body = NULL;
    g_big_len = 0;

    /* :max-body 0 is refused by the parser (validation, no I/O). */
    o = assert_http_request_parity(
        L, "(list \"http://127.0.0.1:1/\" :max-body 0)", "max-body 0");
    ASSERT_EQ(nth(o, 0), lisp_intern(L, "error"));
    ASSERT_EQ(nth(o, 1), lisp_intern(L, "program-error"));

    /* :output to an output string port. */
    static const unsigned char out_body[] = "outbody";
    http_cfg_reset();
    g_http_cfg.body = out_body;
    g_http_cfg.body_len = sizeof(out_body) - 1;
    srv = server_start_n(handler_http_cfg, 2);
    define_url(L, "url", srv.port, "/out");
    o = eval_ok(
        L,
        "(progn "
        "  (define p1 (open-output-string)) "
        "  (define p2 (open-output-string)) "
        "  (define b (http:request url :output p1)) "
        "  (define a (run (lambda () (async-io:http-request url :output p2)))) "
        "  (list (equal? (alist-get 'status b) (alist-get 'status a)) "
        "        (null? (alist-get 'body b)) "
        "        (null? (alist-get 'body a)) "
        "        (equal? (get-output-string p1) \"outbody\") "
        "        (equal? (get-output-string p2) \"outbody\")))");
    for (int i = 0; i < 5; i++)
        ASSERT_EQ(nth(o, i), LISP_TRUE);
    server_wait_ok(srv);

    /* :output to a file stream. */
    const char *out1_path = "async_io_req_out1.tmp";
    const char *out2_path = "async_io_req_out2.tmp";
    remove(out1_path);
    remove(out2_path);
    static const unsigned char file_body[] = "filebody";
    http_cfg_reset();
    g_http_cfg.body = file_body;
    g_http_cfg.body_len = sizeof(file_body) - 1;
    srv = server_start_n(handler_http_cfg, 2);
    define_url(L, "url", srv.port, "/fileout");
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
        "               (run (lambda () (async-io:http-request url :output f))) "
        "               (close f)))) "
        "  (list (equal? (alist-get 'status b) (alist-get 'status a)) "
        "        (null? (alist-get 'body b)) "
        "        (null? (alist-get 'body a)) "
        "        (equal? (utf8->string-lossy (fs:read-file out1)) \"filebody\") "
        "        (equal? (fs:read-file out1) (fs:read-file out2))))");
    for (int i = 0; i < 5; i++)
        ASSERT_EQ(nth(o, i), LISP_TRUE);
    server_wait_ok(srv);
    remove(out1_path);
    remove(out2_path);

    /* :output write failure (read-only file stream) matches the blocking
       stream-error. */
    const char *ro_path = "async_io_req_ro.tmp";
    FILE *rof = fopen(ro_path, "wb");
    ASSERT_NOT_NULL(rof);
    fputs("seed", rof);
    fclose(rof);
    define_string(L, "ro-path", ro_path);
    static const unsigned char ro_body[] = "body";
    http_cfg_reset();
    g_http_cfg.body = ro_body;
    g_http_cfg.body_len = sizeof(ro_body) - 1;
    srv = server_start_n(handler_http_cfg, 2);
    define_url(L, "url", srv.port, "/roout");
    o = eval_ok(
        L,
        "(progn "
        "  (define f1 (fs:open ro-path \"r\")) "
        "  (define f2 (fs:open ro-path \"r\")) "
        "  (define rb (request-outcome "
        "               (lambda () (http:request url :output f1)))) "
        "  (define ra (request-outcome "
        "               (lambda () "
        "                 (run (lambda () "
        "                   (async-io:http-request url :output f2)))))) "
        "  (close f1) "
        "  (close f2) "
        "  (list (equal? rb ra) rb ra))");
    ASSERT_EQ(nth(o, 0), LISP_TRUE);
    LispObject *rb = nth(o, 1);
    ASSERT_EQ(nth(rb, 0), lisp_intern(L, "error"));
    ASSERT_EQ(nth(rb, 1), lisp_intern(L, "stream-error"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(rb, 2)),
                  "http:request: output stream write failed");
    server_wait_ok(srv);
    remove(ro_path);

    /* Closed :output stream (validation, no I/O). */
    const char *closed_path = "async_io_req_closed.tmp";
    FILE *cf = fopen(closed_path, "wb");
    ASSERT_NOT_NULL(cf);
    fputs("x", cf);
    fclose(cf);
    define_string(L, "closed-path", closed_path);
    o = eval_ok(
        L,
        "(progn "
        "  (define f (fs:open closed-path \"w\")) "
        "  (close f) "
        "  (define b (request-outcome "
        "              (lambda () (http:request \"http://127.0.0.1:1/\" "
        "                            :output f)))) "
        "  (define a (request-outcome "
        "              (lambda () "
        "                (run (lambda () (async-io:http-request "
        "                            \"http://127.0.0.1:1/\" :output f)))))) "
        "  (list (equal? b a) b))");
    ASSERT_EQ(nth(o, 0), LISP_TRUE);
    ASSERT_EQ(nth(nth(o, 1), 0), lisp_intern(L, "error"));
    ASSERT_EQ(nth(nth(o, 1), 1), lisp_intern(L, "stream-error"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(nth(o, 1), 2)),
                  "http: :output stream is closed");
    remove(closed_path);

    /* Invalid URL (validation, no I/O). */
    o = assert_http_request_parity(L, "(list \"not-a-url\")", "invalid URL");
    ASSERT_EQ(nth(o, 0), lisp_intern(L, "error"));
    ASSERT_EQ(nth(o, 1), lisp_intern(L, "network-error"));
    ASSERT_EQ(nth(o, 3), lisp_make_keyword(L, ":url"));

    /* Redirect chain across three origins; final URL reported. */
    int p1 = 0, p2 = 0, p3 = 0;
    int l1 = listen_loopback_fd(&p1);
    int l2 = listen_loopback_fd(&p2);
    int l3 = listen_loopback_fd(&p3);
    char u1[128], u2[128], u3[128];
    snprintf(u1, sizeof(u1), "http://127.0.0.1:%d/r1", p1);
    snprintf(u2, sizeof(u2), "http://127.0.0.1:%d/r2", p2);
    snprintf(u3, sizeof(u3), "http://127.0.0.1:%d/r3", p3);
    memset(&g_redirect, 0, sizeof(g_redirect));
    g_redirect.location = u2;
    TestServer s1 = spawn_server_fd(l1, p1, handler_http_redirect, 2);
    memset(&g_redirect, 0, sizeof(g_redirect));
    g_redirect.location = u3;
    TestServer s2 = spawn_server_fd(l2, p2, handler_http_redirect, 2);
    static const unsigned char final_body[] = "final";
    http_cfg_reset();
    g_http_cfg.body = final_body;
    g_http_cfg.body_len = sizeof(final_body) - 1;
    TestServer s3 = spawn_server_fd(l3, p3, handler_http_cfg, 2);
    define_string(L, "url", u1);
    o = assert_http_request_parity(L, "(list url)", "redirect chain");
    ASSERT_EQ(nth(o, 0), lisp_intern(L, "ok"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(o, 3)), u3);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(o, 4)), "final");
    server_wait_ok(s1);
    server_wait_ok(s2);
    server_wait_ok(s3);

    /* Cross-origin redirect drops :secret-headers (and Authorization). */
    int q1 = 0, q2 = 0;
    int m1 = listen_loopback_fd(&q1);
    int m2 = listen_loopback_fd(&q2);
    char v1[128], v2[128];
    snprintf(v1, sizeof(v1), "http://127.0.0.1:%d/start", q1);
    snprintf(v2, sizeof(v2), "http://127.0.0.1:%d/final", q2);
    memset(&g_redirect, 0, sizeof(g_redirect));
    g_redirect.location = v2;
    g_redirect.expect = "Authorization: Bearer tok";
    g_redirect.expect2 = "X-Secret: hide";
    TestServer so = spawn_server_fd(m1, q1, handler_http_redirect, 2);
    memset(&g_redirect, 0, sizeof(g_redirect));
    g_redirect.expect = "X-Public: yes";
    g_redirect.forbid = "Authorization:";
    g_redirect.forbid2 = "X-Secret:";
    TestServer sf = spawn_server_fd(m2, q2, handler_http_final_check, 2);
    define_string(L, "url", v1);
    o = assert_http_request_parity(
        L,
        "(list url :headers '((\"Authorization\" . \"Bearer tok\") "
        "(\"X-Secret\" . \"hide\") (\"X-Public\" . \"yes\")) "
        ":secret-headers '(\"X-Secret\"))",
        "cross-origin secret headers");
    ASSERT_EQ(nth(o, 0), lisp_intern(L, "ok"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(o, 3)), v2);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(o, 4)), "final");
    server_wait_ok(so);
    server_wait_ok(sf);

    /* :max-redirects limit error (server redirects to itself). */
    int rp = 0;
    int rl = listen_loopback_fd(&rp);
    char ru[128];
    snprintf(ru, sizeof(ru), "http://127.0.0.1:%d/loop", rp);
    memset(&g_redirect, 0, sizeof(g_redirect));
    g_redirect.location = ru;
    TestServer sr = spawn_server_fd(rl, rp, handler_http_redirect, 4);
    define_string(L, "url", ru);
    o = assert_http_request_parity(L, "(list url :max-redirects 1)",
                                   "max-redirects limit");
    ASSERT_EQ(nth(o, 0), lisp_intern(L, "error"));
    ASSERT_EQ(nth(o, 1), lisp_intern(L, "network-error"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(o, 2)), "too many redirects (limit 1)");
    ASSERT_EQ(nth(o, 3), lisp_make_keyword(L, ":redirect"));
    server_wait_ok(sr);

    /* :async nil on the wrapper is overridden (last value wins). */
    http_cfg_reset();
    g_http_cfg.body = hello;
    g_http_cfg.body_len = sizeof(hello) - 1;
    srv = server_start_n(handler_http_cfg, 2);
    define_url(L, "url", srv.port, "/async-override");
    o = assert_http_request_parity(L, "(list url :async nil)",
                                   "async override");
    ASSERT_EQ(nth(o, 0), lisp_intern(L, "ok"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(o, 4)), "hello");
    server_wait_ok(srv);

    /* Inactivity :timeout error. */
    http_cfg_reset();
    g_http_cfg.body = hello;
    g_http_cfg.body_len = sizeof(hello) - 1;
    g_http_cfg.stall_ms = 200;
    srv = server_start_n(handler_http_cfg, 2);
    define_url(L, "url", srv.port, "/timeout");
    o = assert_http_request_parity(L, "(list url :timeout 50)",
                                   "inactivity timeout");
    ASSERT_EQ(nth(o, 0), lisp_intern(L, "error"));
    ASSERT_EQ(nth(o, 1), lisp_intern(L, "network-error"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(o, 2)), "request timed out after 50 ms");
    ASSERT_EQ(nth(o, 3), lisp_make_keyword(L, ":timeout"));
    server_wait_ok(srv);

    /* :timeout 0 disables the inactivity budget; a stalled reply completes. */
    static const unsigned char ok_body[] = "ok";
    http_cfg_reset();
    g_http_cfg.body = ok_body;
    g_http_cfg.body_len = sizeof(ok_body) - 1;
    g_http_cfg.stall_ms = 120;
    srv = server_start_n(handler_http_cfg, 2);
    define_url(L, "url", srv.port, "/timeout0");
    o = assert_http_request_parity(L, "(list url :timeout 0)",
                                   "timeout 0 disabled budget");
    ASSERT_EQ(nth(o, 0), lisp_intern(L, "ok"));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(o, 4)), "ok");
    server_wait_ok(srv);

    assert_ops_empty(L);
    ASSERT_NULL(L->open_handles);
    assert_clean(L);
    lisp_free(L);
}

/* async-io:http-request inside fibers: concurrency, with-timeout cancel,
 * interrupt/resume, per-interpreter waits, lisp_free and the C API. */
static void test_http_request_async_wrapper_fibers(void)
{
    static const unsigned char fast_body[] = "fast";
    static const unsigned char slow_body[] = "slow";
    http_cfg_reset();
    g_http_cfg.body = slow_body;
    g_http_cfg.body_len = sizeof(slow_body) - 1;
    g_http_cfg.stall_ms = 150;
    TestServer slow = server_start(handler_http_cfg);
    http_cfg_reset();
    g_http_cfg.body = fast_body;
    g_http_cfg.body_len = sizeof(fast_body) - 1;
    TestServer fast = server_start(handler_http_cfg);

    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    setup_http_lisp(L);
    define_url(L, "slow-url", slow.port, "/slow");
    define_url(L, "fast-url", fast.port, "/fast");

    /* Two concurrent wrapper requests progress independently. */
    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define slow-done #f) "
        "  (define fast-saw-slow-busy #f) "
        "  (define result (run (lambda () "
        "    (let ((f1 (spawn (lambda () "
        "                (let ((v (async-io:http-request slow-url))) "
        "                  (set! slow-done #t) v)))) "
        "          (f2 (spawn (lambda () (async-io:http-request fast-url))))) "
        "      (let ((fast (join f2))) "
        "        (set! fast-saw-slow-busy (not slow-done)) "
        "        (list fast (join f1))))))) "
        "  (list (alist-get 'status (car result)) "
        "        (alist-get 'body (car result)) "
        "        (alist-get 'status (car (cdr result))) "
        "        (alist-get 'body (car (cdr result))) "
        "        fast-saw-slow-busy "
        "        (length async::*ops*)))");
    ASSERT_EQ(LISP_INT_VAL(nth(out, 0)), 200);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 1)), "fast");
    ASSERT_EQ(LISP_INT_VAL(nth(out, 2)), 200);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 3)), "slow");
    ASSERT_EQ(nth(out, 4), LISP_TRUE);
    ASSERT_EQ(LISP_INT_VAL(nth(out, 5)), 0);
    ASSERT_NULL(L->open_handles);
    server_wait_ok(fast);
    server_wait_ok(slow);
    assert_clean(L);

    /* with-timeout cancels the wrapper's fiber at await; its unwind-protect
       closes the request handle, frees the request and drops waits. */
    http_cfg_reset();
    g_http_cfg.wait_eof = 1;
    TestServer stalled = server_start(handler_http_cfg);
    define_url(L, "stall-url", stalled.port, "/stall");
    out = eval_ok(
        L,
        "(progn "
        "  (define r (run (lambda () "
        "    (condition-case e "
        "      (with-timeout 30 (async-io:http-request stall-url)) "
        "      (timeout-error (error-type e)))))) "
        "  (list r (length async::*ops*)))");
    ASSERT_EQ(nth(out, 0), lisp_intern(L, "timeout-error"));
    ASSERT_EQ(LISP_INT_VAL(nth(out, 1)), 0);
    ASSERT_NULL(L->open_handles);
    server_wait_ok(stalled);
    assert_clean(L);

    /* Interrupt escaping run leaves the wrapper's fiber suspended; the next
       run resumes it and completes. */
    static const unsigned char late_body[] = "late";
    http_cfg_reset();
    g_http_cfg.body = late_body;
    g_http_cfg.body_len = sizeof(late_body) - 1;
    g_http_cfg.stall_ms = 250;
    TestServer late_srv = server_start(handler_http_cfg);
    define_url(L, "late-url", late_srv.port, "/late");
    eval_ok(
        L,
        "(define int-f (spawn (lambda () (async-io:http-request late-url))))");
    LispObject *int_out = NULL;
    ASSERT_EQ(lisp_try_eval_string(
                  L,
                  "(run (lambda () (join int-f)) "
                  "  (list (cons :poll-fn "
                  "    (lambda (handles ms) (test-trigger-interrupt) nil))))",
                  &int_out),
              LISP_SIGNALED);
    ASSERT_EQ(LISP_ERROR_TYPE(int_out), sym_interrupt_error);
    ASSERT_EQ(L->interrupted, 0);
    ASSERT_EQ(eval_ok(L, "(fiber-state int-f)"),
              lisp_make_keyword(L, ":suspended"));
    ASSERT_EQ(LISP_INT_VAL(eval_ok(L, "(length async::*ops*)")), 1);
    out = eval_ok(
        L,
        "(let ((r (run (lambda () (join int-f))))) "
        "  (list (alist-get 'status r) (alist-get 'body r)))");
    ASSERT_EQ(LISP_INT_VAL(nth(out, 0)), 200);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(out, 1)), "late");
    ASSERT_EQ(eval_ok(L, "(fiber-state int-f)"),
              lisp_make_keyword(L, ":fulfilled"));
    assert_ops_empty(L);
    ASSERT_NULL(L->open_handles);
    server_wait_ok(late_srv);
    assert_clean(L);

    /* C API lisp_try_eval_string driving run with the wrapper. */
    static const unsigned char capi_body[] = "capi";
    http_cfg_reset();
    g_http_cfg.body = capi_body;
    g_http_cfg.body_len = sizeof(capi_body) - 1;
    TestServer capi_srv = server_start(handler_http_cfg);
    define_url(L, "capi-url", capi_srv.port, "/capi");
    LispObject *capi_out = NULL;
    ASSERT_EQ(lisp_try_eval_string(
                  L,
                  "(run (lambda () "
                  "  (let ((r (async-io:http-request capi-url))) "
                  "    (list (alist-get 'status r) (alist-get 'body r)))))",
                  &capi_out),
              LISP_OK);
    ASSERT_EQ(LISP_INT_VAL(nth(capi_out, 0)), 200);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(capi_out, 1)), "capi");
    assert_ops_empty(L);
    ASSERT_NULL(L->open_handles);
    server_wait_ok(capi_srv);
    assert_clean(L);

    /* Per-interpreter waits: a suspended wrapper fiber's wait record lives
       only in its interpreter; cancelling it closes the request (the server
       sees EOF). */
    http_cfg_reset();
    g_http_cfg.wait_eof = 1;
    TestServer iso_srv = server_start(handler_http_cfg);
    Lisp *L1 = lisp_new();
    Lisp *L2 = lisp_new();
    ASSERT_NOT_NULL(L1);
    ASSERT_NOT_NULL(L2);
    setup_http_lisp(L1);
    setup_http_lisp(L2);
    define_url(L1, "url", iso_srv.port, "/iso");
    eval_ok(L1,
            "(define iso-f (spawn (lambda () (async-io:http-request url))))");
    eval_ok(L1, "(drain)");
    ASSERT_EQ(LISP_INT_VAL(eval_ok(L1, "(length async::*ops*)")), 1);
    ASSERT_EQ(LISP_INT_VAL(eval_ok(L2, "(length async::*ops*)")), 0);
    eval_ok(L1, "(cancel iso-f)");
    assert_ops_empty(L1);
    ASSERT_NULL(L1->open_handles);
    server_wait_ok(iso_srv);
    assert_clean(L1);
    assert_clean(L2);
    lisp_free(L1);
    lisp_free(L2);

    /* lisp_free() with a suspended wrapper fiber closes its request handle
       (the server sees EOF). */
    http_cfg_reset();
    g_http_cfg.wait_eof = 1;
    TestServer free_srv = server_start(handler_http_cfg);
    Lisp *Lf = lisp_new();
    ASSERT_NOT_NULL(Lf);
    setup_http_lisp(Lf);
    define_url(Lf, "url", free_srv.port, "/free");
    eval_ok(Lf,
            "(define f (spawn (lambda () (async-io:http-request url))))");
    eval_ok(Lf, "(drain)");
    ASSERT_NOT_NULL(Lf->open_handles);
    lisp_free(Lf);
    server_wait_ok(free_srv);

    lisp_free(L);
}

/* ---------------------------------------------------------------- */
/* The §5 HTTP fiber app over real loopback HTTP                    */
/* ---------------------------------------------------------------- */

static void test_section5_fiber_app(void)
{
    static const unsigned char body[] = "hello world";
    http_cfg_reset();
    g_http_cfg.body = body;
    g_http_cfg.body_len = sizeof(body) - 1;
    g_http_cfg.split_after_headers = 1;
    g_http_cfg.split_pause_ms = 2;
    TestServer good_srv = server_start(handler_http_cfg);

    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    setup_http_lisp(L);
    define_url(L, "good-url", good_srv.port, "/doc");

    /* The §5 app: http:open + the async-io wrappers + unwind-protect
       http:close. The byte counter is accumulated in the loop body because
       ditty's do evaluates step expressions sequentially (a dependent step
       such as (+ n (string-length chunk)) would read the updated chunk). */
    eval_ok(L,
            "(define (fetch url) "
            "  (condition-case err "
            "      (let ((s (http:open url))) "
            "        (unwind-protect "
            "            (let ((status (alist-get 'status (http-response s)))) "
            "              (do ((chunk (http-read s) (http-read s)) "
            "                   (n 0 n)) "
            "                  ((null? chunk) (list url status n)) "
            "                (set! n (+ n (string-length chunk))))) "
            "          (http:close s))) "
            "    (network-error (list url 'failed (error-message err)))))");

    define_string(L, "bad-url", "http://127.0.0.1:1/");

    LispObject *out = eval_ok(
        L,
        "(progn "
        "  (define app-result (run (lambda () "
        "    (let ((f1 (spawn (lambda () (fetch good-url)))) "
        "          (f2 (spawn (lambda () (fetch bad-url))))) "
        "      (with-timeout 3000 (list (join f1) (join f2))))))) "
        "  (list app-result (length async::*ops*)))");
    LispObject *app = nth(out, 0);
    LispObject *good = nth(app, 0);
    LispObject *bad = nth(app, 1);
    char good_url_c[128];
    snprintf(good_url_c, sizeof(good_url_c), "http://127.0.0.1:%d/doc",
             good_srv.port);
    ASSERT_STR_EQ(LISP_STR_VAL(nth(good, 0)), good_url_c);
    /* good result: (url 200 11) */
    ASSERT_EQ(nth(good, 1), lisp_make_integer(200));
    ASSERT_EQ(nth(good, 2), lisp_make_integer(11));
    ASSERT_STR_EQ(LISP_STR_VAL(nth(bad, 0)), "http://127.0.0.1:1/");
    ASSERT_EQ(nth(bad, 1), lisp_intern(L, "failed"));
    ASSERT_EQ(LISP_TYPE(nth(bad, 2)), LISP_STRING);
    ASSERT_TRUE(LISP_STR_VAL(nth(bad, 2))[0] != '\0');
    ASSERT_EQ(LISP_INT_VAL(nth(out, 1)), 0);
    ASSERT_NULL(L->open_handles);
    assert_clean(L);

    server_wait_ok(good_srv);

    /* with-timeout cancels the slow fetch and its unwind-protect closes the
       stream (the server sees EOF). */
    http_cfg_reset();
    g_http_cfg.wait_eof = 1;
    TestServer slow_srv = server_start(handler_http_cfg);
    define_url(L, "slow-url", slow_srv.port, "/slow");
    out = eval_ok(
        L,
        "(progn "
        "  (define r (run (lambda () "
        "    (condition-case e (with-timeout 30 (fetch slow-url)) "
        "      (timeout-error (error-type e)))))) "
        "  (list r (length async::*ops*)))");
    ASSERT_EQ(nth(out, 0), lisp_intern(L, "timeout-error"));
    ASSERT_EQ(LISP_INT_VAL(nth(out, 1)), 0);
    ASSERT_NULL(L->open_handles);
    server_wait_ok(slow_srv);
    assert_clean(L);

    lisp_free(L);
}

#endif /* !_WIN32 */

int main(void)
{
    printf("test_async_io:\n");
#ifndef _WIN32
    RUN_TEST(test_net_wrappers_loopback);
    RUN_TEST(test_async_net_write_fiber);
    RUN_TEST(test_write_step_per_interpreter);
    RUN_TEST(test_net_step_direct);
#if defined(DITTY_TLS_MBEDTLS)
    RUN_TEST(test_tls_wrappers_cancel_and_failure);
#endif
    RUN_TEST(test_http_wrappers_stream_and_parity);
    RUN_TEST(test_http_wrappers_timeouts);
    RUN_TEST(test_http_two_fibers_slow_and_fast);
    RUN_TEST(test_http_request_async_parity_matrix);
    RUN_TEST(test_http_request_async_wrapper_fibers);
    RUN_TEST(test_section5_fiber_app);
#endif
    RUN_TEST(test_grants_and_load_independence);
    RUN_TEST(test_run_terminal_wait_without_tty_grant);
    RUN_TEST(test_handle_await_immediate_and_barriers);
    RUN_TEST(test_handle_await_timeout_and_ready_wins);
    RUN_TEST(test_handle_await_multi_waiter_and_close);
    RUN_TEST(test_handle_await_cancel_and_with_timeout);
    RUN_TEST(test_handle_await_background_persistence);
    RUN_TEST(test_handle_await_interrupt);
    RUN_TEST(test_handle_await_exit_unwinds_cleanups);
    RUN_TEST(test_run_waits_and_timers);
    RUN_TEST(test_interpreters_do_not_share_waits);
    RUN_TEST(test_c_api_drives_run_with_wrapper);
    TEST_SUMMARY();
    return 0;
}
