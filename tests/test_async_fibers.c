/* test_async_fibers.c - Stage 2 fiber runtime C invariants:
 * interpreter state stays clean across suspension/completion/abort, deep
 * call stacks park and resume, C islands report the barrier name, interrupt
 * and exit propagate out of fibers, and the C API can drive run().
 */

#include "flare_testkit.h"
#include "../include/lisp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef DITTY_TEST_SRCDIR
#define DITTY_TEST_SRCDIR ".."
#endif

static void assert_clean(Lisp *L)
{
    ASSERT_NULL(L->machine);
    ASSERT_NULL(L->call_stack);
    ASSERT_EQ(L->call_stack_depth, 0);
    ASSERT_NULL(L->eval_frame);
    ASSERT_NULL(L->macro_expansion);
}

static LispObject *eval_ok(Lisp *L, const char *code)
{
    LispObject *out = NULL;
    ASSERT_EQ(lisp_try_eval_string(L, code, &out), LISP_OK);
    return out;
}

static void setup_async(Lisp *L)
{
    const char *dirs[] = { DITTY_TEST_SRCDIR "/lisp" };
    lisp_set_load_path(L, dirs, 1);
    eval_ok(L, "(progn (require 'async) (use-package 'async))");
}

static void test_fiber_suspension_leaves_interpreter_clean(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    setup_async(L);

    LispObject *out = eval_ok(L,
                              "(progn "
                              "  (define bg-p (make-promise)) "
                              "  (define bg-f (spawn (lambda () (await bg-p)))) "
                              "  (run (lambda () 'root-done)))");
    ASSERT_EQ(out, lisp_intern(L, "root-done"));
    assert_clean(L);

    out = eval_ok(L, "(fiber-state bg-f)");
    ASSERT_EQ(out, lisp_make_keyword(L, ":suspended"));
    assert_clean(L);

    out = eval_ok(L, "(progn (resolve bg-p 5) (run (lambda () (join bg-f))))");
    ASSERT_EQ(LISP_TYPE(out), LISP_INTEGER);
    ASSERT_EQ(LISP_INT_VAL(out), 5);
    assert_clean(L);

    out = eval_ok(L, "(fiber-state bg-f)");
    ASSERT_EQ(out, lisp_make_keyword(L, ":fulfilled"));
    assert_clean(L);

    lisp_free(L);
}

static void test_deep_parked_call_stack_resumes(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    setup_async(L);

    eval_ok(L,
            "(define (deep-await-p n p) "
            "  (if (= n 0) (await p) (+ 1 (deep-await-p (- n 1) p))))");

    LispObject *out = eval_ok(L,
                              "(run (lambda () "
                              "  (let ((p (make-promise))) "
                              "    (spawn (lambda () (resolve p 0))) "
                              "    (deep-await-p 2000 p))))");
    ASSERT_EQ(LISP_TYPE(out), LISP_INTEGER);
    ASSERT_EQ(LISP_INT_VAL(out), 2000);
    assert_clean(L);

    lisp_free(L);
}

static LispObject *builtin_fiber_nested_eval(Lisp *L, LispObject *args, Environment *env)
{
    LispObject *expr = lisp_car(args);
    return lisp_eval(L, expr, env);
}

static void test_c_island_barrier_names_the_boundary(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    setup_async(L);

    env_define_local(lisp_env(L), LISP_SYM_VAL(lisp_intern(L, "test-fiber-nested-eval")),
                     lisp_make_builtin(builtin_fiber_nested_eval, "test-fiber-nested-eval"), NULL);

    LispObject *out = eval_ok(L,
                              "(run (lambda () "
                              "  (let ((p (make-promise))) "
                              "    (condition-case e "
                              "        (test-fiber-nested-eval '(await p)) "
                              "      (program-error (list (error-type e) (error-message e)))))))");
    ASSERT_EQ(LISP_TYPE(out), LISP_CONS);
    ASSERT_EQ(LISP_CAR(out), lisp_intern(L, "program-error"));
    LispObject *msg = LISP_CAR(LISP_CDR(out));
    ASSERT_EQ(LISP_TYPE(msg), LISP_STRING);
    ASSERT_STR_EQ(LISP_STR_VAL(msg),
                  "async:await: cannot suspend across C boundary 'test-fiber-nested-eval'");
    assert_clean(L);

    lisp_free(L);
}

static LispObject *builtin_trigger_interrupt(Lisp *L, LispObject *args, Environment *env)
{
    (void)args;
    (void)env;
    lisp_interrupt(L);
    return NIL;
}

static void test_fiber_interrupt_aborts_and_propagates(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    setup_async(L);

    env_define_local(lisp_env(L), LISP_SYM_VAL(lisp_intern(L, "test-trigger-interrupt")),
                     lisp_make_builtin(builtin_trigger_interrupt, "test-trigger-interrupt"), NULL);

    eval_ok(L,
            "(define (fiber-loop n) "
            "  (if (= n 0) 'done "
            "      (progn (if (= n 100) (test-trigger-interrupt) nil) "
            "             (fiber-loop (- n 1)))))");
    eval_ok(L, "(define fiber-int-f (spawn (lambda () (fiber-loop 100000))))");

    LispObject *out = NULL;
    ASSERT_EQ(lisp_try_eval_string(L, "(drain)", &out), LISP_SIGNALED);
    ASSERT_EQ(LISP_TYPE(out), LISP_ERROR);
    ASSERT_EQ(LISP_ERROR_TYPE(out), sym_interrupt_error);
    ASSERT_EQ(L->interrupted, 0);
    assert_clean(L);

    out = eval_ok(L, "(fiber-state fiber-int-f)");
    ASSERT_EQ(out, lisp_make_keyword(L, ":aborted"));

    out = eval_ok(L, "(condition-case e (join fiber-int-f) (interrupt-error (error-type e)))");
    ASSERT_EQ(out, lisp_intern(L, "interrupt-error"));
    assert_clean(L);

    /* The interpreter is reusable after the aborted fiber. */
    out = eval_ok(L, "(run (lambda () 7))");
    ASSERT_EQ(LISP_TYPE(out), LISP_INTEGER);
    ASSERT_EQ(LISP_INT_VAL(out), 7);
    assert_clean(L);

    lisp_free(L);
}

static void test_fiber_exit_unwinds_cleanups(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    setup_async(L);

    eval_ok(L, "(define exit-cleaned #f)");

    LispObject *out = NULL;
    ASSERT_EQ(lisp_try_eval_string(L,
                                   "(run (lambda () "
                                   "  (unwind-protect (exit 7) (set! exit-cleaned #t))))",
                                   &out),
              LISP_EXIT);
    ASSERT_EQ(LISP_INT_VAL(out), 7);
    assert_clean(L);

    out = eval_ok(L, "exit-cleaned");
    ASSERT_EQ(out, LISP_TRUE);

    lisp_free(L);
}

static void test_c_api_drives_run_lambda(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    setup_async(L);

    LispObject *fn = eval_ok(L, "(lambda () (run (lambda () 11)))");
    LispObject *out = NULL;
    ASSERT_EQ(lisp_try_apply(L, fn, NIL, lisp_env(L), &out), LISP_OK);
    ASSERT_EQ(LISP_TYPE(out), LISP_INTEGER);
    ASSERT_EQ(LISP_INT_VAL(out), 11);
    assert_clean(L);

    lisp_free(L);
}

int main(void)
{
    RUN_TEST(test_fiber_suspension_leaves_interpreter_clean);
    RUN_TEST(test_deep_parked_call_stack_resumes);
    RUN_TEST(test_c_island_barrier_names_the_boundary);
    RUN_TEST(test_fiber_interrupt_aborts_and_propagates);
    RUN_TEST(test_fiber_exit_unwinds_cleanups);
    RUN_TEST(test_c_api_drives_run_lambda);
    TEST_SUMMARY();
    return 0;
}
