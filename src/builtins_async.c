/* builtins_async.c - internal fiber runtime primitives.
 *
 * The public async API (await, spawn, join, cancel, run, with-timeout) lives
 * in lisp/async.lisp and is built on these internal core builtins. They are
 * named with a leading `%` and carry no public docstrings; the Lisp wrapper
 * provides user-facing validation and messages.
 */

#include "builtins_internal.h"
#include "fiber_internal.h"

static LispObject *require_fiber(Lisp *L, LispObject *arg, const char *who)
{
    if (arg == NULL || LISP_TYPE(arg) != LISP_FIBER) {
        char msg[128];
        snprintf(msg, sizeof(msg), "%s: expected a fiber", who);
        return lisp_raise_typed(L, sym_type_error, msg);
    }
    return arg;
}

static LispObject *builtin_fiber_make(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_2("%fiber-make");
    LispObject *thunk = lisp_car(args);
    LispObject *result = lisp_car(lisp_cdr(args));
    if (LISP_TYPE(thunk) != LISP_LAMBDA && LISP_TYPE(thunk) != LISP_BUILTIN)
        return lisp_raise_typed(L, sym_type_error, "%fiber-make: expected a function");
    return lisp_fiber_make(L, thunk, result);
}

static LispObject *builtin_fiber_question(Lisp *L, LispObject *args, Environment *env)
{
    (void)L;
    (void)env;
    CHECK_ARGS_1("%fiber?");
    LispObject *arg = lisp_car(args);
    return (arg != NULL && LISP_TYPE(arg) == LISP_FIBER) ? LISP_TRUE : NIL;
}

static LispObject *builtin_fiber_state(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("%fiber-state");
    LispObject *fiber = require_fiber(L, lisp_car(args), "%fiber-state");
    return lisp_fiber_state_keyword(L, fiber);
}

static LispObject *builtin_fiber_start(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("%fiber-start");
    LispObject *fiber = require_fiber(L, lisp_car(args), "%fiber-start");
    return lisp_fiber_start(L, fiber);
}

static LispObject *builtin_fiber_resume_value(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_3("%fiber-resume-value");
    LispObject *fiber = require_fiber(L, lisp_car(args), "%fiber-resume-value");
    LispObject *token = lisp_car(lisp_cdr(args));
    LispObject *value = lisp_car(lisp_cdr(lisp_cdr(args)));
    return lisp_fiber_resume_value(L, fiber, token, value);
}

static LispObject *builtin_fiber_resume_error(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_3("%fiber-resume-error");
    LispObject *fiber = require_fiber(L, lisp_car(args), "%fiber-resume-error");
    LispObject *token = lisp_car(lisp_cdr(args));
    LispObject *error = lisp_car(lisp_cdr(lisp_cdr(args)));
    if (error == NULL || LISP_TYPE(error) != LISP_ERROR)
        return lisp_raise_typed(L, sym_type_error, "%fiber-resume-error: expected an error object");
    return lisp_fiber_resume_error(L, fiber, token, error);
}

static LispObject *builtin_fiber_suspend(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("%fiber-suspend!");
    LispObject *token = lisp_car(args);
    if (token == NIL)
        return lisp_raise_typed(L, sym_program_error, "%fiber-suspend!: token must not be nil");
    return lisp_fiber_suspend(L, token);
}

static LispObject *builtin_fiber_current(Lisp *L, LispObject *args, Environment *env)
{
    (void)args;
    (void)env;
    return lisp_fiber_current(L);
}

static LispObject *builtin_fiber_cancel(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_2("%fiber-cancel!");
    LispObject *fiber = require_fiber(L, lisp_car(args), "%fiber-cancel!");
    LispObject *error = lisp_car(lisp_cdr(args));
    if (error == NULL || LISP_TYPE(error) != LISP_ERROR)
        return lisp_raise_typed(L, sym_type_error, "%fiber-cancel!: expected an error object");
    return lisp_fiber_cancel(L, fiber, error);
}

static LispObject *builtin_fiber_value(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("%fiber-value");
    LispObject *fiber = require_fiber(L, lisp_car(args), "%fiber-value");
    return lisp_fiber_value(fiber);
}

static LispObject *builtin_fiber_error(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("%fiber-error");
    LispObject *fiber = require_fiber(L, lisp_car(args), "%fiber-error");
    return lisp_fiber_error(fiber);
}

static LispObject *builtin_fiber_result(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("%fiber-result");
    LispObject *fiber = require_fiber(L, lisp_car(args), "%fiber-result");
    return lisp_fiber_result(fiber);
}

static LispObject *builtin_fiber_active(Lisp *L, LispObject *args, Environment *env)
{
    (void)args;
    (void)env;
    return lisp_fiber_active(L) ? LISP_TRUE : NIL;
}

void register_async_builtins(Lisp *L, Environment *env)
{
    REGISTER("%fiber-make", builtin_fiber_make);
    REGISTER("%fiber?", builtin_fiber_question);
    REGISTER("%fiber-state", builtin_fiber_state);
    REGISTER("%fiber-start", builtin_fiber_start);
    REGISTER("%fiber-resume-value", builtin_fiber_resume_value);
    REGISTER("%fiber-resume-error", builtin_fiber_resume_error);
    REGISTER("%fiber-suspend!", builtin_fiber_suspend);
    REGISTER("%fiber-current", builtin_fiber_current);
    REGISTER("%fiber-cancel!", builtin_fiber_cancel);
    REGISTER("%fiber-value", builtin_fiber_value);
    REGISTER("%fiber-error", builtin_fiber_error);
    REGISTER("%fiber-result", builtin_fiber_result);
    REGISTER("%fiber-active?", builtin_fiber_active);
}
