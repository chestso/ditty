#include "builtins_internal.h"
#include "native_builtins.h"

static LispObject *builtin_function_params(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("function-params");
    LispObject *arg = lisp_car(args);
    if (LISP_TYPE(arg) == LISP_LAMBDA) {
        return LISP_LAMBDA_PARAMS(arg) ? LISP_LAMBDA_PARAMS(arg) : NIL;
    }
    if (LISP_TYPE(arg) == LISP_MACRO) {
        return LISP_MACRO_PARAMS(arg) ? LISP_MACRO_PARAMS(arg) : NIL;
    }
    return lisp_raise_typed(L, sym_type_error, "function-params requires a lambda or macro");
}

static LispObject *builtin_function_body(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("function-body");
    LispObject *arg = lisp_car(args);
    if (LISP_TYPE(arg) == LISP_LAMBDA) {
        return LISP_LAMBDA_BODY(arg) ? LISP_LAMBDA_BODY(arg) : NIL;
    }
    if (LISP_TYPE(arg) == LISP_MACRO) {
        return LISP_MACRO_BODY(arg) ? LISP_MACRO_BODY(arg) : NIL;
    }
    return lisp_raise_typed(L, sym_type_error, "function-body requires a lambda or macro");
}

static LispObject *builtin_function_name(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("function-name");
    LispObject *arg = lisp_car(args);
    if (LISP_TYPE(arg) == LISP_LAMBDA) {
        return LISP_LAMBDA_NAME(arg) ? lisp_make_string(LISP_LAMBDA_NAME(arg)) : NIL;
    }
    if (LISP_TYPE(arg) == LISP_MACRO) {
        return LISP_MACRO_NAME(arg) ? lisp_make_string(LISP_MACRO_NAME(arg)) : NIL;
    }
    if (LISP_TYPE(arg) == LISP_BUILTIN) {
        return LISP_BUILTIN_NAME(arg) ? lisp_make_string(LISP_BUILTIN_NAME(arg)) : NIL;
    }
    return lisp_raise_typed(L, sym_type_error, "function-name requires a lambda, macro, or builtin");
}

static LispObject *builtin_documentation(Lisp *L, LispObject *args, Environment *env)
{
    if (args == NIL) {
        return lisp_raise_typed(L, sym_program_error, "documentation requires at least 1 argument");
    }

    LispObject *symbol = lisp_car(args);

    if (LISP_TYPE(symbol) != LISP_SYMBOL) {
        return lisp_raise_typed(L, sym_type_error, "documentation requires a symbol");
    }

    /* Docstrings live on bindings; resolve the same way evaluation does. */
    const char *doc = lisp_resolve_documentation(L, env, LISP_SYM_VAL(symbol));
    return doc ? lisp_make_string(doc) : NIL;
}

static LispObject *builtin_bound_question(Lisp *L, LispObject *args, Environment *env)
{
    CHECK_ARGS_1("bound?");

    LispObject *symbol = lisp_car(args);

    if (LISP_TYPE(symbol) != LISP_SYMBOL) {
        return lisp_raise_typed(L, sym_type_error, "bound? requires a symbol");
    }

    return lisp_resolve_binding(L, env, LISP_SYM_VAL(symbol)) != NULL ? LISP_TRUE : NIL;
}

static LispObject *builtin_set_documentation_bang(Lisp *L, LispObject *args, Environment *env)
{
    CHECK_ARGS_2("set-documentation!");

    LispObject *symbol = lisp_car(args);
    LispObject *docstring = lisp_car(lisp_cdr(args));

    if (LISP_TYPE(symbol) != LISP_SYMBOL) {
        return lisp_raise_typed(L, sym_type_error, "set-documentation! first argument must be a symbol");
    }

    if (LISP_TYPE(docstring) != LISP_STRING) {
        return lisp_raise_typed(L, sym_type_error, "set-documentation! second argument must be a string");
    }

    Binding *binding = lisp_resolve_binding(L, env, LISP_SYM_VAL(symbol));
    if (binding == NULL) {
        char msg[256];
        snprintf(msg, sizeof(msg), "set-documentation!: undefined symbol: %s",
                 LISP_SYM_VAL(symbol)->name);
        return lisp_raise_typed(L, sym_unbound_variable, msg);
    }
    if (binding->owner != NULL && binding->owner->sealed) {
        char msg[256];
        snprintf(msg, sizeof(msg), "set-documentation!: package '%s' is sealed",
                 binding->owner->name->name);
        return lisp_raise_typed(L, sym_package_error, msg);
    }
    binding->docstring = GC_strdup(LISP_STR_VAL(docstring));
    if (binding->value != NULL && binding->value != NIL) {
        if (LISP_TYPE(binding->value) == LISP_LAMBDA)
            LISP_LAMBDA_DOCSTRING(binding->value) = binding->docstring;
        else if (LISP_TYPE(binding->value) == LISP_MACRO)
            LISP_MACRO_DOCSTRING(binding->value) = binding->docstring;
    }

    return LISP_TRUE;
}

LispObject *lisp_check_eval_args(Lisp *L, LispObject *args)
{
    if (args == NIL)
        return lisp_raise_typed(L, sym_program_error, "eval requires 1 argument");
    return lisp_car(args);
}

static LispObject *builtin_eval(Lisp *L, LispObject *args, Environment *env)
{
    LispObject *expr = lisp_check_eval_args(L, args);

    /* Evaluate the expression in the current environment */
    return lisp_eval(L, expr, env);
}

static LispObject *builtin_exit(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    int code = 0;
    if (args != NIL) {
        LispObject *arg = lisp_car(args);
        if (LISP_TYPE(arg) == LISP_INTEGER) {
            code = (int)LISP_INT_VAL(arg);
        } else if (LISP_TYPE(arg) == LISP_NUMBER) {
            code = (int)LISP_NUM_VAL(arg);
        } else {
            return lisp_raise_typed(L, sym_type_error, "exit: argument must be a number");
        }
    }
    /* Unwind to the host's lisp_try_* boundary, running cleanups. */
    lisp_exit(L, code);
}

/* Signals `interrupt-error` when the user interrupted evaluation
 * (Ctrl-C in the REPL, or the host's lisp_interrupt()). Use it from a
 * catch-all handler that should not swallow the user's abort:

   (condition-case err
     (do-work)
     (error (if (interrupt-error? err)
              (signal err)
            (recover-from err)))) */
static LispObject *builtin_interrupt_error_question(Lisp *L, LispObject *args,
                                                    Environment *env)
{
    CHECK_ARGS_1("interrupt-error?");
    (void)L;
    (void)env;
    LispObject *e = lisp_car(args);
    return (LISP_TYPE(e) == LISP_ERROR &&
            LISP_ERROR_TYPE(e) == sym_interrupt_error)
               ? LISP_TRUE
               : NIL;
}

void register_functions_builtins(Lisp *L, Environment *env)
{
    REGISTER("function-params", builtin_function_params);
    REGISTER("function-body", builtin_function_body);
    REGISTER("function-name", builtin_function_name);
    REGISTER("documentation", builtin_documentation);
    REGISTER("bound?", builtin_bound_question);
    REGISTER("set-documentation!", builtin_set_documentation_bang);
    REGISTER_NATIVE("eval", builtin_eval, LISP_NATIVE_EVAL);
    REGISTER("exit", builtin_exit);
    REGISTER("quit", builtin_exit);
    REGISTER("interrupt-error?", builtin_interrupt_error_question);
}
