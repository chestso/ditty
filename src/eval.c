#include "../include/lisp.h"
#include "condition_internal.h"
#include <stdlib.h>
#include <string.h>

/* Forward declarations */
static LispObject *eval_list(Lisp *L, LispObject *list, Environment *env, int in_tail_position);
static LispObject *eval_if(Lisp *L, LispObject *args, Environment *env, int in_tail_position);
static LispObject *eval_define(Lisp *L, LispObject *args, Environment *env);
static LispObject *eval_set_bang(Lisp *L, LispObject *args, Environment *env);
static LispObject *eval_lambda(Lisp *L, LispObject *args, Environment *env);
static LispObject *eval_defmacro(Lisp *L, LispObject *args, Environment *env);
static LispObject *eval_quasiquote(Lisp *L, LispObject *expr, Environment *env, int level,
                                   Environment *rename_scope, Package *rename_pkg, int in_quote);
static LispObject *expand_macro(Lisp *L, LispObject *macro, LispObject *args, Environment *env);

/* One macro expansion's backquote rename table. Aliases created while this
 * context is on L->macro_expansion remember the template environment they
 * were written in; the table makes the same written symbol map to the same
 * alias within one expansion. Stored on the C stack (Boehm scans it) and
 * restored by EvalFrame unwind on a signal. */
typedef struct RenameEntry
{
    LispObject *written; /* symbol written in the template (may be an alias) */
    Environment *scope;  /* template environment it was written in */
    Package *package;    /* package where the template was written */
    LispObject *alias;   /* the alias symbol returned for it */
    struct RenameEntry *next;
} RenameEntry;

typedef struct MacroExpansion
{
    struct MacroExpansion *parent;
    RenameEntry *renames;
} MacroExpansion;
static LispObject *eval_let(Lisp *L, LispObject *args, Environment *env, int in_tail_position);
static LispObject *eval_let_star(Lisp *L, LispObject *args, Environment *env, int in_tail_position);
static LispObject *eval_progn(Lisp *L, LispObject *args, Environment *env, int in_tail_position);
static LispObject *eval_do(Lisp *L, LispObject *args, Environment *env);
static LispObject *eval_cond(Lisp *L, LispObject *args, Environment *env, int in_tail_position);
static LispObject *eval_case(Lisp *L, LispObject *args, Environment *env, int in_tail_position);
static LispObject *eval_and(Lisp *L, LispObject *args, Environment *env, int in_tail_position);
static LispObject *eval_or(Lisp *L, LispObject *args, Environment *env, int in_tail_position);
static LispObject *eval_condition_case(Lisp *L, LispObject *args, Environment *env, int in_tail_position);
static LispObject *eval_unwind_protect(Lisp *L, LispObject *args, Environment *env, int in_tail_position);
static LispObject *apply(Lisp *L, LispObject *func, LispObject *args, Environment *env, int in_tail_position);
static LispObject *lisp_eval_internal(Lisp *L, LispObject *expr, Environment *env, int in_tail_position);

/* Public eval function - adds trampoline loop for tail call optimization.
 * Signals never come back through here: lisp_raise longjmps to the innermost
 * EvalFrame (a condition-case or a lisp_try_* boundary). */
LispObject *lisp_eval(Lisp *L, LispObject *expr, Environment *env)
{
    LispObject *result = lisp_eval_internal(L, expr, env, 1);

    /* Trampoline loop: keep unwrapping tail calls */
    while (result != NULL && LISP_TYPE(result) == LISP_TAIL_CALL) {
        LispObject *func = LISP_TAIL_CALL_FUNC(result);
        LispObject *args = LISP_TAIL_CALL_ARGS(result);
        /* Execute the tail call (in_tail_position=0 to actually run it) */
        /* But the body evaluation will still use in_tail_position=1 for last expr */
        result = apply(L, func, args, env, 0);
    }

    return result;
}

/* Public apply function - calls a function with already-evaluated arguments */
LispObject *lisp_apply(Lisp *L, LispObject *func, LispObject *args, Environment *env)
{
    if (func == NULL || func == NIL) {
        return lisp_raise_typed(L, sym_type_error, "lisp_apply: nil is not a function");
    }
    if (LISP_TYPE(func) != LISP_BUILTIN && LISP_TYPE(func) != LISP_LAMBDA) {
        return lisp_raise_typed(L, sym_type_error, "lisp_apply: not a function");
    }
    return apply(L, func, args, env, 0);
}

LispObject *lisp_call_0(Lisp *L, LispObject *func, Environment *env)
{
    return lisp_apply(L, func, NIL, env);
}

LispObject *lisp_call_1(Lisp *L, LispObject *func, LispObject *arg1, Environment *env)
{
    return lisp_apply(L, func, lisp_make_cons(arg1, NIL), env);
}

LispObject *lisp_call_2(Lisp *L, LispObject *func, LispObject *arg1, LispObject *arg2, Environment *env)
{
    return lisp_apply(L, func, lisp_make_cons(arg1, lisp_make_cons(arg2, NIL)), env);
}

LispObject *lisp_call_3(Lisp *L, LispObject *func, LispObject *arg1, LispObject *arg2, LispObject *arg3, Environment *env)
{
    return lisp_apply(L, func,
                      lisp_make_cons(arg1, lisp_make_cons(arg2, lisp_make_cons(arg3, NIL))),
                      env);
}

/* Remove macro-hygiene aliases from a quoted datum so code and C hosts see
 * ordinary interned symbols. Clean conses/vectors (the common case) return
 * unchanged without walking: the HAS_ALIAS flag remembers whether a subtree
 * ever received an alias. */
static LispObject *strip_aliases_from_datum(LispObject *obj)
{
    if (obj == NULL || obj == NIL)
        return obj;

    switch (LISP_TYPE(obj)) {
    case LISP_SYMBOL:
        if (LISP_SYM_VAL(obj)->base != NULL)
            return lisp_symbol_original(obj);
        return obj;

    case LISP_CONS:
    {
        if ((LISP_OBJECT_FLAGS(obj) & LISP_FLAG_HAS_ALIAS) == 0)
            return obj;
        LispObject *car = strip_aliases_from_datum(LISP_CAR(obj));
        LispObject *cdr = strip_aliases_from_datum(LISP_CDR(obj));
        if (car == LISP_CAR(obj) && cdr == LISP_CDR(obj))
            return obj;
        return lisp_make_cons(car, cdr);
    }

    case LISP_VECTOR:
    {
        if ((LISP_OBJECT_FLAGS(obj) & LISP_FLAG_HAS_ALIAS) == 0)
            return obj;
        size_t n = LISP_VECTOR_SIZE(obj);
        LispObject *copy = NULL;
        for (size_t i = 0; i < n; i++) {
            LispObject *orig = LISP_VECTOR_ITEMS(obj)[i];
            LispObject *clean = strip_aliases_from_datum(orig);
            if (clean != orig && copy == NULL) {
                copy = lisp_make_vector(n);
                for (size_t j = 0; j < i; j++)
                    LISP_VECTOR_ITEMS(copy)
                [j] = LISP_VECTOR_ITEMS(obj)[j];
            }
            if (copy != NULL)
                LISP_VECTOR_ITEMS(copy)
            [i] = clean;
        }
        if (copy == NULL)
            return obj;
        LISP_VECTOR_SIZE(copy) = n;
        return copy;
    }

    default:
        return obj;
    }
}

/* Symbols that a backquote template never renames: special forms and the
 * markers the evaluator/reader compare by identity, keywords (different
 * type), qualified names, and already-uninterned gensyms. */
static int should_rename_symbol(LispObject *obj)
{
    if (obj == NULL || obj == NIL || LISP_TYPE(obj) != LISP_SYMBOL)
        return 0;
    Symbol *sym = LISP_SYM_VAL(obj);
    if (sym->namespace != NULL)
        return 0;
    if (sym->uninterned && sym->base == NULL)
        return 0; /* gensym */
    if (obj == sym_unquote || obj == sym_unquote_splicing || obj == sym_optional ||
        obj == sym_rest || obj == sym_else)
        return 0;
    if (lisp_sf_kind(obj) >= 0)
        return 0;
    return 1;
}

/* Definition environment of the innermost active function/macro, i.e. where
 * a backquote currently being evaluated was written. */
static Environment *current_template_scope(Lisp *L)
{
    for (CallStackFrame *f = L->call_stack; f != NULL; f = f->parent) {
        if (f->closure != NULL)
            return f->closure;
    }
    return L->env;
}

static Package *current_template_package(Lisp *L)
{
    for (CallStackFrame *f = L->call_stack; f != NULL; f = f->parent) {
        if (f->package != NULL)
            return f->package;
    }
    return lisp_code_package(L, L->env);
}

/* Intern this expansion's alias for SYM written in SCOPE/PACKAGE. */
static LispObject *make_template_alias(Lisp *L, LispObject *sym, Environment *scope,
                                       Package *package)
{
    MacroExpansion *ctx = (MacroExpansion *)L->macro_expansion;
    for (RenameEntry *e = ctx->renames; e != NULL; e = e->next) {
        if (e->written == sym && e->scope == scope && e->package == package)
            return e->alias;
    }
    RenameEntry *e = GC_malloc(sizeof(RenameEntry));
    e->written = sym;
    e->scope = scope;
    e->package = package;
    e->alias = lisp_make_alias_symbol(L, sym, scope);
    LISP_SYM_VAL(e->alias)->package = package;
    e->next = ctx->renames;
    ctx->renames = e;
    return e->alias;
}

/* Internal eval function with tail position tracking */
static LispObject *lisp_eval_internal(Lisp *L, LispObject *expr, Environment *env, int in_tail_position)
{
    /* The host may have asked the interpreter to stop (signal handler, REPL
     * Ctrl-C or another thread). Clear the flag and unwind as a signal. */
    if (L->interrupted) {
        L->interrupted = 0;
        return lisp_raise_error(L, "Interrupted");
    }

    if (expr == NULL || expr == NIL) {
        return NIL;
    }

    switch (LISP_TYPE(expr)) {
    case LISP_NIL:
        return NIL;

    case LISP_NUMBER:
    case LISP_INTEGER:
    case LISP_CHAR:
    case LISP_STRING:
    case LISP_KEYWORD:
    case LISP_BOOLEAN:
    case LISP_BUILTIN:
    case LISP_LAMBDA:
    case LISP_MACRO:
    case LISP_FILE_STREAM:
    case LISP_HANDLE:
    case LISP_STRING_PORT:
    case LISP_VECTOR:
    case LISP_BYTEVECTOR:
    case LISP_HASH_TABLE:
    case LISP_REGEX:
        return expr;

    case LISP_ERROR:
        return expr;

    case LISP_SYMBOL:
    {
        Symbol *sym = LISP_SYM_VAL(expr);
        LispObject *value = lisp_resolve_value(L, env, sym);
        if (value == NULL) {
            char error[256];
            if (sym->namespace != NULL)
                snprintf(error, sizeof(error), "Undefined symbol: %s%s%s",
                         sym->namespace, sym->namespace_private ? "::" : ":", sym->name);
            else
                snprintf(error, sizeof(error), "Undefined symbol: %s", sym->name);
            return lisp_raise_typed_data(L, sym_unbound_variable, error, expr);
        }
        return value;
    }

    case LISP_CONS:
        return eval_list(L, expr, env, in_tail_position);

    case LISP_TAIL_CALL:
        /* Should never evaluate a tail call directly */
        return lisp_raise_error(L, "Internal error: evaluating tail call object");
    }

    return lisp_raise_error(L, "Unknown expression type");
}

static LispObject *eval_list(Lisp *L, LispObject *list, Environment *env, int in_tail_position)
{
    if (list == NIL) {
        return NIL;
    }

    LispObject *first = lisp_car(list);
    if (first == NULL) {
        return lisp_raise_typed(L, sym_program_error, "Empty list in function position");
    }

    /* Check for special forms - these propagate tail position */
    if (LISP_TYPE(first) == LISP_SYMBOL) {
        if (first == sym_quote) {
            LispObject *rest = lisp_cdr(list);
            if (rest == NIL) {
                return lisp_raise_typed(L, sym_program_error, "quote requires an argument");
            }
            return strip_aliases_from_datum(lisp_car(rest));
        }

        if (first == sym_quasiquote) {
            LispObject *rest = lisp_cdr(list);
            if (rest == NIL) {
                return lisp_raise_typed(L, sym_program_error, "quasiquote requires an argument");
            }
            Environment *scope = (L->macro_expansion != NULL) ? current_template_scope(L) : NULL;
            Package *pkg = (L->macro_expansion != NULL) ? current_template_package(L) : NULL;
            return eval_quasiquote(L, lisp_car(rest), env, 1, scope, pkg, 0);
        }

        if (first == sym_if) {
            return eval_if(L, lisp_cdr(list), env, in_tail_position);
        }

        if (first == sym_define) {
            return eval_define(L, lisp_cdr(list), env);
        }

        if (first == sym_set) {
            return eval_set_bang(L, lisp_cdr(list), env);
        }

        if (first == sym_lambda) {
            return eval_lambda(L, lisp_cdr(list), env);
        }

        if (first == sym_defmacro) {
            return eval_defmacro(L, lisp_cdr(list), env);
        }

        if (first == sym_let) {
            return eval_let(L, lisp_cdr(list), env, in_tail_position);
        }

        if (first == sym_let_star) {
            return eval_let_star(L, lisp_cdr(list), env, in_tail_position);
        }

        if (first == sym_progn) {
            return eval_progn(L, lisp_cdr(list), env, in_tail_position);
        }

        if (first == sym_do) {
            return eval_do(L, lisp_cdr(list), env);
        }

        if (first == sym_cond) {
            return eval_cond(L, lisp_cdr(list), env, in_tail_position);
        }

        if (first == sym_case) {
            return eval_case(L, lisp_cdr(list), env, in_tail_position);
        }

        if (first == sym_and) {
            return eval_and(L, lisp_cdr(list), env, in_tail_position);
        }

        if (first == sym_or) {
            return eval_or(L, lisp_cdr(list), env, in_tail_position);
        }

        if (first == sym_condition_case) {
            return eval_condition_case(L, lisp_cdr(list), env, in_tail_position);
        }

        if (first == sym_unwind_protect) {
            return eval_unwind_protect(L, lisp_cdr(list), env, in_tail_position);
        }
    }

    /* Function application */
    LispObject *func = lisp_eval_internal(L, first, env, 0);

    /* Check if it's a macro - if so, expand and evaluate the result */
    if (LISP_TYPE(func) == LISP_MACRO) {
        LispObject *expansion = expand_macro(L, func, lisp_cdr(list), env);
        /* Evaluate the expanded form */
        return lisp_eval_internal(L, expansion, env, in_tail_position);
    }

    /* Evaluate arguments (never in tail position) */
    LispObject *evaled_args = NIL;
    LispObject *tail = NULL;
    LispObject *args = lisp_cdr(list);

    while (args != NIL && args != NULL) {
        LispObject *arg = lisp_car(args);
        LispObject *evaled = lisp_eval_internal(L, arg, env, 0);

        LispObject *new_cons = lisp_make_cons(evaled, NIL);
        if (evaled_args == NIL) {
            evaled_args = new_cons;
            tail = new_cons;
        } else {
            LISP_CDR(tail) = new_cons;
            tail = new_cons;
        }
        if (lisp_object_has_alias(evaled))
            lisp_mark_cons_chain(evaled_args);

        args = lisp_cdr(args);
    }

    /* Apply with tail position flag */
    return apply(L, func, evaled_args, env, in_tail_position);
}

static LispObject *eval_if(Lisp *L, LispObject *args, Environment *env, int in_tail_position)
{
    if (args == NIL) {
        return lisp_raise_typed(L, sym_program_error, "if requires at least 2 arguments");
    }

    LispObject *cond = lisp_car(args);
    LispObject *rest = lisp_cdr(args);

    if (rest == NIL) {
        return lisp_raise_typed(L, sym_program_error, "if requires at least 2 arguments");
    }

    LispObject *then_expr = lisp_car(rest);
    LispObject *else_rest = lisp_cdr(rest);
    LispObject *else_expr = (else_rest != NIL) ? lisp_car(else_rest) : NIL;

    /* Condition is never in tail position */
    LispObject *cond_val = lisp_eval_internal(L, cond, env, 0);

    /* Both branches ARE in tail position if parent is */
    if (lisp_is_truthy(cond_val)) {
        return lisp_eval_internal(L, then_expr, env, in_tail_position);
    } else {
        return lisp_eval_internal(L, else_expr, env, in_tail_position);
    }
}

static LispObject *eval_define(Lisp *L, LispObject *args, Environment *env)
{
    if (args == NIL) {
        return lisp_raise_typed(L, sym_program_error, "define requires 2 arguments");
    }

    LispObject *name = lisp_car(args);
    LispObject *value_expr;

    if (LISP_TYPE(name) == LISP_CONS) {
        /* Function shorthand: (define (fn-name params...) body...)
         * Rewrite to (define fn-name (lambda params body...)) and
         * fall through to the normal define path so package binding,
         * lambda naming, and docstring handling all behave identically. */
        LispObject *fn_name = lisp_car(name);
        if (LISP_TYPE(fn_name) != LISP_SYMBOL) {
            return lisp_raise_typed(L, sym_type_error, "define: function name must be a symbol");
        }
        LispObject *params = lisp_cdr(name);
        LispObject *body = lisp_cdr(args);
        if (body == NIL) {
            return lisp_raise_typed(L, sym_program_error, "define requires a body");
        }
        value_expr = lisp_make_cons(sym_lambda, lisp_make_cons(params, body));
        name = fn_name;
    } else {
        if (LISP_TYPE(name) != LISP_SYMBOL) {
            return lisp_raise_typed(L, sym_type_error, "define requires a symbol as first argument");
        }
        LispObject *rest = lisp_cdr(args);
        if (rest == NIL) {
            return lisp_raise_typed(L, sym_program_error, "define requires 2 arguments");
        }
        value_expr = lisp_car(rest);
    }

    LispObject *value = lisp_eval_internal(L, value_expr, env, 0);

    /* If defining a lambda, attach the name for better debugging */
    if (LISP_TYPE(value) == LISP_LAMBDA && LISP_LAMBDA_NAME(value) == NULL) {
        LISP_LAMBDA_NAME(value) = GC_strdup(LISP_SYM_VAL(name)->name);
    }

    const char *doc = NULL;
    if (LISP_TYPE(value) == LISP_LAMBDA && LISP_LAMBDA_DOCSTRING(value) != NULL)
        doc = LISP_LAMBDA_DOCSTRING(value);
    else if (LISP_TYPE(value) == LISP_MACRO && LISP_MACRO_DOCSTRING(value) != NULL)
        doc = LISP_MACRO_DOCSTRING(value);

    if (env == L->env) {
        Package *pkg = lisp_code_package(L, env);
        if (pkg != NULL && pkg->sealed) {
            char msg[256];
            snprintf(msg, sizeof(msg), "define: package '%s' is sealed", pkg->name->name);
            return lisp_raise_typed(L, sym_package_error, msg);
        }
        lisp_package_define(pkg, LISP_SYM_VAL(name), value, doc);
    } else {
        env_define_local(env, LISP_SYM_VAL(name), value, doc);
    }

    return value;
}

static LispObject *eval_set_bang(Lisp *L, LispObject *args, Environment *env)
{
    if (args == NIL) {
        return lisp_raise_typed(L, sym_program_error, "set! requires 2 arguments");
    }

    LispObject *name = lisp_car(args);
    if (LISP_TYPE(name) != LISP_SYMBOL) {
        return lisp_raise_typed(L, sym_type_error, "set! requires a symbol as first argument");
    }

    LispObject *rest = lisp_cdr(args);
    if (rest == NIL) {
        return lisp_raise_typed(L, sym_program_error, "set! requires 2 arguments");
    }

    LispObject *value_expr = lisp_car(rest);
    LispObject *value = lisp_eval_internal(L, value_expr, env, 0);

    Symbol *sym = LISP_SYM_VAL(name);
    Binding *binding = lisp_resolve_binding(L, env, sym);
    if (binding == NULL) {
        char error[256];
        if (sym->namespace != NULL)
            snprintf(error, sizeof(error),
                     "set!: cannot set undefined variable: %s%s%s",
                     sym->namespace, sym->namespace_private ? "::" : ":", sym->name);
        else
            snprintf(error, sizeof(error),
                     "set!: cannot set undefined variable: %s", sym->name);
        return lisp_raise_typed_data(L, sym_unbound_variable, error, name);
    }
    if (binding->owner != NULL && binding->owner->sealed) {
        char msg[256];
        snprintf(msg, sizeof(msg), "set!: package '%s' is sealed",
                 binding->owner->name->name);
        return lisp_raise_typed(L, sym_package_error, msg);
    }
    /* The load path belongs to the host. A local shadow (let/lambda) is an
     * ordinary binding; the root special is read-only from Lisp. */
    if (binding == env_lookup_local(L->env, LISP_SYM_VAL(sym_star_load_path_star))) {
        return lisp_raise_typed(L, sym_program_error,
                                "set!: *load-path* is owned by the host; use fs:add-load-path");
    }
    binding->value = value;

    return value;
}

/*
 * Parse lambda parameter list (Emacs Lisp core style)
 *
 * Input: (a b &optional c d &rest more)
 * Output: Sets required_params, optional_params, rest_param, counts
 *
 * Returns: 0 on success, -1 on error (sets error message)
 */
static int parse_lambda_params(LispObject *params, LispObject **required_out, LispObject **optional_out,
                               LispObject **optional_defaults_out, LispObject **rest_out, int *required_count_out,
                               int *optional_count_out, char **error_msg_out)
{
    /* States for parameter parsing */
    enum
    {
        REQUIRED,
        OPTIONAL,
        REST
    } state = REQUIRED;

    /* Build lists using cons cells (reversed, will reverse at end) */
    LispObject *required_list = NIL;
    LispObject *optional_list = NIL;
    LispObject *optional_defaults_list = NIL;
    LispObject *rest_param = NULL;
    int required_count = 0;
    int optional_count = 0;
    int seen_optional = 0;
    int seen_rest = 0;

    /* Empty parameter list is valid */
    if (params == NIL) {
        *required_out = NIL;
        *optional_out = NIL;
        *optional_defaults_out = NIL;
        *rest_out = NULL;
        *required_count_out = 0;
        *optional_count_out = 0;
        return 0;
    }

    /* Walk through parameter list */
    LispObject *current = params;
    while (current != NIL && current != NULL) {
        /* Check for proper list structure */
        if (LISP_TYPE(current) != LISP_CONS) {
            *error_msg_out = "Invalid parameter list structure";
            return -1;
        }

        LispObject *param = lisp_car(current);

        /* Check for &optional marker */
        if (LISP_TYPE(param) == LISP_SYMBOL && param == sym_optional) {
            if (seen_optional) {
                *error_msg_out = "Multiple &optional markers in parameter list";
                return -1;
            }
            if (state == REST) {
                *error_msg_out = "&optional cannot appear after &rest";
                return -1;
            }
            seen_optional = 1;
            state = OPTIONAL;
            current = lisp_cdr(current);
            continue;
        }

        /* Check for &rest marker */
        if (LISP_TYPE(param) == LISP_SYMBOL && param == sym_rest) {
            if (seen_rest) {
                *error_msg_out = "Multiple &rest markers in parameter list";
                return -1;
            }
            seen_rest = 1;
            state = REST;
            current = lisp_cdr(current);

            /* Rest parameter must be followed by exactly one symbol */
            if (current == NIL) {
                *error_msg_out = "&rest must be followed by a parameter name";
                return -1;
            }
            if (LISP_TYPE(current) != LISP_CONS) {
                *error_msg_out = "Invalid parameter list structure after &rest";
                return -1;
            }

            LispObject *rest_sym = lisp_car(current);
            if (LISP_TYPE(rest_sym) != LISP_SYMBOL) {
                *error_msg_out = "&rest parameter must be a symbol";
                return -1;
            }

            rest_param = rest_sym;
            current = lisp_cdr(current);

            /* &rest parameter must be last */
            if (current != NIL) {
                *error_msg_out = "&rest parameter must be the last parameter";
                return -1;
            }
            break;
        }

        /* Required parameters must be symbols */
        if (state == REQUIRED) {
            if (LISP_TYPE(param) != LISP_SYMBOL) {
                *error_msg_out = "Parameter must be a symbol";
                return -1;
            }
            required_list = lisp_make_cons(param, required_list);
            required_count++;
            current = lisp_cdr(current);
            continue;
        }

        /* Optional parameters: symbol or (symbol default) */
        if (state == OPTIONAL) {
            LispObject *opt_param = NULL;
            LispObject *opt_default = NIL;

            if (LISP_TYPE(param) == LISP_SYMBOL) {
                opt_param = param;
            } else if (LISP_TYPE(param) == LISP_CONS) {
                opt_param = lisp_car(param);
                if (LISP_TYPE(opt_param) != LISP_SYMBOL) {
                    *error_msg_out = "Optional parameter name must be a symbol";
                    return -1;
                }
                LispObject *default_list = lisp_cdr(param);
                if (default_list != NIL && default_list != NULL) {
                    opt_default = lisp_car(default_list);
                }
            } else {
                *error_msg_out = "Optional parameter must be a symbol or (symbol default)";
                return -1;
            }

            optional_list = lisp_make_cons(opt_param, optional_list);
            optional_defaults_list = lisp_make_cons(opt_default, optional_defaults_list);
            optional_count++;
            current = lisp_cdr(current);
            continue;
        }

        /* Rest state should not have more params after &rest handling */
        *error_msg_out = "Invalid parameter after &rest";
        return -1;
    }

    /* Reverse lists (we built them backwards) */
    LispObject *reversed_required = NIL;
    while (required_list != NIL) {
        reversed_required = lisp_make_cons(lisp_car(required_list), reversed_required);
        required_list = lisp_cdr(required_list);
    }

    LispObject *reversed_optional = NIL;
    LispObject *reversed_optional_defaults = NIL;
    while (optional_list != NIL) {
        reversed_optional = lisp_make_cons(lisp_car(optional_list), reversed_optional);
        reversed_optional_defaults = lisp_make_cons(lisp_car(optional_defaults_list), reversed_optional_defaults);
        optional_list = lisp_cdr(optional_list);
        optional_defaults_list = lisp_cdr(optional_defaults_list);
    }

    /* Set output parameters */
    *required_out = reversed_required;
    *optional_out = reversed_optional;
    *optional_defaults_out = reversed_optional_defaults;
    *rest_out = rest_param;
    *required_count_out = required_count;
    *optional_count_out = optional_count;

    return 0;
}

static LispObject *eval_lambda(Lisp *L, LispObject *args, Environment *env)
{
    if (args == NIL) {
        return lisp_raise_typed(L, sym_program_error, "lambda requires at least 2 arguments");
    }

    LispObject *params = lisp_car(args);
    LispObject *rest = lisp_cdr(args);

    if (rest == NIL) {
        return lisp_raise_typed(L, sym_program_error, "lambda requires a body");
    }

    /* Parse parameter list */
    LispObject *required_params = NULL;
    LispObject *optional_params = NULL;
    LispObject *optional_defaults = NULL;
    LispObject *rest_param = NULL;
    int required_count = 0;
    int optional_count = 0;
    char *error_msg = NULL;

    if (parse_lambda_params(params, &required_params, &optional_params, &optional_defaults, &rest_param, &required_count,
                            &optional_count, &error_msg) != 0) {
        return lisp_raise_typed(L, sym_program_error, error_msg);
    }

    /* Extract docstring from body if present */
    LispObject *body = rest;
    char *docstring = NULL;

    /* Check if first body expression is a string AND there are more expressions */
    LispObject *first_expr = lisp_car(body);
    size_t body_length = lisp_list_length(body);

    if (first_expr != NIL && LISP_TYPE(first_expr) == LISP_STRING && body_length > 1) {
        /* First expr is docstring - extract it and skip it in body */
        docstring = GC_strdup(LISP_STR_VAL(first_expr));
        body = lisp_cdr(body);
    }

    /* Create lambda with parsed params and extracted docstring */
    LispObject *lambda = lisp_make_lambda_ext(params, required_params, optional_params, optional_defaults, rest_param,
                                              required_count, optional_count, body, env, NULL);

    /* Set docstring if extracted */
    if (docstring != NULL) {
        LISP_LAMBDA_DOCSTRING(lambda) = docstring;
    }
    LISP_LAMBDA_PACKAGE(lambda) = lisp_code_package(L, env);

    return lambda;
}

static LispObject *eval_defmacro(Lisp *L, LispObject *args, Environment *env)
{
    if (args == NIL) {
        return lisp_raise_typed(L, sym_program_error, "defmacro requires at least 3 arguments");
    }

    LispObject *name = lisp_car(args);
    LispObject *params;
    LispObject *body;

    if (LISP_TYPE(name) == LISP_CONS) {
        /* Macro shorthand: (defmacro (macro-name params...) body...)
         * Mirrors the define function shorthand. */
        LispObject *macro_name = lisp_car(name);
        if (LISP_TYPE(macro_name) != LISP_SYMBOL) {
            return lisp_raise_typed(L, sym_type_error, "defmacro: macro name must be a symbol");
        }
        params = lisp_cdr(name);
        body = lisp_cdr(args);
        name = macro_name;
    } else {
        if (LISP_TYPE(name) != LISP_SYMBOL) {
            return lisp_raise_typed(L, sym_type_error, "defmacro requires a symbol as first argument");
        }
        LispObject *rest = lisp_cdr(args);
        if (rest == NIL) {
            return lisp_raise_typed(L, sym_program_error, "defmacro requires parameter list");
        }
        params = lisp_car(rest);
        body = lisp_cdr(rest);
    }

    if (body == NIL) {
        return lisp_raise_typed(L, sym_program_error, "defmacro requires a body");
    }

    /* Extract docstring from body if present */
    char *docstring = NULL;
    LispObject *first_expr = lisp_car(body);
    size_t body_length = lisp_list_length(body);

    if (first_expr != NIL && LISP_TYPE(first_expr) == LISP_STRING && body_length > 1) {
        /* First expr is docstring - extract it and skip it in body */
        docstring = GC_strdup(LISP_STR_VAL(first_expr));
        body = lisp_cdr(body);
    }

    /* Create the macro */
    LispObject *macro = lisp_make_macro(params, body, env, LISP_SYM_VAL(name)->name);

    /* Set docstring if extracted */
    if (docstring != NULL) {
        LISP_MACRO_DOCSTRING(macro) = docstring;
    }
    LISP_MACRO_PACKAGE(macro) = lisp_code_package(L, env);

    /* Define it in the environment: top-level macros live in the current
     * package; local ones bind in their lexical frame. */
    if (env == L->env) {
        Package *pkg = lisp_code_package(L, env);
        if (pkg != NULL && pkg->sealed) {
            char msg[256];
            snprintf(msg, sizeof(msg), "defmacro: package '%s' is sealed", pkg->name->name);
            return lisp_raise_typed(L, sym_package_error, msg);
        }
        lisp_package_define(pkg, LISP_SYM_VAL(name), macro, docstring);
    } else {
        env_define_local(env, LISP_SYM_VAL(name), macro, docstring);
    }

    return macro;
}

/* Evaluate a quasiquote template. LEVEL is the number of open backquotes
 * (1 for the outermost template). A nested quasiquote adds one level and an
 * unquote removes one; evaluation happens only when the level reaches zero.
 *
 * While a macro is expanding (RENAME_SCOPE != NULL), symbols written
 * literally in the template become per-expansion aliases remembering
 * RENAME_SCOPE. Unquoted values are inserted untouched. Inside (quote ...)
 * literal symbols are not renamed (IN_QUOTE). */
static LispObject *eval_quasiquote(Lisp *L, LispObject *expr, Environment *env, int level,
                                   Environment *rename_scope, Package *rename_pkg, int in_quote)
{
    int renaming = (L->macro_expansion != NULL && rename_scope != NULL);

    /* Base cases: atoms are returned as-is (template symbols become aliases) */
    if (expr == NIL || LISP_TYPE(expr) != LISP_CONS) {
        if (renaming && !in_quote && should_rename_symbol(expr))
            return make_template_alias(L, expr, rename_scope, rename_pkg);
        return expr;
    }

    LispObject *first = lisp_car(expr);

    /* Check if this is an unquote: (unquote expr) => ,expr */
    if (first != NULL && LISP_TYPE(first) == LISP_SYMBOL && first == sym_unquote) {
        LispObject *rest = lisp_cdr(expr);
        if (rest == NIL) {
            return lisp_raise_typed(L, sym_program_error, "unquote requires an argument");
        }
        if (level <= 1) {
            /* Evaluate the unquoted expression; its value is not renamed. */
            return lisp_eval_internal(L, lisp_car(rest), env, 0);
        }
        /* Still inside an inner quasiquote: keep the unquote form, with its
         * argument processed one level down. */
        LispObject *inner = eval_quasiquote(L, lisp_car(rest), env, level - 1,
                                            rename_scope, rename_pkg, in_quote);
        return lisp_make_cons(sym_unquote, lisp_make_cons(inner, NIL));
    }

    /* Nested quasiquote: keep the form and add a level for its body. */
    if (first != NULL && LISP_TYPE(first) == LISP_SYMBOL && first == sym_quasiquote) {
        LispObject *rest = lisp_cdr(expr);
        if (rest == NIL) {
            return lisp_raise_typed(L, sym_program_error, "quasiquote requires an argument");
        }
        LispObject *inner = eval_quasiquote(L, lisp_car(rest), env, level + 1,
                                            rename_scope, rename_pkg, in_quote);
        return lisp_make_cons(sym_quasiquote, lisp_make_cons(inner, NIL));
    }

    /* Unquote-splicing inside an inner quasiquote: keep the form, with its
     * argument processed one level down. At the outer level it is handled
     * when scanning a list element. */
    if (level > 1 && first != NULL && LISP_TYPE(first) == LISP_SYMBOL &&
        first == sym_unquote_splicing) {
        LispObject *rest = lisp_cdr(expr);
        if (rest == NIL) {
            return lisp_raise_typed(L, sym_program_error,
                                    "unquote-splicing requires an argument");
        }
        LispObject *inner = eval_quasiquote(L, lisp_car(rest), env, level - 1,
                                            rename_scope, rename_pkg, in_quote);
        return lisp_make_cons(sym_unquote_splicing, lisp_make_cons(inner, NIL));
    }

    /* Check if this is unquote-splicing at the beginning: (unquote-splicing expr) => ,@expr */
    if (level == 1 && first != NULL && LISP_TYPE(first) == LISP_CONS) {
        LispObject *first_first = lisp_car(first);
        if (first_first != NULL && LISP_TYPE(first_first) == LISP_SYMBOL && first_first == sym_unquote_splicing) {
            LispObject *splice_rest = lisp_cdr(first);
            if (splice_rest == NIL) {
                return lisp_raise_typed(L, sym_program_error, "unquote-splicing requires an argument");
            }
            /* Evaluate the splice expression */
            LispObject *splice_value = lisp_eval_internal(L, lisp_car(splice_rest), env, 0);
            /* Append the rest of the quasiquoted list */
            LispObject *rest_result = eval_quasiquote(L, lisp_cdr(expr), env, level,
                                                      rename_scope, rename_pkg, in_quote);
            /* Copy the spliced elements into fresh cells ahead of the rest.
             * Building forward from a reversed element list lets every new
             * cons compute its HAS_ALIAS flag from its children. */
            LispObject *reversed = NIL;
            LispObject *current = splice_value;
            while (current != NIL && current != NULL && LISP_TYPE(current) == LISP_CONS) {
                reversed = lisp_make_cons(lisp_car(current), reversed);
                current = lisp_cdr(current);
            }
            LispObject *result = rest_result;
            while (reversed != NIL && reversed != NULL && LISP_TYPE(reversed) == LISP_CONS) {
                result = lisp_make_cons(lisp_car(reversed), result);
                reversed = lisp_cdr(reversed);
            }
            return result;
        }
    }

    /* (quote ...) in a template: literal symbols inside stay plain, while
     * unquotes are still processed normally. */
    if (first != NULL && LISP_TYPE(first) == LISP_SYMBOL && first == sym_quote) {
        LispObject *cdr_result = eval_quasiquote(L, lisp_cdr(expr), env, level,
                                                 rename_scope, rename_pkg, 1);
        return lisp_make_cons(first, cdr_result);
    }

    /* Recursively process the car and cdr */
    LispObject *car_result = eval_quasiquote(L, first, env, level,
                                             rename_scope, rename_pkg, in_quote);

    LispObject *cdr_result = eval_quasiquote(L, lisp_cdr(expr), env, level,
                                             rename_scope, rename_pkg, in_quote);

    /* Rebuild the cons cell */
    return lisp_make_cons(car_result, cdr_result);
}

static LispObject *expand_macro(Lisp *L, LispObject *macro, LispObject *args, Environment *env)
{
    (void)env; /* Unused - macros use their own closure environment */
    /* Create new environment with macro's closure as parent */
    Environment *new_env = env_create(LISP_MACRO_CLOSURE(macro));
    if (LISP_MACRO_PACKAGE(macro) != NULL)
        new_env->package = LISP_MACRO_PACKAGE(macro);

    /* Bind parameters to UNEVALUATED arguments */
    LispObject *params = LISP_MACRO_PARAMS(macro);
    LispObject *arg_list = args;

    while (params != NIL && params != NULL) {
        /* Check for rest parameter (dotted list) */
        if (LISP_TYPE(params) == LISP_SYMBOL) {
            /* Rest of arguments go into this parameter as a list */
            env_define(new_env, LISP_SYM_VAL(params), arg_list, NULL);
            arg_list = NIL; /* Mark as consumed */
            break;
        }

        if (LISP_TYPE(params) != LISP_CONS) {
            return lisp_raise_typed(L, sym_program_error, "Invalid macro parameter list");
        }

        LispObject *param = lisp_car(params);
        if (LISP_TYPE(param) != LISP_SYMBOL) {
            return lisp_raise_typed(L, sym_type_error, "Macro parameter must be a symbol");
        }

        if (arg_list == NIL) {
            return lisp_raise_typed(L, sym_program_error, "Too few arguments to macro");
        }

        LispObject *arg = lisp_car(arg_list);
        env_define(new_env, LISP_SYM_VAL(param), arg, NULL);

        params = lisp_cdr(params);
        arg_list = lisp_cdr(arg_list);
    }

    /* If we exhausted params but still have args, and didn't encounter rest param, error */
    if (arg_list != NIL) {
        return lisp_raise_typed(L, sym_program_error, "Too many arguments to macro");
    }

    /* Evaluate the macro body inside a rename context. Backquotes evaluated
     * here (including in helper functions the body calls) produce aliases.
     * A signal that unwinds past here restores L->macro_expansion from the
     * catching EvalFrame's snapshot; the normal path restores it below. */
    MacroExpansion ctx;
    ctx.parent = (MacroExpansion *)L->macro_expansion;
    ctx.renames = NULL;
    L->macro_expansion = &ctx;

    const char *macro_name = LISP_MACRO_NAME(macro) ? LISP_MACRO_NAME(macro) : "macro";
    push_call_frame_context(L, macro_name, LISP_MACRO_CLOSURE(macro), LISP_MACRO_PACKAGE(macro));

    /* Evaluate body (implicit progn) and return the result */
    /* This is the expansion, not the final result */
    LispObject *result = eval_progn(L, LISP_MACRO_BODY(macro), new_env, 0);

    pop_call_frame(L);
    L->macro_expansion = ctx.parent;
    return result;
}

static LispObject *reverse_list(LispObject *list)
{
    LispObject *result = NIL;
    while (list != NIL && list != NULL) {
        LispObject *node = lisp_make_cons(lisp_car(list), result);
        result = node;
        list = lisp_cdr(list);
    }
    return result;
}

static LispObject *eval_named_let(Lisp *L, LispObject *name, LispObject *bindings, LispObject *body,
                                  Environment *env, int in_tail_position)
{
    LispObject *params = NIL;
    LispObject *init_exprs = NIL;

    while (bindings != NIL && bindings != NULL) {
        LispObject *binding = lisp_car(bindings);

        if (LISP_TYPE(binding) != LISP_CONS) {
            return lisp_raise_typed(L, sym_type_error, "named let binding must be a list");
        }

        LispObject *param_name = lisp_car(binding);
        if (LISP_TYPE(param_name) != LISP_SYMBOL) {
            return lisp_raise_typed(L, sym_type_error, "named let binding name must be a symbol");
        }

        LispObject *value_list = lisp_cdr(binding);
        if (value_list == NIL) {
            return lisp_raise_typed(L, sym_program_error, "named let binding requires a value");
        }

        params = lisp_make_cons(param_name, params);
        init_exprs = lisp_make_cons(lisp_car(value_list), init_exprs);
        bindings = lisp_cdr(bindings);
    }

    params = reverse_list(params);
    init_exprs = reverse_list(init_exprs);

    /* Count required parameters */
    int required_count = 0;
    LispObject *count_p = params;
    while (count_p != NIL && count_p != NULL) {
        required_count++;
        count_p = lisp_cdr(count_p);
    }

    /* Closure environment is a child of the current environment */
    Environment *closure_env = env_create(env);

    /* Create the loop lambda; it will close over the loop name binding */
    LispObject *lambda = lisp_make_lambda_ext(params, params, NIL, NIL, NULL, required_count, 0, body, closure_env,
                                              LISP_SYM_VAL(name)->name);
    LISP_LAMBDA_PACKAGE(lambda) = lisp_code_package(L, env);

    /* Bind the loop name to the lambda in its own closure */
    env_define(closure_env, LISP_SYM_VAL(name), lambda, NULL);

    /* Evaluate initial values in the current (parent) environment */
    LispObject *args = NIL;
    LispObject *args_tail = NIL;
    while (init_exprs != NIL && init_exprs != NULL) {
        LispObject *value = lisp_eval_internal(L, lisp_car(init_exprs), env, 0);
        if (args_tail == NIL) {
            args = lisp_make_cons(value, NIL);
            args_tail = args;
        } else {
            LISP_CDR(args_tail) = lisp_make_cons(value, NIL);
            args_tail = LISP_CDR(args_tail);
        }
        if (lisp_object_has_alias(value))
            lisp_mark_cons_chain(args);
        init_exprs = lisp_cdr(init_exprs);
    }

    /* Apply the lambda to the initial values */
    return apply(L, lambda, args, env, in_tail_position);
}

static LispObject *eval_let(Lisp *L, LispObject *args, Environment *env, int in_tail_position)
{
    if (args == NIL) {
        return lisp_raise_typed(L, sym_program_error, "let requires at least 2 arguments");
    }

    LispObject *bindings = lisp_car(args);
    LispObject *body = lisp_cdr(args);

    if (body == NIL) {
        return lisp_raise_typed(L, sym_program_error, "let requires a body");
    }

    /* Named let: (let name ((x init) ...) body ...) */
    if (LISP_TYPE(bindings) == LISP_SYMBOL) {
        LispObject *real_bindings = lisp_car(body);
        LispObject *real_body = lisp_cdr(body);
        if (real_body == NIL) {
            return lisp_raise_typed(L, sym_program_error, "named let requires a body");
        }
        return eval_named_let(L, bindings, real_bindings, real_body, env, in_tail_position);
    }

    /* Create new environment */
    Environment *new_env = env_create(env);

    /* Process bindings - values are evaluated in parent environment */
    while (bindings != NIL && bindings != NULL) {
        LispObject *binding = lisp_car(bindings);

        if (LISP_TYPE(binding) != LISP_CONS) {
            return lisp_raise_typed(L, sym_type_error, "let binding must be a list");
        }

        LispObject *name = lisp_car(binding);
        if (LISP_TYPE(name) != LISP_SYMBOL) {
            return lisp_raise_typed(L, sym_type_error, "let binding name must be a symbol");
        }

        LispObject *value_list = lisp_cdr(binding);
        if (value_list == NIL) {
            return lisp_raise_typed(L, sym_program_error, "let binding requires a value");
        }

        LispObject *value_expr = lisp_car(value_list);
        LispObject *value = lisp_eval_internal(L, value_expr, env, 0);

        env_define(new_env, LISP_SYM_VAL(name), value, NULL);
        bindings = lisp_cdr(bindings);
    }

    /* Evaluate body expressions like progn - tail position propagates */
    return eval_progn(L, body, new_env, in_tail_position);
}

static LispObject *eval_let_star(Lisp *L, LispObject *args, Environment *env, int in_tail_position)
{
    if (args == NIL) {
        return lisp_raise_typed(L, sym_program_error, "let* requires at least 2 arguments");
    }

    LispObject *bindings = lisp_car(args);
    LispObject *body = lisp_cdr(args);

    if (body == NIL) {
        return lisp_raise_typed(L, sym_program_error, "let* requires a body");
    }

    /* Create new environment - will be extended as we process bindings */
    Environment *new_env = env_create(env);

    /* Process bindings sequentially */
    while (bindings != NIL && bindings != NULL) {
        LispObject *binding = lisp_car(bindings);

        if (LISP_TYPE(binding) != LISP_CONS) {
            return lisp_raise_typed(L, sym_type_error, "let* binding must be a list");
        }

        LispObject *name = lisp_car(binding);
        if (LISP_TYPE(name) != LISP_SYMBOL) {
            return lisp_raise_typed(L, sym_type_error, "let* binding name must be a symbol");
        }

        LispObject *value_list = lisp_cdr(binding);
        if (value_list == NIL) {
            return lisp_raise_typed(L, sym_program_error, "let* binding requires a value");
        }

        LispObject *value_expr = lisp_car(value_list);

        /* Evaluate in the new_env (which includes previous bindings) */
        LispObject *value = lisp_eval_internal(L, value_expr, new_env, 0);

        env_define(new_env, LISP_SYM_VAL(name), value, NULL);
        bindings = lisp_cdr(bindings);
    }

    /* Evaluate body expressions like progn - tail position propagates */
    return eval_progn(L, body, new_env, in_tail_position);
}

static LispObject *eval_progn(Lisp *L, LispObject *args, Environment *env, int in_tail_position)
{
    if (args == NIL) {
        return NIL;
    }

    LispObject *result = NIL;

    while (args != NIL && args != NULL) {
        LispObject *expr = lisp_car(args);
        LispObject *rest = lisp_cdr(args);

        /* Only the LAST expression is in tail position */
        int is_last = (rest == NIL || rest == NULL);
        int expr_in_tail = in_tail_position && is_last;

        result = lisp_eval_internal(L, expr, env, expr_in_tail);

        args = rest;
    }

    return result;
}

static LispObject *eval_do(Lisp *L, LispObject *args, Environment *env)
{
    if (args == NIL) {
        return lisp_raise_typed(L, sym_program_error, "do requires at least 2 arguments");
    }

    /* Parse bindings and test clause */
    LispObject *bindings = lisp_car(args);
    LispObject *rest = lisp_cdr(args);

    if (rest == NIL) {
        return lisp_raise_typed(L, sym_program_error, "do requires a test clause");
    }

    LispObject *test_clause = lisp_car(rest);
    LispObject *body_exprs = lisp_cdr(rest);

    /* Validate test clause is a list */
    if (LISP_TYPE(test_clause) != LISP_CONS) {
        return lisp_raise_typed(L, sym_type_error, "do test clause must be a list");
    }

    /* Extract test condition and result expressions */
    LispObject *test_expr = lisp_car(test_clause);
    LispObject *result_rest = lisp_cdr(test_clause);

    /* Create new environment for loop variables */
    Environment *loop_env = env_create(env);

    /* Initialize loop variables from bindings */
    LispObject *binding_list = bindings;
    while (binding_list != NIL && binding_list != NULL) {
        LispObject *binding = lisp_car(binding_list);

        if (LISP_TYPE(binding) != LISP_CONS) {
            return lisp_raise_typed(L, sym_type_error, "do binding must be a list");
        }

        LispObject *name = lisp_car(binding);
        if (LISP_TYPE(name) != LISP_SYMBOL) {
            return lisp_raise_typed(L, sym_type_error, "do binding name must be a symbol");
        }

        LispObject *init_list = lisp_cdr(binding);
        if (init_list == NIL) {
            return lisp_raise_typed(L, sym_program_error, "do binding requires an initial value");
        }

        LispObject *init_val = lisp_car(init_list);
        LispObject *init_result = lisp_eval_internal(L, init_val, env, 0);

        env_define(loop_env, LISP_SYM_VAL(name), init_result, NULL);
        binding_list = lisp_cdr(binding_list);
    }

    /* Main loop */
    while (1) {
        /* Evaluate test condition */
        LispObject *test_result = lisp_eval_internal(L, test_expr, loop_env, 0);

        /* If test is true, evaluate result expressions like progn */
        if (lisp_is_truthy(test_result)) {
            return eval_progn(L, result_rest, loop_env, 0);
        }

        /* Evaluate body expressions (for side effects) */
        LispObject *body = body_exprs;
        while (body != NIL && body != NULL) {
            LispObject *body_expr = lisp_car(body);
            LispObject *body_result = lisp_eval_internal(L, body_expr, loop_env, 0);

            body = lisp_cdr(body);
        }

        /* Update loop variables with step expressions (evaluate in loop_env) */
        binding_list = bindings;
        while (binding_list != NIL && binding_list != NULL) {
            LispObject *binding = lisp_car(binding_list);
            LispObject *name = lisp_car(binding);
            LispObject *init_list = lisp_cdr(binding);

            /* Check if there's a step expression */
            LispObject *step_list = lisp_cdr(init_list);
            if (step_list != NIL) {
                LispObject *step_val = lisp_car(step_list);
                LispObject *step_result = lisp_eval_internal(L, step_val, loop_env, 0);

                /* Update the variable */
                env_set(loop_env, LISP_SYM_VAL(name), step_result);
            }

            binding_list = lisp_cdr(binding_list);
        }
    }
}

static LispObject *eval_cond(Lisp *L, LispObject *args, Environment *env, int in_tail_position)
{
    if (args == NIL) {
        return NIL;
    }

    while (args != NIL && args != NULL) {
        LispObject *clause = lisp_car(args);

        if (LISP_TYPE(clause) != LISP_CONS) {
            return lisp_raise_typed(L, sym_type_error, "cond clause must be a list");
        }

        LispObject *test = lisp_car(clause);
        LispObject *result = lisp_cdr(clause);

        /* Check for 'else' */
        if (LISP_TYPE(test) == LISP_SYMBOL && test == sym_else) {
            if (result != NIL && result != NULL) {
                /* Else clause result is in tail position (implicit progn) */
                return eval_progn(L, result, env, in_tail_position);
            }
            return NIL;
        }

        /* Evaluate test (not in tail position) */
        LispObject *test_result = lisp_eval_internal(L, test, env, 0);

        /* If true, evaluate and return result (in tail position) */
        if (lisp_is_truthy(test_result)) {
            if (result != NIL && result != NULL) {
                /* Evaluate all expressions in result (implicit progn) */
                return eval_progn(L, result, env, in_tail_position);
            }
            return test_result;
        }

        args = lisp_cdr(args);
    }

    return NIL;
}

/* Compare a case key against a literal value. Symbols and keywords are
 * interned, so identity is equality; characters, numbers, strings and
 * booleans match by value. */
static int case_value_equal(LispObject *a, LispObject *b)
{
    if (a == b)
        return 1;
    if (a == NULL || b == NULL)
        return 0;
    if (LISP_TYPE(a) != LISP_TYPE(b))
        return 0;

    switch (LISP_TYPE(a)) {
    case LISP_INTEGER:
        return LISP_INT_VAL(a) == LISP_INT_VAL(b);
    case LISP_NUMBER:
        return LISP_NUM_VAL(a) == LISP_NUM_VAL(b);
    case LISP_CHAR:
        return LISP_CHAR_VAL(a) == LISP_CHAR_VAL(b);
    case LISP_STRING:
        return strcmp(LISP_STR_VAL(a), LISP_STR_VAL(b)) == 0;
    case LISP_SYMBOL:
        /* Aliases compare as their original symbols. */
        return lisp_symbols_same(a, b);
    case LISP_KEYWORD:
        return a == b;
    case LISP_BOOLEAN:
        return LISP_BOOL_VAL(a) == LISP_BOOL_VAL(b);
    default:
        return 0;
    }
}

static LispObject *eval_case(Lisp *L, LispObject *args, Environment *env, int in_tail_position)
{
    if (args == NIL) {
        return lisp_raise_typed(L, sym_program_error, "case requires at least 1 argument");
    }

    /* Evaluate key expression once (not in tail position) */
    LispObject *key = lisp_eval_internal(L, lisp_car(args), env, 0);

    LispObject *clauses = lisp_cdr(args);

    while (clauses != NIL && clauses != NULL) {
        LispObject *clause = lisp_car(clauses);

        if (LISP_TYPE(clause) != LISP_CONS) {
            return lisp_raise_typed(L, sym_type_error, "case clause must be a list");
        }

        LispObject *values = lisp_car(clause);
        LispObject *result = lisp_cdr(clause);

        /* Check for 'else' */
        if (LISP_TYPE(values) == LISP_SYMBOL && values == sym_else) {
            if (result != NIL && result != NULL) {
                /* Else clause result is in tail position (implicit progn) */
                return eval_progn(L, result, env, in_tail_position);
            }
            return NIL;
        }

        /* Compare key with each literal value in the list. Values are not
         * evaluated; a quoted datum reads as a non-empty list and is refused. */
        if (LISP_TYPE(values) == LISP_CONS) {
            LispObject *val_list = values;
            while (val_list != NIL && val_list != NULL) {
                LispObject *val = lisp_car(val_list);
                if (LISP_TYPE(val) == LISP_CONS) {
                    return lisp_raise_typed(L, sym_program_error,
                                            "case value must not be a list");
                }

                if (case_value_equal(key, val)) {
                    if (result != NIL && result != NULL) {
                        /* Matching clause result is in tail position (implicit progn) */
                        return eval_progn(L, result, env, in_tail_position);
                    }
                    return NIL;
                }

                val_list = lisp_cdr(val_list);
            }
        }

        clauses = lisp_cdr(clauses);
    }

    return NIL;
}

static LispObject *eval_and(Lisp *L, LispObject *args, Environment *env, int in_tail_position)
{
    /* (and) => #t */
    if (args == NIL) {
        return LISP_TRUE;
    }

    /* Evaluate arguments one by one until we find a falsy value */
    while (args != NIL && args != NULL) {
        LispObject *expr = lisp_car(args);
        LispObject *rest = lisp_cdr(args);

        /* Last expression is in tail position if parent is */
        int is_last = (rest == NIL || rest == NULL);
        LispObject *result = lisp_eval_internal(L, expr, env, is_last ? in_tail_position : 0);

        /* If falsy, short-circuit and return this value */
        if (!lisp_is_truthy(result)) {
            return result;
        }

        /* If this was the last expression, return its value */
        if (is_last) {
            return result;
        }

        args = rest;
    }

    /* Should never reach here, but return #t for safety */
    return LISP_TRUE;
}

static LispObject *eval_or(Lisp *L, LispObject *args, Environment *env, int in_tail_position)
{
    /* (or) => #f */
    if (args == NIL) {
        return NIL;
    }

    /* Evaluate arguments one by one until we find a truthy value */
    while (args != NIL && args != NULL) {
        LispObject *expr = lisp_car(args);
        LispObject *rest = lisp_cdr(args);

        /* Last expression is in tail position if parent is */
        int is_last = (rest == NIL || rest == NULL);
        LispObject *result = lisp_eval_internal(L, expr, env, is_last ? in_tail_position : 0);

        /* If truthy, short-circuit and return this value */
        if (lisp_is_truthy(result)) {
            return result;
        }

        /* If this was the last expression, return its value */
        if (is_last) {
            return result;
        }

        args = rest;
    }

    /* Should never reach here, but return #f for safety */
    return NIL;
}

static LispObject *apply(Lisp *L, LispObject *func, LispObject *args, Environment *env, int in_tail_position)
{
    if (LISP_TYPE(func) == LISP_BUILTIN) {
        /* Builtins are never tail-called (C boundary). They return their
         * value or raise; a returned LISP_ERROR object is data. A raise
         * unwinds this call frame through EvalFrame::frame_unwind. */
        push_call_frame(L, LISP_BUILTIN_NAME(func));
        LispObject *result = LISP_BUILTIN_FUNC(func)(L, args, env);
        pop_call_frame(L);
        return result;
    }

    if (LISP_TYPE(func) == LISP_LAMBDA) {
        /* If in tail position, return a tail call continuation */
        if (in_tail_position) {
            return lisp_make_tail_call(func, args);
        }

        /* Not in tail position - execute normally */
        /* Create new environment with closure as parent. Dynamic-extent
         * state (call stack, handlers, cleanups) is not stored here. */
        Environment *new_env = env_create(LISP_LAMBDA_CLOSURE(func));
        if (LISP_LAMBDA_PACKAGE(func) != NULL)
            new_env->package = LISP_LAMBDA_PACKAGE(func);

        /* Generate lambda name for stack trace */
        char lambda_name[128];
        const char *frame_name;
        LispObject *lambda_params = LISP_LAMBDA_PARAMS(func);

        /* Priority: 1) stored name, 2) lambda/param, 3) lambda */
        if (LISP_LAMBDA_NAME(func) != NULL) {
            frame_name = LISP_LAMBDA_NAME(func);
        } else {
            if (lambda_params != NIL && LISP_TYPE(lambda_params) == LISP_CONS && lisp_car(lambda_params) != NULL &&
                LISP_TYPE(lisp_car(lambda_params)) == LISP_SYMBOL) {
                snprintf(lambda_name, sizeof(lambda_name), "lambda/%s", LISP_SYM_VAL(lisp_car(lambda_params))->name);
                LISP_LAMBDA_NAME(func) = GC_strdup(lambda_name);
                frame_name = LISP_LAMBDA_NAME(func);
            } else {
                LISP_LAMBDA_NAME(func) = "lambda";
                frame_name = LISP_LAMBDA_NAME(func);
            }
        }

        /* Push call frame for lambda */
        push_call_frame_context(L, frame_name, LISP_LAMBDA_CLOSURE(func), LISP_LAMBDA_PACKAGE(func));

        /* Bind parameters (with optional and rest support) */
        int required_count = LISP_LAMBDA_REQUIRED_COUNT(func);
        int optional_count = LISP_LAMBDA_OPTIONAL_COUNT(func);
        LispObject *rest_param = LISP_LAMBDA_REST_PARAM(func);

        /* Count arguments */
        int arg_count = 0;
        LispObject *arg_counter = args;
        while (arg_counter != NIL && arg_counter != NULL) {
            arg_count++;
            arg_counter = lisp_cdr(arg_counter);
        }

        /* Arity check */
        if (arg_count < required_count)
            lisp_raise_typed(L, sym_program_error, "Too few arguments to lambda");
        if (!rest_param && arg_count > required_count + optional_count)
            lisp_raise_typed(L, sym_program_error, "Too many arguments to lambda");

        /* Bind required parameters */
        LispObject *params = LISP_LAMBDA_REQUIRED_PARAMS(func);
        LispObject *arg_list = args;
        while (params != NIL && params != NULL) {
            LispObject *param = lisp_car(params);
            LispObject *arg = lisp_car(arg_list);
            env_define(new_env, LISP_SYM_VAL(param), arg, NULL);
            params = lisp_cdr(params);
            arg_list = lisp_cdr(arg_list);
        }

        /* Bind optional parameters (evaluate defaults in new_env when missing) */
        LispObject *opt_params = LISP_LAMBDA_OPTIONAL_PARAMS(func);
        LispObject *opt_defaults = LISP_LAMBDA_OPTIONAL_DEFAULTS(func);
        while (opt_params != NIL && opt_params != NULL) {
            LispObject *param_sym = lisp_car(opt_params);
            LispObject *default_expr = (opt_defaults != NIL && opt_defaults != NULL) ? lisp_car(opt_defaults) : NIL;
            LispObject *value;

            if (arg_list != NIL && arg_list != NULL) {
                value = lisp_car(arg_list);
                arg_list = lisp_cdr(arg_list);
            } else {
                value = lisp_eval_internal(L, default_expr, new_env, 0);
            }
            env_define(new_env, LISP_SYM_VAL(param_sym), value, NULL);
            opt_params = lisp_cdr(opt_params);
            if (opt_defaults != NIL && opt_defaults != NULL) {
                opt_defaults = lisp_cdr(opt_defaults);
            }
        }

        /* Bind rest parameter (collect remaining args as list) */
        if (rest_param) {
            env_define(new_env, LISP_SYM_VAL(rest_param), arg_list, NULL);
        }

        /* Evaluate body with tail position awareness (implicit progn) */
        /* Last expression in body is always in tail position (for non-tail calls) */
        LispObject *result = eval_progn(L, LISP_LAMBDA_BODY(func), new_env, 1);

        /* Trampoline loop: unwrap tail calls WITHOUT recursive apply() calls */
        /* This is the TCO fix: inline lambda execution to avoid C stack growth */
        while (result != NULL && LISP_TYPE(result) == LISP_TAIL_CALL) {
            LispObject *tail_func = LISP_TAIL_CALL_FUNC(result);
            LispObject *tail_args = LISP_TAIL_CALL_ARGS(result);

            /* Handle builtins: safe to call apply() (no nested trampoline recursion) */
            if (LISP_TYPE(tail_func) == LISP_BUILTIN) {
                result = apply(L, tail_func, tail_args, new_env, 0);
                continue;
            }

            /* Handle non-lambdas: error */
            if (LISP_TYPE(tail_func) != LISP_LAMBDA)
                lisp_raise_typed(L, sym_type_error, "Cannot apply non-function");

            /* INLINE LAMBDA EXECUTION (key fix: no apply() call for lambdas) */
            /* Pop previous lambda's frame before executing next tail call */
            pop_call_frame(L);

            /* Create NEW environment for tail-called lambda */
            Environment *tail_env = env_create(LISP_LAMBDA_CLOSURE(tail_func));
            if (LISP_LAMBDA_PACKAGE(tail_func) != NULL)
                tail_env->package = LISP_LAMBDA_PACKAGE(tail_func);

            /* Generate lambda name for stack trace */
            char tail_lambda_name[128];
            const char *tail_frame_name;
            LispObject *tail_lambda_params = LISP_LAMBDA_PARAMS(tail_func);

            if (LISP_LAMBDA_NAME(tail_func) != NULL) {
                tail_frame_name = LISP_LAMBDA_NAME(tail_func);
            } else if (tail_lambda_params != NIL && LISP_TYPE(tail_lambda_params) == LISP_CONS &&
                       lisp_car(tail_lambda_params) != NULL && LISP_TYPE(lisp_car(tail_lambda_params)) == LISP_SYMBOL) {
                snprintf(tail_lambda_name, sizeof(tail_lambda_name), "lambda/%s",
                         LISP_SYM_VAL(lisp_car(tail_lambda_params))->name);
                LISP_LAMBDA_NAME(tail_func) = GC_strdup(tail_lambda_name);
                tail_frame_name = LISP_LAMBDA_NAME(tail_func);
            } else {
                LISP_LAMBDA_NAME(tail_func) = "lambda";
                tail_frame_name = LISP_LAMBDA_NAME(tail_func);
            }

            /* Push call frame for tail-called lambda */
            push_call_frame_context(L, tail_frame_name, LISP_LAMBDA_CLOSURE(tail_func),
                                    LISP_LAMBDA_PACKAGE(tail_func));

            /* Bind parameters (with optional and rest support) */
            int tail_required_count = LISP_LAMBDA_REQUIRED_COUNT(tail_func);
            int tail_optional_count = LISP_LAMBDA_OPTIONAL_COUNT(tail_func);
            LispObject *tail_rest_param = LISP_LAMBDA_REST_PARAM(tail_func);

            /* Count arguments */
            int tail_arg_count = 0;
            LispObject *tail_arg_counter = tail_args;
            while (tail_arg_counter != NIL && tail_arg_counter != NULL) {
                tail_arg_count++;
                tail_arg_counter = lisp_cdr(tail_arg_counter);
            }

            /* Arity check */
            if (tail_arg_count < tail_required_count)
                lisp_raise_typed(L, sym_program_error, "Too few arguments to lambda");
            if (!tail_rest_param && tail_arg_count > tail_required_count + tail_optional_count)
                lisp_raise_typed(L, sym_program_error, "Too many arguments to lambda");

            /* Bind required parameters */
            LispObject *tail_params = LISP_LAMBDA_REQUIRED_PARAMS(tail_func);
            LispObject *tail_arg_list = tail_args;
            while (tail_params != NIL && tail_params != NULL) {
                LispObject *tail_param = lisp_car(tail_params);
                LispObject *tail_arg = lisp_car(tail_arg_list);
                env_define(tail_env, LISP_SYM_VAL(tail_param), tail_arg, NULL);
                tail_params = lisp_cdr(tail_params);
                tail_arg_list = lisp_cdr(tail_arg_list);
            }

            /* Bind optional parameters (default to nil) */
            LispObject *tail_opt_params = LISP_LAMBDA_OPTIONAL_PARAMS(tail_func);
            while (tail_opt_params != NIL && tail_opt_params != NULL) {
                LispObject *tail_param_sym = lisp_car(tail_opt_params);
                LispObject *tail_value = (tail_arg_list != NIL) ? lisp_car(tail_arg_list) : NIL;
                env_define(tail_env, LISP_SYM_VAL(tail_param_sym), tail_value, NULL);
                tail_opt_params = lisp_cdr(tail_opt_params);
                if (tail_arg_list != NIL) {
                    tail_arg_list = lisp_cdr(tail_arg_list);
                }
            }

            /* Bind rest parameter (collect remaining args as list) */
            if (tail_rest_param) {
                env_define(tail_env, LISP_SYM_VAL(tail_rest_param), tail_arg_list, NULL);
            }

            /* Execute lambda body (in tail position) */
            result = eval_progn(L, LISP_LAMBDA_BODY(tail_func), tail_env, 1);

            /* Update new_env to tail_env for next iteration */
            new_env = tail_env;

            /* Loop continues: if result is TAIL_CALL, unwrap it WITHOUT C stack growth */
        }

        /* Pop frame */
        pop_call_frame(L);

        return result;
    }

    return lisp_raise_typed(L, sym_type_error, "Cannot apply non-function");
}

/* unwind-protect special form
 * Syntax: (unwind-protect BODYFORM CLEANUP-FORMS...)
 *
 * Evaluates BODYFORM and always executes CLEANUP-FORMS: on normal return,
 * and while a signal raised inside BODYFORM unwinds past this form. A
 * cleanup that raises replaces the pending error. The body is never in tail
 * position — this C frame must stay live for the cleanup.
 */
static LispObject *eval_unwind_protect(Lisp *L, LispObject *args, Environment *env, int in_tail_position)
{
    (void)in_tail_position; /* Body is never in tail position - cleanup must run */

    if (args == NIL)
        return lisp_raise_typed(L, sym_program_error, "unwind-protect requires at least 1 argument");

    LispObject *bodyform = lisp_car(args);
    LispObject *cleanup_forms = lisp_cdr(args);

    EvalFrame frame;
    frame_push(L, &frame);

    if (EVAL_SETJMP(frame.buf) == 0) {
        LispObject *result = lisp_eval_internal(L, bodyform, env, 0);
        frame_pop(L, &frame);
        if (cleanup_forms != NIL)
            eval_progn(L, cleanup_forms, env, 0); /* value ignored; a raise propagates */
        return result;
    }

    frame_unwind(L, &frame);
    /* The frame is already popped, so a cleanup that raises goes outward and
     * replaces this pending error. The pending error itself travels in a
     * local: cleanup code that raises and catches its own errors cannot
     * clobber it. */
    LispObject *pending = frame.error;
    if (cleanup_forms != NIL)
        eval_progn(L, cleanup_forms, env, 0);
    lisp_raise(L, pending);
}

/* condition-case special form
 * Syntax: (condition-case VAR BODYFORM (ERROR-TYPE HANDLER-BODY...) ...)
 *
 * Evaluates BODYFORM. If it signals and a handler matches, control resumes
 * HERE — not at the failing call — with the error object bound to VAR in a
 * child environment of ENV. Nothing between the signal and this form runs.
 */
static LispObject *eval_condition_case(Lisp *L, LispObject *args, Environment *env, int in_tail_position)
{
    /* Validate before a frame exists: malformed forms raise outward. */
    if (args == NIL)
        lisp_raise_typed(L, sym_program_error, "condition-case requires at least 3 arguments");

    LispObject *var = lisp_car(args); /* Can be symbol or nil */
    if (var != NIL && LISP_TYPE(var) != LISP_SYMBOL)
        lisp_raise_typed(L, sym_type_error, "condition-case: VAR must be a symbol or nil");

    LispObject *rest = lisp_cdr(args);
    if (rest == NIL)
        lisp_raise_typed(L, sym_program_error, "condition-case: missing body");

    LispObject *bodyform = lisp_car(rest);
    LispObject *handlers = lisp_cdr(rest);

    /* Each handler must be (ERROR-SYMBOL BODY...) */
    for (LispObject *h = handlers; h != NIL && LISP_TYPE(h) == LISP_CONS; h = lisp_cdr(h)) {
        LispObject *handler = lisp_car(h);
        if (handler == NIL || LISP_TYPE(handler) != LISP_CONS)
            lisp_raise_typed(L, sym_type_error, "condition-case: handler must be a list");
        LispObject *handler_type = lisp_car(handler);
        if (handler_type == NIL || LISP_TYPE(handler_type) != LISP_SYMBOL)
            lisp_raise_typed(L, sym_type_error, "condition-case: handler type must be a symbol");
    }

    EvalFrame frame;
    frame_push(L, &frame);

    if (EVAL_SETJMP(frame.buf) == 0) {
        /* The body is never in tail position: this C frame must stay live. */
        LispObject *result = lisp_eval_internal(L, bodyform, env, 0);
        frame_pop(L, &frame);
        return result;
    }

    frame_unwind(L, &frame); /* pop BEFORE running the handler */
    LispObject *error = frame.error;
    /* An exit is not a condition: it unwinds past every handler to the
     * host's lisp_try_* boundary. */
    if (L->exit_pending)
        lisp_raise(L, error);
    LispObject *handler = condition_find_handler(L, handlers, error);
    if (handler == NIL)
        lisp_raise(L, error); /* no match: keep raising, same object, same trace */

    Environment *handler_env = env;
    if (var != NIL) {
        /* A child environment needs no restore: `define` inside the handler
         * is local to it, `set!` still reaches outer bindings, and a raising
         * handler cannot leave a clobbered binding behind. */
        handler_env = env_create(env);
        env_define(handler_env, LISP_SYM_VAL(var), error, NULL);
    }

    /* May be in tail position: the frame is already popped. */
    return eval_progn(L, lisp_cdr(handler), handler_env, in_tail_position);
}
