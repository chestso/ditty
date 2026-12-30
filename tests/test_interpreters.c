/* test_interpreters.c - Multiple independent interpreters, lisp_free handles,
 * and the interrupt flag.
 */

#include "flare_testkit.h"
#include "../include/lisp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <io.h>
#else
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#endif

static void test_two_interpreters_define_one_name_differently(void)
{
    Lisp *a = lisp_new();
    Lisp *b = lisp_new();
    ASSERT_NOT_NULL(a);
    ASSERT_NOT_NULL(b);

    LispObject *out = NULL;

    ASSERT_EQ(lisp_try_eval_string(a, "(define x 1)", &out), LISP_OK);
    ASSERT_EQ(lisp_try_eval_string(b, "(define x 2)", &out), LISP_OK);
    ASSERT_EQ(lisp_try_eval_string(a, "x", &out), LISP_OK);
    ASSERT_EQ(LISP_INT_VAL(out), 1);
    ASSERT_EQ(lisp_try_eval_string(b, "x", &out), LISP_OK);
    ASSERT_EQ(LISP_INT_VAL(out), 2);

    ASSERT_EQ(lisp_try_eval_string(a, "(define (f y) (+ y 10))", &out), LISP_OK);
    ASSERT_EQ(lisp_try_eval_string(b, "(define (f y) (* y 10))", &out), LISP_OK);
    ASSERT_EQ(lisp_try_eval_string(a, "(f 3)", &out), LISP_OK);
    ASSERT_EQ(LISP_INT_VAL(out), 13);
    ASSERT_EQ(lisp_try_eval_string(b, "(f 3)", &out), LISP_OK);
    ASSERT_EQ(LISP_INT_VAL(out), 30);

    /* A binding made in one interpreter is invisible in the other. */
    ASSERT_EQ(lisp_try_eval_string(b, "(define only-in-b 7)", &out), LISP_OK);
    ASSERT_EQ(lisp_try_eval_string(a, "(bound? 'only-in-b)", &out), LISP_OK);
    ASSERT_EQ(out, NIL);
    ASSERT_EQ(lisp_try_eval_string(b, "(bound? 'only-in-b)", &out), LISP_OK);
    ASSERT_EQ(out, LISP_TRUE);

    /* Symbol tables are per interpreter; well-known symbols are shared. */
    ASSERT_TRUE(lisp_intern(a, "ordinary-name") != lisp_intern(b, "ordinary-name"));
    ASSERT_EQ(lisp_intern(a, "if"), sym_if);
    ASSERT_EQ(lisp_intern(b, "if"), sym_if);

    lisp_free(a);
    lisp_free(b);
}

static void test_lisp_copy_between_interpreters(void)
{
    Lisp *a = lisp_new();
    Lisp *b = lisp_new();
    ASSERT_NOT_NULL(a);
    ASSERT_NOT_NULL(b);
    Environment *eb = lisp_env(b);
    LispObject *out = NULL;
    LispObject *copy;

    /* Lists, strings and symbols are copied into the destination. */
    ASSERT_EQ(lisp_try_eval_string(a, "(list 1 2 \"three\" 'four)", &out), LISP_OK);
    copy = lisp_copy(b, out);
    ASSERT_NOT_NULL(copy);
    env_define(eb, LISP_SYM_VAL(lisp_intern(b, "copied")), copy, pkg_user);
    ASSERT_EQ(lisp_try_eval_string(b, "(equal? copied (list 1 2 \"three\" 'four))", &out),
              LISP_OK);
    ASSERT_EQ(out, LISP_TRUE);

    /* Vectors and hash tables too. */
    ASSERT_EQ(lisp_try_eval_string(a, "#(1 2 3)", &out), LISP_OK);
    copy = lisp_copy(b, out);
    ASSERT_NOT_NULL(copy);
    env_define(eb, LISP_SYM_VAL(lisp_intern(b, "copied-v")), copy, pkg_user);
    ASSERT_EQ(lisp_try_eval_string(b, "(equal? copied-v #(1 2 3))", &out), LISP_OK);
    ASSERT_EQ(out, LISP_TRUE);

    ASSERT_EQ(lisp_try_eval_string(
                  a, "(progn (define h (make-hash-table)) (hash-set! h \"k\" 42) h)", &out),
              LISP_OK);
    copy = lisp_copy(b, out);
    ASSERT_NOT_NULL(copy);
    env_define(eb, LISP_SYM_VAL(lisp_intern(b, "copied-h")), copy, pkg_user);
    ASSERT_EQ(lisp_try_eval_string(b, "(hash-ref copied-h \"k\")", &out), LISP_OK);
    ASSERT_EQ(LISP_INT_VAL(out), 42);

    /* Cycles terminate and preserve identity. */
    ASSERT_EQ(lisp_try_eval_string(a, "(progn (define c (list 1)) (set-cdr! c c) c)", &out),
              LISP_OK);
    copy = lisp_copy(b, out);
    ASSERT_NOT_NULL(copy);
    ASSERT_EQ(LISP_CDR(copy), copy);
    ASSERT_EQ(LISP_INT_VAL(LISP_CAR(copy)), 1);

    /* Functions are refused. */
    ASSERT_EQ(lisp_try_eval_string(a, "(lambda (x) x)", &out), LISP_OK);
    ASSERT_NULL(lisp_copy(b, out));

    lisp_free(a);
    lisp_free(b);
}

static void test_bytevector_c_api(void)
{
    ASSERT_EQ(sizeof(LispObject), 24);

    Lisp *L = lisp_new();
    Lisp *L2 = lisp_new();
    ASSERT_NOT_NULL(L);
    ASSERT_NOT_NULL(L2);

    LispObject *bv = lisp_make_bytevector(3);
    ASSERT_EQ(LISP_TYPE(bv), LISP_BYTEVECTOR);
    ASSERT_EQ(LISP_BYTEVECTOR_LEN(bv), 3);
    LISP_BYTEVECTOR_DATA(bv)
    [0] = 65;
    LISP_BYTEVECTOR_DATA(bv)
    [1] = 0;
    LISP_BYTEVECTOR_DATA(bv)
    [2] = 255;

    LispObject *out = NULL;
    ASSERT_EQ(lisp_try_eval_string(L, "(equal? #u8(65 0 255) (bytevector 65 0 255))",
                                   &out),
              LISP_OK);
    ASSERT_EQ(out, LISP_TRUE);

    LispObject *copy = lisp_copy(L2, bv);
    ASSERT_NOT_NULL(copy);
    ASSERT_EQ(LISP_BYTEVECTOR_LEN(copy), 3);
    ASSERT_TRUE(LISP_BYTEVECTOR_DATA(copy) != LISP_BYTEVECTOR_DATA(bv));
    ASSERT_EQ(LISP_BYTEVECTOR_DATA(copy)[2], 255);

    lisp_free(L);
    lisp_free(L2);
}

static void test_lisp_free_closes_handles(void)
{
    const char *path = "test-interpreters-handle.tmp";
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_fs(L);

    char code[256];
    snprintf(code, sizeof(code), "(fs:open \"%s\" \"w\")", path);
    LispObject *out = NULL;
    ASSERT_EQ(lisp_try_eval_string(L, code, &out), LISP_OK);
    ASSERT_EQ(LISP_TYPE(out), LISP_FILE_STREAM);

    FILE *fp = LISP_FILE_FP(out);
    ASSERT_NOT_NULL(fp);
#ifdef _WIN32
    int fd = _fileno(fp);
#else
    int fd = fileno(fp);
#endif
    ASSERT_TRUE(fd >= 0);

    lisp_free(L);

    /* lisp_free() closed the stream and cleared its slot. */
    ASSERT_NULL(LISP_FILE_FP(out));
#ifdef _WIN32
    ASSERT_TRUE(_get_osfhandle(fd) == -1);
#else
    ASSERT_TRUE(fcntl(fd, F_GETFD) == -1);
#endif
    remove(path);
}

static void test_lisp_free_after_explicit_close(void)
{
    const char *path = "test-interpreters-handle2.tmp";
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_fs(L);

    char code[320];
    snprintf(code, sizeof(code),
             "(progn (define f (fs:open \"%s\" \"w\")) (close f))", path);
    LispObject *out = NULL;
    ASSERT_EQ(lisp_try_eval_string(L, code, &out), LISP_OK);

    /* lisp_free must not double-close a stream already closed by `close`. */
    lisp_free(L);
    remove(path);
}

static Lisp *g_interrupt_target = NULL;

#ifndef _WIN32
static void interrupt_alarm(int sig)
{
    (void)sig;
    lisp_interrupt(g_interrupt_target);
}
#else
static DWORD WINAPI interrupt_thread(LPVOID arg)
{
    Sleep(50);
    lisp_interrupt((Lisp *)arg);
    return 0;
}
#endif

static void test_interrupt_stops_endless_loop(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    LispObject *out = NULL;

#ifdef _WIN32
    HANDLE thread = CreateThread(NULL, 0, interrupt_thread, L, 0, NULL);
    ASSERT_TRUE(thread != NULL);
    LispStatus st = lisp_try_eval_string(L, "(do () (#f))", &out);
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
#else
    g_interrupt_target = L;
    struct sigaction sa, old;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = interrupt_alarm;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    sigaction(SIGALRM, &sa, &old);
    alarm(1);
    LispStatus st = lisp_try_eval_string(L, "(do () (#f))", &out);
    alarm(0);
    sigaction(SIGALRM, &old, NULL);
#endif

    ASSERT_EQ(st, LISP_SIGNALED);
    ASSERT_EQ(LISP_TYPE(out), LISP_ERROR);
    ASSERT_NOT_NULL(LISP_ERROR_MESSAGE(out));
    ASSERT_TRUE(strstr(LISP_ERROR_MESSAGE(out), "Interrupted") != NULL);
    ASSERT_EQ(LISP_ERROR_TYPE(out), sym_interrupt_error);

    /* The flag was consumed; the interpreter is usable again. */
    out = NULL;
    ASSERT_EQ(lisp_try_eval_string(L, "(+ 20 22)", &out), LISP_OK);
    ASSERT_EQ(LISP_INT_VAL(out), 42);

    lisp_free(L);
}

#ifndef DITTY_TEST_SRCDIR
#define DITTY_TEST_SRCDIR ".."
#endif

static LispObject *builtin_stop_interpreter(Lisp *L, LispObject *args,
                                            Environment *env)
{
    (void)args;
    (void)env;
    lisp_interrupt(L);
    lisp_check_interrupt(L);
    return NIL; /* not reached */
}

static void test_interrupt_flag_checked_directly(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    LispObject *out = NULL;

    /* The interrupt is a typed condition, not a bare simple-error, so a
     * handler can tell the user's abort apart from a program failure. */
    L->interrupted = 1;
    ASSERT_EQ(lisp_try_eval_string(L, "(+ 1 2)", &out), LISP_SIGNALED);
    ASSERT_EQ(LISP_ERROR_TYPE(out), sym_interrupt_error);
    ASSERT_EQ(L->interrupted, 0);
    ASSERT_EQ(lisp_interrupt_pending(L), 0);

    /* A catch-all handler sees the type; interrupt-error? identifies it,
     * including for an interrupt raised from inside a builtin. */
    LispObject *stopper =
        lisp_make_builtin(builtin_stop_interpreter, "stop-interpreter");
    env_define(lisp_env(L), LISP_SYM_VAL(lisp_intern(L, "stop-interpreter")),
               stopper, pkg_user);
    ASSERT_EQ(lisp_try_eval_string(
                  L,
                  "(condition-case e (stop-interpreter) "
                  "  (error (list (error-type e) "
                  "               (interrupt-error? e) "
                  "               (interrupt-error? 42))))",
                  &out),
              LISP_OK);
    ASSERT_EQ(lisp_car(out), sym_interrupt_error);
    ASSERT_EQ(lisp_car(lisp_cdr(out)), LISP_TRUE);
    ASSERT_EQ(lisp_car(lisp_cdr(lisp_cdr(out))), NIL);
    ASSERT_EQ(lisp_interrupt_pending(L), 0);

    /* Re-signaling from a catch-all propagates the same object outward. */
    ASSERT_EQ(lisp_try_eval_string(
                  L,
                  "(condition-case outer "
                  "  (condition-case inner (stop-interpreter) "
                  "    (error (if (interrupt-error? inner) "
                  "             (signal inner) 'swallowed))) "
                  "  (interrupt-error (error-type outer)))",
                  &out),
              LISP_OK);
    ASSERT_EQ(out, sym_interrupt_error);

    /* The interpreter stays usable after an interrupt. */
    ASSERT_EQ(lisp_try_eval_string(L, "(+ 1 2)", &out), LISP_OK);
    ASSERT_EQ(LISP_INT_VAL(out), 3);

    /* lisp_interrupt_pending reports an unconsumed request. */
    lisp_interrupt(L);
    ASSERT_EQ(lisp_interrupt_pending(L), 1);
    ASSERT_EQ(lisp_try_eval_string(L, "(+ 1 2)", &out), LISP_SIGNALED);
    ASSERT_EQ(lisp_interrupt_pending(L), 0);
    out = NULL;
    ASSERT_EQ(lisp_try_eval_string(L, "(+ 1 2)", &out), LISP_OK);
    ASSERT_EQ(LISP_INT_VAL(out), 3);

    /* terminal:event-loop re-signals the user's Ctrl-C instead of returning
     * it as an ordinary loop error. The loop's :on-start thunk signals the
     * interrupt; the opts alist is built with cons so the thunk is a real
     * lambda value, not quoted data. No terminal input is needed. */
    const char *dir = DITTY_TEST_SRCDIR "/lisp";
    lisp_set_load_path(L, &dir, 1);
    lisp_register_tty(L);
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

static void test_macro_hygiene_c_api(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    LispObject *out = NULL;

    ASSERT_EQ(lisp_try_eval_string(L, "(defmacro hq-inner (x) `(quote ,x))", &out), LISP_OK);
    ASSERT_EQ(lisp_try_eval_string(L, "(defmacro hq-outer () `(hq-inner probe))", &out), LISP_OK);

    /* Quote strips aliases: the C host receives the ordinary interned symbol. */
    ASSERT_EQ(lisp_try_eval_string(L, "(hq-outer)", &out), LISP_OK);
    ASSERT_EQ(LISP_TYPE(out), LISP_SYMBOL);
    ASSERT_EQ(out, lisp_intern(L, "probe"));
    ASSERT_TRUE(LISP_SYM_VAL(out)->base == NULL);
    ASSERT_TRUE(LISP_SYM_VAL(out)->uninterned == 0);

    /* Gensyms are distinct uninterned symbol objects. */
    ASSERT_EQ(lisp_try_eval_string(L, "(list (gensym) (gensym))", &out), LISP_OK);
    LispObject *g1 = LISP_CAR(out);
    LispObject *g2 = LISP_CAR(LISP_CDR(out));
    ASSERT_EQ(LISP_TYPE(g1), LISP_SYMBOL);
    ASSERT_EQ(LISP_TYPE(g2), LISP_SYMBOL);
    ASSERT_TRUE(g1 != g2);
    ASSERT_TRUE(LISP_SYM_VAL(g1)->base == NULL);
    ASSERT_TRUE(LISP_SYM_VAL(g1)->uninterned == 1);
    ASSERT_TRUE(LISP_SYM_VAL(g2)->uninterned == 1);

    /* Quote keeps a gensym symbol as itself. */
    ASSERT_EQ(lisp_try_eval_string(L, "(let ((g (gensym))) (eval (list 'quote g)))", &out), LISP_OK);
    ASSERT_EQ(LISP_TYPE(out), LISP_SYMBOL);
    ASSERT_TRUE(LISP_SYM_VAL(out)->base == NULL);
    ASSERT_TRUE(LISP_SYM_VAL(out)->uninterned == 1);

    lisp_free(L);
}

int main(void)
{
    RUN_TEST(test_two_interpreters_define_one_name_differently);
    RUN_TEST(test_lisp_copy_between_interpreters);
    RUN_TEST(test_bytevector_c_api);
    RUN_TEST(test_lisp_free_closes_handles);
    RUN_TEST(test_lisp_free_after_explicit_close);
    RUN_TEST(test_interrupt_stops_endless_loop);
    RUN_TEST(test_interrupt_flag_checked_directly);
    RUN_TEST(test_macro_hygiene_c_api);
    TEST_SUMMARY();
    return 0;
}
