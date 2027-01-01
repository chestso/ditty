/* test_eval_machine.c - Evaluator machine (Stage 1) C API invariants:
 * deep non-tail recursion is heap-bounded, drive state is clean after
 * signals/exit, lisp_apply/lisp_eval nested drives work, and a tail loop
 * observes the interrupt flag.
 */

#include "flare_testkit.h"
#include "../include/lisp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void test_deep_non_tail_recursion_no_c_stack_growth(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    LispObject *out = NULL;

    ASSERT_EQ(lisp_try_eval_string(L,
                                   "(progn (define (deep n) "
                                   "         (if (= n 0) 0 (+ 1 (deep (- n 1))))) "
                                   "       (deep 100000))",
                                   &out),
              LISP_OK);
    ASSERT_EQ(LISP_INT_VAL(out), 100000);

    ASSERT_NULL(L->machine);
    ASSERT_NULL(L->call_stack);
    ASSERT_EQ(L->call_stack_depth, 0);
    ASSERT_NULL(L->macro_expansion);
    ASSERT_NULL(L->eval_frame);

    lisp_free(L);
}

static void test_drive_state_clean_after_signal_and_exit(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    LispObject *out = NULL;

    ASSERT_EQ(lisp_try_eval_string(L, "(error \"boom\")", &out), LISP_SIGNALED);
    ASSERT_EQ(LISP_TYPE(out), LISP_ERROR);
    ASSERT_NULL(L->machine);
    ASSERT_NULL(L->call_stack);
    ASSERT_EQ(L->call_stack_depth, 0);
    ASSERT_NULL(L->macro_expansion);
    ASSERT_NULL(L->eval_frame);

    /* The interpreter stays usable after a signaled drive. */
    ASSERT_EQ(lisp_try_eval_string(L, "(+ 1 2)", &out), LISP_OK);
    ASSERT_EQ(LISP_INT_VAL(out), 3);

    /* exit unwinds through a cleanup and still leaves the drive clean. */
    ASSERT_EQ(lisp_try_eval_string(L,
                                   "(progn (define cleaned 0) "
                                   "       (unwind-protect (exit 3) (set! cleaned 1)))",
                                   &out),
              LISP_EXIT);
    ASSERT_EQ(LISP_INT_VAL(out), 3);
    ASSERT_NULL(L->machine);
    ASSERT_NULL(L->call_stack);
    ASSERT_EQ(L->call_stack_depth, 0);
    ASSERT_NULL(L->eval_frame);

    ASSERT_EQ(lisp_try_eval_string(L, "cleaned", &out), LISP_OK);
    ASSERT_EQ(LISP_INT_VAL(out), 1);

    lisp_free(L);
}

static void test_lisp_apply_lambda_tail_recursion(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    LispObject *out = NULL;

    ASSERT_EQ(lisp_try_eval_string(L,
                                   "(define (count n acc) "
                                   "  (if (= n 0) acc (count (- n 1) (+ acc 1))))",
                                   &out),
              LISP_OK);
    ASSERT_EQ(lisp_try_eval_string(L, "count", &out), LISP_OK);
    LispObject *fn = out;

    LispObject *args = lisp_make_cons(lisp_make_integer(100000),
                                      lisp_make_cons(lisp_make_integer(0), NIL));
    ASSERT_EQ(lisp_try_apply(L, fn, args, lisp_env(L), &out), LISP_OK);
    ASSERT_EQ(LISP_INT_VAL(out), 100000);
    ASSERT_NULL(L->machine);
    ASSERT_EQ(L->call_stack_depth, 0);

    /* lisp_apply's own validation messages stay distinct. */
    ASSERT_EQ(lisp_try_apply(L, NIL, NIL, lisp_env(L), &out), LISP_SIGNALED);
    ASSERT_EQ(LISP_ERROR_TYPE(out), sym_type_error);
    ASSERT_STR_EQ(LISP_ERROR_MESSAGE(out), "lisp_apply: nil is not a function");

    lisp_free(L);
}

static LispObject *builtin_nested_eval(Lisp *L, LispObject *args, Environment *env)
{
    LispObject *expr = lisp_car(args);
    return lisp_eval(L, expr, env);
}

static void test_nested_lisp_eval_from_builtin(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    LispObject *out = NULL;

    env_define_local(lisp_env(L), LISP_SYM_VAL(lisp_intern(L, "test-nested-eval")),
                     lisp_make_builtin(builtin_nested_eval, "test-nested-eval"), NULL);

    ASSERT_EQ(lisp_try_eval_string(L, "(test-nested-eval '(+ 40 2))", &out), LISP_OK);
    ASSERT_EQ(LISP_INT_VAL(out), 42);

    /* A raise inside the nested drive propagates to the enclosing handler
     * with the call stack restored. */
    ASSERT_EQ(lisp_try_eval_string(L,
                                   "(condition-case e "
                                   "    (test-nested-eval '(error \"inner-boom\")) "
                                   "  (error (error-message e)))",
                                   &out),
              LISP_OK);
    ASSERT_STR_EQ(LISP_STR_VAL(out), "inner-boom");
    ASSERT_NULL(L->machine);
    ASSERT_EQ(L->call_stack_depth, 0);
    ASSERT_NULL(L->call_stack);

    /* An uncaught nested raise leaves the drive clean too. */
    ASSERT_EQ(lisp_try_eval_string(L, "(test-nested-eval '(error \"outer-boom\"))", &out),
              LISP_SIGNALED);
    ASSERT_STR_EQ(LISP_ERROR_MESSAGE(out), "outer-boom");
    ASSERT_NULL(L->machine);
    ASSERT_NULL(L->call_stack);
    ASSERT_NULL(L->macro_expansion);

    lisp_free(L);
}

static void test_macro_expansion_context_restored_after_error(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    LispObject *out = NULL;

    ASSERT_EQ(lisp_try_eval_string(L, "(defmacro me-boom () (error \"macro-boom\"))", &out),
              LISP_OK);
    ASSERT_EQ(lisp_try_eval_string(L, "(condition-case e (me-boom) (error 'caught))", &out),
              LISP_OK);
    ASSERT_EQ(out, lisp_intern(L, "caught"));
    ASSERT_NULL(L->macro_expansion);
    ASSERT_NULL(L->machine);
    ASSERT_EQ(L->call_stack_depth, 0);

    /* An uncaught macro body raise also restores the context. */
    ASSERT_EQ(lisp_try_eval_string(L, "(me-boom)", &out), LISP_SIGNALED);
    ASSERT_STR_EQ(LISP_ERROR_MESSAGE(out), "macro-boom");
    ASSERT_NULL(L->macro_expansion);
    ASSERT_NULL(L->call_stack);

    /* Ordinary backquote + hygiene still work afterward. */
    ASSERT_EQ(lisp_try_eval_string(L, "(equal? `(a ,(+ 1 1)) '(a 2))", &out), LISP_OK);
    ASSERT_EQ(out, LISP_TRUE);

    lisp_free(L);
}

static LispObject *builtin_trigger_interrupt(Lisp *L, LispObject *args, Environment *env)
{
    (void)args;
    (void)env;
    lisp_interrupt(L);
    return NIL;
}

static void test_tail_loop_interrupt_check(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    LispObject *out = NULL;

    env_define_local(lisp_env(L), LISP_SYM_VAL(lisp_intern(L, "test-trigger-interrupt")),
                     lisp_make_builtin(builtin_trigger_interrupt, "test-trigger-interrupt"), NULL);

    ASSERT_EQ(lisp_try_eval_string(L,
                                   "(progn "
                                   "  (define (loop n) "
                                   "    (if (= n 0) 'done "
                                   "        (progn (if (= n 100) (test-trigger-interrupt) nil) "
                                   "               (loop (- n 1))))) "
                                   "  (condition-case e (loop 100000) "
                                   "    (interrupt-error 'caught)))",
                                   &out),
              LISP_OK);
    ASSERT_EQ(out, lisp_intern(L, "caught"));
    ASSERT_EQ(L->interrupted, 0);
    ASSERT_NULL(L->machine);
    ASSERT_EQ(L->call_stack_depth, 0);

    lisp_free(L);
}

int main(void)
{
    RUN_TEST(test_deep_non_tail_recursion_no_c_stack_growth);
    RUN_TEST(test_drive_state_clean_after_signal_and_exit);
    RUN_TEST(test_lisp_apply_lambda_tail_recursion);
    RUN_TEST(test_nested_lisp_eval_from_builtin);
    RUN_TEST(test_macro_expansion_context_restored_after_error);
    RUN_TEST(test_tail_loop_interrupt_check);
    TEST_SUMMARY();
    return 0;
}
