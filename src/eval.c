#include "../include/lisp.h"
#include "condition_internal.h"
#include "fiber_internal.h"
#include "native_builtins.h"
#include <stdlib.h>
#include <string.h>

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

/* ---- Explicit continuation machine ----------------------------------------
 *
 * Stage 1 of the asyncio ladder (ASYNC_STAGE1_DESIGN.md): evaluation is one
 * driver loop over GC-allocated continuation frames. Lisp-level
 * condition-case/unwind-protect are heap frames walked by machine_unwind;
 * lisp_raise still longjmps, to the C EvalFrame that is the root of the
 * current drive (or an enclosing LISP_UNWIND_PROTECT / lisp_try_* boundary).
 *
 * Invariants:
 *   I1 all Lisp control state is GC heap data (Machine, Frame are GC_malloc).
 *   I2 two modes: M_EVAL (evaluate expr in env) and M_RETURN (deliver value
 *      to cont); every form/call is a FrameKind transition.
 *   I3 m->tail == 1 implies the nearest cont is FRAME_CALL (or NULL at drive
 *      root); applying a lambda in tail position reuses the FRAME_CALL
 *      boundary. Builtins are never tail-called.
 *   I4 conditions are heap frames; machine_unwind runs cleanups/handlers as
 *      ordinary M_EVAL work.
 *   I5 nested drives (C islands) set m->parent/island (stage-2 barrier seat).
 *   I6 L->call_stack stays the single source for traces/profile/hygiene;
 *      FRAME_CALL owns one call-stack frame (prev_call_stack); step snapshots
 *      restore call-stack depth and L->macro_expansion.
 *   I7 no C stack switching; Boehm rules unchanged.
 *   I8 public C API and stage 0 Lisp surface unchanged.
 */

typedef enum
{
    M_EVAL,
    M_RETURN
} MachineMode;

typedef enum
{
    MACHINE_DONE,
    MACHINE_SUSPENDED
} MachineStop;

typedef enum
{
    MACHINE_START_NONE,
    MACHINE_START_APPLY
} MachineStart;

typedef enum
{
    FRAME_SEQ,
    FRAME_ARGS,
    FRAME_IF,
    FRAME_DEFINE,
    FRAME_SET,
    FRAME_LET,
    FRAME_LETSTAR,
    FRAME_NAMED_LET,
    FRAME_DO,
    FRAME_COND,
    FRAME_CASE,
    FRAME_AND,
    FRAME_OR,
    FRAME_QQ,
    FRAME_CALL,
    FRAME_CC,
    FRAME_UW,
    FRAME_PROMPT,
    FRAME_ITER
} FrameKind;

typedef enum
{
    ITER_MAP,
    ITER_FOREACH,
    ITER_FILTER
} IterKind;

typedef enum
{
    ARGS_OP,
    ARGS_ARGS
} ArgsPhase;

typedef enum
{
    CALL_BIND,
    CALL_DEFAULT,
    CALL_BODY
} CallPhase;

typedef enum
{
    DO_INIT,
    DO_TEST,
    DO_BODY,
    DO_STEP,
    DO_RESULT
} DoPhase;

typedef enum
{
    UW_BODY,
    UW_CLEANUP_NORMAL,
    UW_CLEANUP_ERROR
} UwPhase;

typedef enum
{
    QQ_CAR,
    QQ_CDR,
    QQ_WRAP,
    QQ_SPLICE_VAL,
    QQ_SPLICE_REST
} QqPhase;

typedef struct Frame
{
    FrameKind kind;
    struct Frame *parent;
    union
    {
        struct
        {
            LispObject *forms; /* remaining forms after the one evaluating */
            Environment *env;
            int tail; /* tail flag for the last form */
        } seq;
        struct
        {
            ArgsPhase phase;
            LispObject *func;
            LispObject *args; /* remaining arg forms after the one evaluating */
            LispObject *acc;
            LispObject *acc_tail;
            Environment *env;
            int tail;
        } args;
        struct
        {
            LispObject *then_expr;
            LispObject *else_expr;
            Environment *env;
            int tail;
        } if_;
        struct
        {
            LispObject *name; /* symbol object being defined */
            Environment *env;
        } define;
        struct
        {
            LispObject *name; /* symbol object being assigned */
            Environment *env;
        } set;
        struct
        {
            LispObject *bindings; /* remaining bindings (current not yet bound) */
            LispObject *name;     /* current binding name while its init runs */
            Environment *new_env;
            Environment *outer_env;
            LispObject *body;
            int tail;
        } let;
        struct
        {
            LispObject *bindings;
            LispObject *name;
            Environment *new_env;
            LispObject *body;
            int tail;
        } letstar;
        struct
        {
            LispObject *inits; /* remaining init forms (current not included) */
            Environment *env;  /* outer env */
            LispObject *lambda;
            LispObject *acc;
            LispObject *acc_tail;
            int tail;
        } named_let;
        struct
        {
            DoPhase phase;
            LispObject *bindings;
            LispObject *test_expr;
            LispObject *result_rest;
            LispObject *body_exprs;
            Environment *loop_env;
            Environment *outer_env;
            LispObject *cursor;
            LispObject *body_cursor;
            LispObject *name;
        } do_;
        struct
        {
            LispObject *clauses; /* current clause and rest */
            LispObject *result;  /* current clause result forms */
            Environment *env;
            int tail;
        } cond_;
        struct
        {
            LispObject *clauses;
            Environment *env;
            int tail;
        } case_;
        struct
        {
            LispObject *forms; /* remaining operands after the one evaluating */
            Environment *env;
            int tail;
        } logic; /* FRAME_AND / FRAME_OR */
        struct
        {
            QqPhase phase;
            LispObject *expr; /* template node being walked */
            Environment *env;
            int level;
            Environment *rename_scope;
            Package *rename_pkg;
            int in_quote;
            LispObject *saved; /* car result / head symbol / splice value */
        } qq;
        struct
        {
            CallPhase phase;
            CallStackFrame *prev_call_stack;
            LispObject *func;
            Environment *env; /* new call env */
            LispObject *opt_params;
            LispObject *opt_defaults;
            LispObject *arg_list;
            LispObject *rest_param;
            LispObject *body;
            LispObject *param_sym;
            LispObject *default_expr;
        } call;
        struct
        {
            LispObject *var; /* symbol object or NIL */
            LispObject *handlers;
            Environment *env;
            int tail;
        } cc;
        struct
        {
            UwPhase phase;
            LispObject *cleanup_forms;
            Environment *env;
            LispObject *saved; /* body result or pending error */
        } uw;
        struct
        {
            FiberInfo *fiber;
        } prompt;
        struct
        {
            IterKind kind;
            LispObject *func;
            LispObject *cursor;
            LispObject *item;
            LispObject *acc;
            LispObject *acc_tail;
            Environment *env;
        } iter;
    } u;
} Frame;

typedef struct Machine
{
    struct Machine *parent; /* enclosing drive when this is a C island */
    int island;             /* nested drive with no fiber prompt */
    MachineStart start;
    LispObject *start_func;
    LispObject *start_args;
    MachineMode mode;
    LispObject *expr;
    Environment *env;
    int tail;
    LispObject *value;
    Frame *cont;
    EvalFrame *drive_root;
    CallStackFrame *entry_call_stack;
    unsigned long entry_call_depth;
    struct MacroExpansion *entry_macro_expansion;
    unsigned long step_call_depth;
    struct MacroExpansion *step_macro_expansion;
    unsigned long steps;
    FiberInfo *fiber;                  /* non-NULL on a fiber's own machine */
    const char *island_name;           /* top call frame at island entry */
    int suspend_requested;             /* set by %fiber-suspend! */
    CallStackFrame *parked_call_stack; /* fiber call stack while parked */
    unsigned long parked_call_stack_depth;
    unsigned long drive_outer_call_depth; /* outer depth to restore on exit */
} Machine;

/* Forward declarations */
static LispObject *expand_macro(Lisp *L, LispObject *macro, LispObject *args, Environment *env);
static void machine_apply(Lisp *L, Machine *m, LispObject *func, LispObject *args, Environment *env, int tail);
static void machine_begin_progn(Lisp *L, Machine *m, LispObject *forms, Environment *env, int tail);
static void machine_return(Lisp *L, Machine *m);
static int machine_unwind(Lisp *L, Machine *m, LispObject *err);
static _Noreturn void machine_propagate(Lisp *L, Machine *m, LispObject *err);
static void machine_eval_args(Lisp *L, Machine *m, LispObject *func, LispObject *args, LispObject *acc, LispObject *acc_tail,
                              Environment *env, int tail);
static void machine_begin_call(Lisp *L, Machine *m, LispObject *func, LispObject *args, Environment *env, int tail);
static int machine_try_eval_atomic(Lisp *L, LispObject *expr, Environment *env, LispObject **out);
static void machine_qq_begin(Lisp *L, Machine *m, LispObject *expr, Environment *env, int level, Environment *rename_scope,
                             Package *rename_pkg, int in_quote);
static void machine_dispatch_cons(Lisp *L, Machine *m);
static void machine_let_next(Lisp *L, Machine *m, Frame *f);
static void machine_letstar_next(Lisp *L, Machine *m, Frame *f);
static void machine_named_let_begin(Lisp *L, Machine *m, LispObject *name, LispObject *bindings, LispObject *body);
static void machine_named_let_next(Lisp *L, Machine *m, Frame *f);
static void machine_do_next_init(Lisp *L, Machine *m, Frame *f);
static void machine_do_next_body(Lisp *L, Machine *m, Frame *f);
static void machine_do_next_step(Lisp *L, Machine *m, Frame *f);
static void machine_cond_next(Lisp *L, Machine *m, LispObject *clauses, Environment *env, int tail);
static void machine_case_select(Lisp *L, Machine *m, LispObject *key, LispObject *clauses, Environment *env, int tail);
static void machine_call_continue_bind(Lisp *L, Machine *m, Frame *f);
static void machine_resume_unwind(Lisp *L, Machine *m, LispObject *err);
static void machine_set_eval(Machine *m, LispObject *expr, Environment *env, int tail);
static void machine_set_return(Machine *m, LispObject *value);
static void machine_setup_call(Lisp *L, Machine *m, Frame *f, LispObject *func, LispObject *args);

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

/* ---- Machine helpers ------------------------------------------------------ */

static Machine *machine_alloc(void)
{
    return GC_malloc(sizeof(Machine));
}

static Frame *frame_new(Machine *m, FrameKind kind)
{
    Frame *f = GC_malloc(sizeof(Frame));
    f->kind = kind;
    f->parent = m->cont;
    m->cont = f;
    return f;
}

static void machine_set_eval(Machine *m, LispObject *expr, Environment *env, int tail)
{
    m->mode = M_EVAL;
    m->expr = expr;
    m->env = env;
    m->tail = tail;
}

static void machine_set_return(Machine *m, LispObject *value)
{
    m->mode = M_RETURN;
    m->value = value;
}

static void machine_begin_progn(Lisp *L, Machine *m, LispObject *forms, Environment *env, int tail)
{
    (void)L;
    if (forms == NIL || forms == NULL) {
        machine_set_return(m, NIL);
        return;
    }
    LispObject *first = lisp_car(forms);
    LispObject *rest = lisp_cdr(forms);
    if (rest == NIL || rest == NULL) {
        machine_set_eval(m, first, env, tail);
        return;
    }
    Frame *f = frame_new(m, FRAME_SEQ);
    f->u.seq.forms = rest;
    f->u.seq.env = env;
    f->u.seq.tail = tail;
    machine_set_eval(m, first, env, 0);
}

/* Self-evaluating values and symbol lookup resolve without leaving the step.
 * Returns 1 and sets *out on success, 0 when the expression must be evaluated
 * by the machine (a cons or a tail-call-free unknown form). The caller is
 * responsible for the per-expression interrupt check. */
static int machine_try_eval_atomic(Lisp *L, LispObject *expr, Environment *env, LispObject **out)
{
    if (expr == NULL || expr == NIL) {
        *out = NIL;
        return 1;
    }
    switch (LISP_TYPE(expr)) {
    case LISP_NIL:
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
    case LISP_ERROR:
    case LISP_FIBER:
        *out = expr;
        return 1;
    case LISP_SYMBOL:
    {
        Symbol *sym = LISP_SYM_VAL(expr);
        LispObject *value = lisp_resolve_value(L, env, sym);
        if (value == NULL) {
            char error[256];
            if (sym->namespace != NULL)
                snprintf(error, sizeof(error), "Undefined symbol: %s%s%s", sym->namespace,
                         sym->namespace_private ? "::" : ":", sym->name);
            else
                snprintf(error, sizeof(error), "Undefined symbol: %s", sym->name);
            lisp_raise_typed_data(L, sym_unbound_variable, error, expr);
        }
        *out = value;
        return 1;
    }
    default:
        return 0;
    }
}

static void machine_eval_args(Lisp *L, Machine *m, LispObject *func, LispObject *args, LispObject *acc, LispObject *acc_tail,
                              Environment *env, int tail)
{
    while (args != NIL && args != NULL) {
        LispObject *arg_form = lisp_car(args);
        LispObject *rest = lisp_cdr(args);
        lisp_check_interrupt(L);
        LispObject *val = NIL;
        if (machine_try_eval_atomic(L, arg_form, env, &val)) {
            LispObject *node = lisp_make_cons(val, NIL);
            if (acc == NIL) {
                acc = node;
                acc_tail = node;
            } else {
                LISP_CDR(acc_tail) = node;
                acc_tail = node;
            }
            if (lisp_object_has_alias(val))
                lisp_mark_cons_chain(acc);
            args = rest;
            continue;
        }
        Frame *f = frame_new(m, FRAME_ARGS);
        f->u.args.phase = ARGS_ARGS;
        f->u.args.func = func;
        f->u.args.args = rest;
        f->u.args.acc = acc;
        f->u.args.acc_tail = acc_tail;
        f->u.args.env = env;
        f->u.args.tail = tail;
        machine_set_eval(m, arg_form, env, 0);
        return;
    }
    machine_apply(L, m, func, acc, env, tail);
}

static void machine_begin_call(Lisp *L, Machine *m, LispObject *func, LispObject *args, Environment *env, int tail)
{
    if (LISP_TYPE(func) == LISP_MACRO) {
        LispObject *expansion = expand_macro(L, func, args, env);
        machine_set_eval(m, expansion, env, tail);
        return;
    }
    machine_eval_args(L, m, func, args, NIL, NULL, env, tail);
}

static void machine_call_continue_bind(Lisp *L, Machine *m, Frame *f)
{
    while (f->u.call.opt_params != NIL && f->u.call.opt_params != NULL) {
        LispObject *param_sym = lisp_car(f->u.call.opt_params);
        LispObject *defaults = f->u.call.opt_defaults;
        LispObject *default_expr = (defaults != NIL && defaults != NULL) ? lisp_car(defaults) : NIL;
        if (f->u.call.arg_list != NIL && f->u.call.arg_list != NULL) {
            LispObject *value = lisp_car(f->u.call.arg_list);
            f->u.call.arg_list = lisp_cdr(f->u.call.arg_list);
            env_define(f->u.call.env, LISP_SYM_VAL(param_sym), value, NULL);
            f->u.call.opt_params = lisp_cdr(f->u.call.opt_params);
            if (defaults != NIL && defaults != NULL)
                f->u.call.opt_defaults = lisp_cdr(defaults);
            continue;
        }
        /* Missing optional argument: evaluate its default expression in the
         * new call environment (it may reference earlier parameters). */
        f->u.call.phase = CALL_DEFAULT;
        f->u.call.param_sym = param_sym;
        f->u.call.default_expr = default_expr;
        machine_set_eval(m, default_expr, f->u.call.env, 0);
        return;
    }

    if (f->u.call.rest_param != NULL && f->u.call.rest_param != NIL) {
        env_define(f->u.call.env, LISP_SYM_VAL(f->u.call.rest_param), f->u.call.arg_list, NULL);
        f->u.call.rest_param = NULL;
    }

    f->u.call.phase = CALL_BODY;
    machine_begin_progn(L, m, f->u.call.body, f->u.call.env, 1);
}

/* Push/bind a lambda call exactly like the old apply() lambda path: env from
 * closure, frame naming, call-stack frame, arity check, required params, then
 * optional defaults / rest / body through machine_call_continue_bind. */
static void machine_setup_call(Lisp *L, Machine *m, Frame *f, LispObject *func, LispObject *args)
{
    Environment *new_env = env_create(LISP_LAMBDA_CLOSURE(func));
    if (LISP_LAMBDA_PACKAGE(func) != NULL)
        new_env->package = LISP_LAMBDA_PACKAGE(func);

    char lambda_name[128];
    const char *frame_name;
    LispObject *lambda_params = LISP_LAMBDA_PARAMS(func);

    if (LISP_LAMBDA_NAME(func) != NULL) {
        frame_name = LISP_LAMBDA_NAME(func);
    } else if (lambda_params != NIL && LISP_TYPE(lambda_params) == LISP_CONS && lisp_car(lambda_params) != NULL &&
               LISP_TYPE(lisp_car(lambda_params)) == LISP_SYMBOL) {
        snprintf(lambda_name, sizeof(lambda_name), "lambda/%s", LISP_SYM_VAL(lisp_car(lambda_params))->name);
        LISP_LAMBDA_NAME(func) = GC_strdup(lambda_name);
        frame_name = LISP_LAMBDA_NAME(func);
    } else {
        LISP_LAMBDA_NAME(func) = "lambda";
        frame_name = LISP_LAMBDA_NAME(func);
    }

    push_call_frame_context(L, frame_name, LISP_LAMBDA_CLOSURE(func), LISP_LAMBDA_PACKAGE(func));

    int required_count = LISP_LAMBDA_REQUIRED_COUNT(func);
    int optional_count = LISP_LAMBDA_OPTIONAL_COUNT(func);
    LispObject *rest_param = LISP_LAMBDA_REST_PARAM(func);

    int arg_count = 0;
    LispObject *arg_counter = args;
    while (arg_counter != NIL && arg_counter != NULL) {
        arg_count++;
        arg_counter = lisp_cdr(arg_counter);
    }

    if (arg_count < required_count)
        lisp_raise_typed(L, sym_program_error, "Too few arguments to lambda");
    if (!rest_param && arg_count > required_count + optional_count)
        lisp_raise_typed(L, sym_program_error, "Too many arguments to lambda");

    LispObject *params = LISP_LAMBDA_REQUIRED_PARAMS(func);
    LispObject *arg_list = args;
    while (params != NIL && params != NULL) {
        LispObject *param = lisp_car(params);
        LispObject *arg = lisp_car(arg_list);
        env_define(new_env, LISP_SYM_VAL(param), arg, NULL);
        params = lisp_cdr(params);
        arg_list = lisp_cdr(arg_list);
    }

    f->u.call.phase = CALL_BIND;
    f->u.call.func = func;
    f->u.call.env = new_env;
    f->u.call.opt_params = LISP_LAMBDA_OPTIONAL_PARAMS(func);
    f->u.call.opt_defaults = LISP_LAMBDA_OPTIONAL_DEFAULTS(func);
    f->u.call.arg_list = arg_list;
    f->u.call.rest_param = rest_param;
    f->u.call.body = LISP_LAMBDA_BODY(func);
    f->u.call.param_sym = NIL;
    f->u.call.default_expr = NIL;

    machine_call_continue_bind(L, m, f);
}

static const char *iter_who(IterKind kind)
{
    switch (kind) {
    case ITER_MAP:
        return "map";
    case ITER_FOREACH:
        return "for-each";
    case ITER_FILTER:
        return "filter";
    }
    return "map";
}

static void iter_append(Lisp *L, Frame *f, LispObject *item)
{
    (void)L;
    LispObject *node = lisp_make_cons(item, NIL);
    if (f->u.iter.acc == NIL) {
        f->u.iter.acc = node;
        f->u.iter.acc_tail = node;
    } else {
        LISP_CDR(f->u.iter.acc_tail) = node;
        f->u.iter.acc_tail = node;
    }
    if (lisp_object_has_alias(item))
        lisp_mark_cons_chain(f->u.iter.acc);
}

static void iter_list_error(Lisp *L, IterKind kind)
{
    char msg[128];
    snprintf(msg, sizeof(msg), "%s requires a list", iter_who(kind));
    lisp_raise_typed(L, sym_type_error, msg);
}

static void machine_iter_begin(Lisp *L, Machine *m, IterKind kind, LispObject *func, LispObject *list, Environment *env)
{
    if (list == NIL || list == NULL) {
        machine_set_return(m, NIL);
        return;
    }
    if (LISP_TYPE(list) != LISP_CONS)
        iter_list_error(L, kind);
    Frame *f = frame_new(m, FRAME_ITER);
    f->u.iter.kind = kind;
    f->u.iter.func = func;
    f->u.iter.cursor = list;
    f->u.iter.item = lisp_car(list);
    f->u.iter.acc = NIL;
    f->u.iter.acc_tail = NULL;
    f->u.iter.env = env;
    machine_apply(L, m, func, lisp_make_cons(f->u.iter.item, NIL), env, 0);
}

static void machine_apply_native(Lisp *L, Machine *m, int kind, LispObject *args, Environment *env)
{
    if (kind == LISP_NATIVE_EVAL) {
        LispObject *expr = lisp_check_eval_args(L, args);
        machine_set_eval(m, expr, env, 0);
        return;
    }
    if (kind == LISP_NATIVE_APPLY) {
        LispObject *func = NULL;
        LispObject *arglist = NIL;
        lisp_check_apply_args(L, args, &func, &arglist);
        machine_apply(L, m, func, arglist, env, 0);
        return;
    }
    const char *who;
    IterKind ik;
    switch (kind) {
    case LISP_NATIVE_MAP:
    case LISP_NATIVE_MAPCAR:
        who = "map";
        ik = ITER_MAP;
        break;
    case LISP_NATIVE_FOREACH:
        who = "for-each";
        ik = ITER_FOREACH;
        break;
    case LISP_NATIVE_FILTER:
        who = "filter";
        ik = ITER_FILTER;
        break;
    default:
        lisp_raise_error(L, "internal error: unknown native builtin kind");
    }
    LispObject *func = NULL;
    LispObject *list = NIL;
    lisp_check_iter_args(L, who, args, &func, &list);
    machine_iter_begin(L, m, ik, func, list, env);
}

static void machine_apply(Lisp *L, Machine *m, LispObject *func, LispObject *args, Environment *env, int tail)
{
    if (LISP_TYPE(func) == LISP_BUILTIN) {
        int native_kind = LISP_NATIVE_KIND(func);
        if (native_kind != LISP_NATIVE_NONE) {
            machine_apply_native(L, m, native_kind, args, env);
            return;
        }
        /* Builtins are a C boundary and never tail-called. They return a
         * value or raise; a returned LISP_ERROR object is data. */
        push_call_frame(L, LISP_BUILTIN_NAME(func));
        LispObject *result = LISP_BUILTIN_FUNC(func)(L, args, env);
        pop_call_frame(L);
        if (m->suspend_requested)
            return; /* machine_loop returns MACHINE_SUSPENDED at the top */
        machine_set_return(m, result);
        return;
    }

    if (LISP_TYPE(func) == LISP_LAMBDA) {
        if (tail && m->cont != NULL) {
            assert(m->cont->kind == FRAME_CALL);
            assert(m->cont->u.call.phase == CALL_BODY);
        }
        int reuse = tail && m->cont != NULL && m->cont->kind == FRAME_CALL && m->cont->u.call.phase == CALL_BODY;
        Frame *f;
        if (reuse) {
            f = m->cont;
            assert(L->call_stack != NULL);
            assert(L->call_stack->parent == f->u.call.prev_call_stack);
            pop_call_frame(L);
        } else {
            f = frame_new(m, FRAME_CALL);
            f->u.call.prev_call_stack = L->call_stack;
            f->u.call.phase = CALL_BIND;
        }
        machine_setup_call(L, m, f, func, args);
        return;
    }

    lisp_raise_typed(L, sym_type_error, "Cannot apply non-function");
}

static _Noreturn void machine_propagate(Lisp *L, Machine *m, LispObject *err)
{
    if (m->fiber != NULL) {
        /* A fiber drive's entry state is the fiber base, not the outer
         * scheduler drive. Restore the outer context from the drive root
         * snapshot, mark the fiber aborted, and re-raise outward. */
        FiberInfo *fiber = m->fiber;
        EvalFrame *drive = m->drive_root;
        Machine *outer = m->parent;
        assert(drive != NULL);
        assert(L->eval_frame == drive);
        fiber->state = FIBER_ABORTED;
        fiber->error = err;
        fiber->wait_token = NIL;
        fiber->machine = NULL;
        m->parked_call_stack = NULL;
        m->parked_call_stack_depth = 0;
        m->cont = NULL;
        L->call_stack = drive->call_stack;
        L->call_stack_depth = m->drive_outer_call_depth;
        L->macro_expansion = drive->macro_expansion;
        frame_unwind(L, drive);
        m->drive_root = NULL;
        m->fiber = NULL;
        m->parent = NULL;
        L->machine = outer;
        lisp_raise(L, err);
    }

    assert(L->eval_frame == m->drive_root);
    assert(L->call_stack == m->entry_call_stack);
    assert(L->call_stack_depth == m->entry_call_depth);
    L->macro_expansion = m->entry_macro_expansion;
    L->eval_frame = m->drive_root->parent;
    L->machine = m->parent;
    lisp_raise(L, err);
}

static int machine_unwind(Lisp *L, Machine *m, LispObject *err)
{
    while (m->cont != NULL) {
        Frame *f = m->cont;
        m->cont = f->parent;
        switch (f->kind) {
        case FRAME_CALL:
            while (L->call_stack != f->u.call.prev_call_stack)
                pop_call_frame(L);
            break;
        case FRAME_UW:
            switch (f->u.uw.phase) {
            case UW_BODY:
                if (f->u.uw.cleanup_forms != NIL && f->u.uw.cleanup_forms != NULL) {
                    f->u.uw.phase = UW_CLEANUP_ERROR;
                    f->u.uw.saved = err;
                    m->cont = f; /* cleanup's continuation */
                    machine_begin_progn(L, m, f->u.uw.cleanup_forms, f->u.uw.env, 0);
                    return 1;
                }
                break; /* no cleanup forms: keep unwinding */
            case UW_CLEANUP_NORMAL:
            case UW_CLEANUP_ERROR:
                /* A cleanup raised: the new error replaces the pending one
                 * and unwinds past this frame (never re-run the cleanup). */
                break;
            }
            break;
        case FRAME_CC:
        {
            if (L->exit_pending)
                break; /* exit is not a condition */
            LispObject *handler = condition_find_handler(L, f->u.cc.handlers, err);
            if (handler == NIL)
                break;
            Environment *handler_env = f->u.cc.env;
            if (f->u.cc.var != NIL) {
                handler_env = env_create(f->u.cc.env);
                env_define(handler_env, LISP_SYM_VAL(f->u.cc.var), err, NULL);
            }
            machine_begin_progn(L, m, lisp_cdr(handler), handler_env, f->u.cc.tail);
            return 1;
        }
        case FRAME_PROMPT:
        {
            FiberInfo *fiber = f->u.prompt.fiber;
            if (L->exit_pending || condition_error_type_is(L, err, sym_interrupt_error)) {
                /* interrupt and exit are not conditions: drop the prompt and
                 * let the walk exhaust so the driver aborts the fiber and
                 * propagates outward. */
                break;
            }
            fiber->state = FIBER_REJECTED;
            fiber->error = err;
            fiber->wait_token = NIL;
            m->cont = f->parent;
            machine_set_return(m, NIL);
            return 1;
        }
        default:
            break; /* ordinary continuation: drop it */
        }
    }
    return 0;
}

static void machine_resume_unwind(Lisp *L, Machine *m, LispObject *err)
{
    if (!machine_unwind(L, m, err))
        machine_propagate(L, m, err);
}

static MachineStop machine_loop(Lisp *L, Machine *m)
{
    for (;;) {
        if (m->suspend_requested) {
            m->suspend_requested = 0;
            return MACHINE_SUSPENDED;
        }
        m->step_call_depth = L->call_stack_depth;
        m->step_macro_expansion = L->macro_expansion;
        m->steps++;

        if (m->mode == M_EVAL) {
            lisp_check_interrupt(L);
            LispObject *expr = m->expr;
            if (expr == NULL || expr == NIL) {
                m->value = NIL;
                m->mode = M_RETURN;
                continue;
            }
            switch (LISP_TYPE(expr)) {
            case LISP_NIL:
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
            case LISP_ERROR:
            case LISP_FIBER:
                m->value = expr;
                m->mode = M_RETURN;
                continue;
            case LISP_SYMBOL:
            {
                LispObject *value = NIL;
                machine_try_eval_atomic(L, expr, m->env, &value);
                m->value = value;
                m->mode = M_RETURN;
                continue;
            }
            case LISP_CONS:
                machine_dispatch_cons(L, m);
                continue;
            }
            lisp_raise_error(L, "Unknown expression type");
        }

        /* M_RETURN */
        if (m->cont == NULL)
            return MACHINE_DONE;
        machine_return(L, m);
    }
}

static LispObject *machine_drive(Lisp *L, Machine *m)
{
    EvalFrame drive;
    frame_push(L, &drive); /* root signal target for this drive */
    m->drive_root = &drive;
    m->entry_call_stack = drive.call_stack;
    m->entry_call_depth = L->call_stack_depth;
    m->entry_macro_expansion = drive.macro_expansion;
    m->parent = L->machine;
    m->fiber = NULL;
    m->island = (m->parent != NULL);
    m->island_name = m->island
                         ? ((L->call_stack != NULL && L->call_stack->function_name != NULL)
                                ? L->call_stack->function_name
                                : "C call")
                         : NULL;
    L->machine = m;

    LispObject *volatile result = NULL;
    for (;;) {
        if (EVAL_SETJMP(drive.buf) == 0) {
            m->step_call_depth = L->call_stack_depth;
            m->step_macro_expansion = L->macro_expansion;
            if (m->start == MACHINE_START_APPLY) {
                m->start = MACHINE_START_NONE;
                machine_apply(L, m, m->start_func, m->start_args, m->env, 0);
            }
            MachineStop stop = machine_loop(L, m);
            assert(stop == MACHINE_DONE); /* barrier prevents island/top-level suspend */
            (void)stop;
            result = m->value;
            break;
        }
        /* lisp_raise jumped here: drive.error was set just before the jump */
        LispObject *err = drive.error;
        drive.error = NULL;
        /* Undo the abandoned step's C pushes (builtin/macro call frames and
         * any macro expansion context installed by the step). */
        while (L->call_stack_depth > m->step_call_depth)
            pop_call_frame(L);
        L->macro_expansion = m->step_macro_expansion;
        if (!machine_unwind(L, m, err))
            machine_propagate(L, m, err);
    }

    assert(L->call_stack == m->entry_call_stack);
    assert(L->call_stack_depth == m->entry_call_depth);
    assert(L->macro_expansion == m->entry_macro_expansion);
    L->eval_frame = drive.parent; /* pop the drive root manually */
    L->machine = m->parent;
    return (LispObject *)result;
}

/* ---- Entry helpers -------------------------------------------------------- */

static LispObject *machine_run_eval(Lisp *L, LispObject *expr, Environment *env, int tail)
{
    Machine *m = machine_alloc();
    m->mode = M_EVAL;
    m->expr = expr;
    m->env = env;
    m->tail = tail;
    return machine_drive(L, m);
}

static LispObject *machine_run_progn(Lisp *L, LispObject *forms, Environment *env, int tail)
{
    Machine *m = machine_alloc();
    machine_begin_progn(L, m, forms, env, tail);
    return machine_drive(L, m);
}

static LispObject *machine_run_apply(Lisp *L, LispObject *func, LispObject *args, Environment *env)
{
    Machine *m = machine_alloc();
    m->start = MACHINE_START_APPLY;
    m->start_func = func;
    m->start_args = args;
    m->env = env;
    return machine_drive(L, m);
}

/* ---- Fibers ---------------------------------------------------------------
 *
 * A fiber is a GC FiberInfo holding a parked Machine with a FRAME_PROMPT at
 * the bottom of its continuation chain. Suspension is a machine stop
 * (MACHINE_SUSPENDED) requested by %fiber-suspend!; resuming re-enters the
 * drive with M_RETURN (value) or machine_unwind (error). The fiber's live
 * call stack is detached while parked and swapped back in on resume.
 */

typedef enum
{
    FIBER_RESUME_START,
    FIBER_RESUME_VALUE,
    FIBER_RESUME_ERROR
} FiberResume;

static FiberInfo *fiber_info_checked(Lisp *L, LispObject *fiber, const char *who)
{
    if (fiber == NULL || LISP_TYPE(fiber) != LISP_FIBER) {
        char msg[128];
        snprintf(msg, sizeof(msg), "%s: expected a fiber", who);
        lisp_raise_typed(L, sym_type_error, msg);
    }
    return fiber->value.fiber;
}

static LispObject *fiber_state_keyword_impl(Lisp *L, FiberInfo *f)
{
    switch (f->state) {
    case FIBER_NEW:
        return lisp_make_keyword(L, ":new");
    case FIBER_RUNNING:
        return lisp_make_keyword(L, ":running");
    case FIBER_SUSPENDED:
        return lisp_make_keyword(L, ":suspended");
    case FIBER_FULFILLED:
        return lisp_make_keyword(L, ":fulfilled");
    case FIBER_REJECTED:
        return lisp_make_keyword(L, ":rejected");
    case FIBER_ABORTED:
        return lisp_make_keyword(L, ":aborted");
    default:
        return NIL;
    }
}

static FiberInfo *current_fiber_or_error(Lisp *L)
{
    Machine *m = L->machine;
    if (m != NULL && m->fiber != NULL)
        return m->fiber;
    int has_ancestor_fiber = 0;
    for (Machine *x = m; x != NULL; x = x->parent) {
        if (x->fiber != NULL) {
            has_ancestor_fiber = 1;
            break;
        }
    }
    if (has_ancestor_fiber) {
        const char *name = (m != NULL && m->island_name != NULL && m->island_name[0] != '\0')
                               ? m->island_name
                               : "C call";
        char msg[256];
        snprintf(msg, sizeof(msg), "async:await: cannot suspend across C boundary '%s'", name);
        lisp_raise_typed(L, sym_program_error, msg);
    }
    lisp_raise_typed(L, sym_program_error, "async:await: no running fiber");
}

static void fiber_restore_outer(Lisp *L, Machine *m, EvalFrame *drive, Machine *outer)
{
    L->call_stack = drive->call_stack;
    L->call_stack_depth = m->drive_outer_call_depth;
    L->macro_expansion = drive->macro_expansion;
    frame_pop(L, drive);
    L->machine = outer;
}

static void fiber_drive(Lisp *L, FiberInfo *f, FiberResume how, LispObject *arg)
{
    Machine *m = f->machine;
    assert(m != NULL);
    Machine *outer = L->machine;
    EvalFrame drive;

    /* Snapshot the outer dynamic state while it is active. */
    frame_push(L, &drive);
    m->drive_outer_call_depth = L->call_stack_depth;

    /* Switch to the fiber's detached state. */
    L->call_stack = m->parked_call_stack;
    L->call_stack_depth = m->parked_call_stack_depth;
    m->parked_call_stack = NULL;
    m->parked_call_stack_depth = 0;
    L->macro_expansion = NULL;
    f->state = FIBER_RUNNING;
    m->fiber = f;
    m->parent = outer;
    m->island = 0;
    m->island_name = NULL;
    m->drive_root = &drive;
    m->entry_call_stack = L->call_stack;
    m->entry_call_depth = L->call_stack_depth;
    m->entry_macro_expansion = NULL;
    L->machine = m;

    volatile int first_setup = 1;
    for (;;) {
        if (EVAL_SETJMP(drive.buf) == 0) {
            m->step_call_depth = L->call_stack_depth;
            m->step_macro_expansion = L->macro_expansion;
            if (first_setup) {
                first_setup = 0;
                if (how == FIBER_RESUME_START) {
                    machine_apply(L, m, f->thunk, NIL, L->env, 0);
                } else if (how == FIBER_RESUME_VALUE) {
                    m->value = arg;
                    m->mode = M_RETURN;
                } else {
                    /* Resume with an error raised at the await point. */
                    if (!machine_unwind(L, m, arg))
                        machine_propagate(L, m, arg);
                }
            }
            MachineStop stop = machine_loop(L, m);
            if (stop == MACHINE_SUSPENDED) {
                assert(L->eval_frame == &drive);
                assert(L->macro_expansion == NULL);
                assert(m->cont != NULL);
                assert(f->wait_token != NIL);
                m->parked_call_stack = L->call_stack;
                m->parked_call_stack_depth = L->call_stack_depth;
                m->drive_root = NULL;
                m->parent = NULL;
                m->fiber = NULL;
                f->state = FIBER_SUSPENDED;
                fiber_restore_outer(L, m, &drive, outer);
                return;
            }
            /* Prompt completed the fiber. */
            assert(f->state == FIBER_FULFILLED || f->state == FIBER_REJECTED);
            assert(L->call_stack == NULL);
            assert(L->call_stack_depth == 0);
            assert(m->cont == NULL);
            m->drive_root = NULL;
            m->parent = NULL;
            m->fiber = NULL;
            m->cont = NULL;
            f->machine = NULL;
            fiber_restore_outer(L, m, &drive, outer);
            return;
        }
        /* lisp_raise jumped here: undo the abandoned step's C pushes. */
        LispObject *err = drive.error;
        drive.error = NULL;
        while (L->call_stack_depth > m->step_call_depth)
            pop_call_frame(L);
        L->macro_expansion = m->step_macro_expansion;
        if (!machine_unwind(L, m, err))
            machine_propagate(L, m, err);
    }
}

LispObject *lisp_fiber_make(Lisp *L, LispObject *thunk, LispObject *result)
{
    (void)L;
    LispObject *obj = GC_malloc(sizeof(LispObject));
    obj->type = LISP_FIBER;
    obj->flags = 0;
    FiberInfo *f = GC_malloc(sizeof(FiberInfo));
    f->machine = NULL;
    f->thunk = thunk;
    f->result = result;
    f->value = NIL;
    f->error = NIL;
    f->wait_token = NIL;
    f->cancel_error = NIL;
    f->state = FIBER_NEW;
    f->cancel_pending = 0;
    f->self = obj;
    obj->value.fiber = f;
    return obj;
}

LispObject *lisp_fiber_state_keyword(Lisp *L, LispObject *fiber)
{
    FiberInfo *f = fiber_info_checked(L, fiber, "%fiber-state");
    return fiber_state_keyword_impl(L, f);
}

LispObject *lisp_fiber_start(Lisp *L, LispObject *fiber)
{
    FiberInfo *f = fiber_info_checked(L, fiber, "%fiber-start");
    if (f->state != FIBER_NEW)
        lisp_raise_typed(L, sym_program_error, "%fiber-start: fiber is not new");
    if (f->machine == NULL) {
        Machine *m = machine_alloc();
        Frame *prompt = GC_malloc(sizeof(Frame));
        prompt->kind = FRAME_PROMPT;
        prompt->parent = NULL;
        prompt->u.prompt.fiber = f;
        m->cont = prompt;
        f->machine = m;
    }
    fiber_drive(L, f, FIBER_RESUME_START, NIL);
    return fiber_state_keyword_impl(L, f);
}

LispObject *lisp_fiber_resume_value(Lisp *L, LispObject *fiber, LispObject *token, LispObject *value)
{
    FiberInfo *f = fiber_info_checked(L, fiber, "%fiber-resume-value");
    if (f->state != FIBER_SUSPENDED || f->wait_token != token)
        return NIL;
    f->wait_token = NIL;
    fiber_drive(L, f, FIBER_RESUME_VALUE, value);
    return fiber_state_keyword_impl(L, f);
}

LispObject *lisp_fiber_resume_error(Lisp *L, LispObject *fiber, LispObject *token, LispObject *error)
{
    FiberInfo *f = fiber_info_checked(L, fiber, "%fiber-resume-error");
    if (error == NULL || LISP_TYPE(error) != LISP_ERROR)
        lisp_raise_typed(L, sym_type_error, "%fiber-resume-error: expected an error object");
    if (f->state != FIBER_SUSPENDED || f->wait_token != token)
        return NIL;
    f->wait_token = NIL;
    fiber_drive(L, f, FIBER_RESUME_ERROR, error);
    return fiber_state_keyword_impl(L, f);
}

LispObject *lisp_fiber_suspend(Lisp *L, LispObject *token)
{
    FiberInfo *f = current_fiber_or_error(L);
    Machine *m = L->machine;
    assert(m != NULL && m->fiber == f);
    if (f->cancel_pending) {
        LispObject *err = f->cancel_error;
        if (err == NULL || LISP_TYPE(err) != LISP_ERROR)
            err = lisp_make_typed_error(sym_cancel_error, "fiber cancelled", NIL);
        lisp_raise(L, err);
    }
    assert(f->state == FIBER_RUNNING);
    f->wait_token = token;
    m->suspend_requested = 1;
    return NIL;
}

LispObject *lisp_fiber_current(Lisp *L)
{
    FiberInfo *f = current_fiber_or_error(L);
    return f->self;
}

LispObject *lisp_fiber_cancel(Lisp *L, LispObject *fiber, LispObject *error)
{
    FiberInfo *f = fiber_info_checked(L, fiber, "%fiber-cancel!");
    if (error == NULL || LISP_TYPE(error) != LISP_ERROR)
        lisp_raise_typed(L, sym_type_error, "%fiber-cancel!: expected an error object");
    switch (f->state) {
    case FIBER_NEW:
        f->state = FIBER_REJECTED;
        f->error = error;
        f->wait_token = NIL;
        f->cancel_pending = 1;
        f->cancel_error = error;
        if (f->machine != NULL) {
            f->machine = NULL;
        }
        break;
    case FIBER_RUNNING:
        f->cancel_pending = 1;
        f->cancel_error = error;
        break;
    case FIBER_SUSPENDED:
        f->cancel_pending = 1;
        f->cancel_error = error;
        f->wait_token = NIL;
        fiber_drive(L, f, FIBER_RESUME_ERROR, error);
        break;
    default:
        break;
    }
    return fiber_state_keyword_impl(L, f);
}

LispObject *lisp_fiber_value(LispObject *fiber)
{
    if (fiber == NULL || LISP_TYPE(fiber) != LISP_FIBER)
        return NIL;
    LispObject *v = fiber->value.fiber->value;
    return v == NULL ? NIL : v;
}

LispObject *lisp_fiber_error(LispObject *fiber)
{
    if (fiber == NULL || LISP_TYPE(fiber) != LISP_FIBER)
        return NIL;
    LispObject *v = fiber->value.fiber->error;
    return v == NULL ? NIL : v;
}

LispObject *lisp_fiber_result(LispObject *fiber)
{
    if (fiber == NULL || LISP_TYPE(fiber) != LISP_FIBER)
        return NIL;
    LispObject *v = fiber->value.fiber->result;
    return v == NULL ? NIL : v;
}

int lisp_fiber_active(Lisp *L)
{
    for (Machine *m = L->machine; m != NULL; m = m->parent) {
        if (m->fiber != NULL)
            return 1;
    }
    return 0;
}

/* ---- Special forms -------------------------------------------------------- */

static void sf_quote(Lisp *L, Machine *m, LispObject *list)
{
    LispObject *rest = lisp_cdr(list);
    if (rest == NIL)
        lisp_raise_typed(L, sym_program_error, "quote requires an argument");
    machine_set_return(m, strip_aliases_from_datum(lisp_car(rest)));
}

static void machine_qq_begin(Lisp *L, Machine *m, LispObject *expr, Environment *env, int level, Environment *rename_scope,
                             Package *rename_pkg, int in_quote)
{
    int renaming = (L->macro_expansion != NULL && rename_scope != NULL);

    if (expr == NULL || expr == NIL || LISP_TYPE(expr) != LISP_CONS) {
        if (renaming && !in_quote && should_rename_symbol(expr))
            machine_set_return(m, make_template_alias(L, expr, rename_scope, rename_pkg));
        else
            machine_set_return(m, expr);
        return;
    }

    LispObject *first = lisp_car(expr);

    if (first != NULL && LISP_TYPE(first) == LISP_SYMBOL && first == sym_unquote) {
        LispObject *rest = lisp_cdr(expr);
        if (rest == NIL)
            lisp_raise_typed(L, sym_program_error, "unquote requires an argument");
        if (level <= 1) {
            /* Evaluate the unquoted expression in place; its value bubbles to
             * the enclosing quasiquote frame (or the form's continuation). */
            machine_set_eval(m, lisp_car(rest), env, 0);
            return;
        }
        Frame *f = frame_new(m, FRAME_QQ);
        f->u.qq.phase = QQ_WRAP;
        f->u.qq.expr = expr;
        f->u.qq.env = env;
        f->u.qq.level = level;
        f->u.qq.rename_scope = rename_scope;
        f->u.qq.rename_pkg = rename_pkg;
        f->u.qq.in_quote = in_quote;
        f->u.qq.saved = sym_unquote;
        machine_qq_begin(L, m, lisp_car(rest), env, level - 1, rename_scope, rename_pkg, in_quote);
        return;
    }

    if (first != NULL && LISP_TYPE(first) == LISP_SYMBOL && first == sym_quasiquote) {
        LispObject *rest = lisp_cdr(expr);
        if (rest == NIL)
            lisp_raise_typed(L, sym_program_error, "quasiquote requires an argument");
        Frame *f = frame_new(m, FRAME_QQ);
        f->u.qq.phase = QQ_WRAP;
        f->u.qq.expr = expr;
        f->u.qq.env = env;
        f->u.qq.level = level;
        f->u.qq.rename_scope = rename_scope;
        f->u.qq.rename_pkg = rename_pkg;
        f->u.qq.in_quote = in_quote;
        f->u.qq.saved = sym_quasiquote;
        machine_qq_begin(L, m, lisp_car(rest), env, level + 1, rename_scope, rename_pkg, in_quote);
        return;
    }

    if (level > 1 && first != NULL && LISP_TYPE(first) == LISP_SYMBOL && first == sym_unquote_splicing) {
        LispObject *rest = lisp_cdr(expr);
        if (rest == NIL)
            lisp_raise_typed(L, sym_program_error, "unquote-splicing requires an argument");
        Frame *f = frame_new(m, FRAME_QQ);
        f->u.qq.phase = QQ_WRAP;
        f->u.qq.expr = expr;
        f->u.qq.env = env;
        f->u.qq.level = level;
        f->u.qq.rename_scope = rename_scope;
        f->u.qq.rename_pkg = rename_pkg;
        f->u.qq.in_quote = in_quote;
        f->u.qq.saved = sym_unquote_splicing;
        machine_qq_begin(L, m, lisp_car(rest), env, level - 1, rename_scope, rename_pkg, in_quote);
        return;
    }

    if (level == 1 && first != NULL && LISP_TYPE(first) == LISP_CONS) {
        LispObject *first_first = lisp_car(first);
        if (first_first != NULL && LISP_TYPE(first_first) == LISP_SYMBOL && first_first == sym_unquote_splicing) {
            LispObject *splice_rest = lisp_cdr(first);
            if (splice_rest == NIL)
                lisp_raise_typed(L, sym_program_error, "unquote-splicing requires an argument");
            Frame *f = frame_new(m, FRAME_QQ);
            f->u.qq.phase = QQ_SPLICE_VAL;
            f->u.qq.expr = expr;
            f->u.qq.env = env;
            f->u.qq.level = level;
            f->u.qq.rename_scope = rename_scope;
            f->u.qq.rename_pkg = rename_pkg;
            f->u.qq.in_quote = in_quote;
            f->u.qq.saved = NIL;
            machine_set_eval(m, lisp_car(splice_rest), env, 0);
            return;
        }
    }

    if (first != NULL && LISP_TYPE(first) == LISP_SYMBOL && first == sym_quote) {
        Frame *f = frame_new(m, FRAME_QQ);
        f->u.qq.phase = QQ_CDR;
        f->u.qq.expr = expr;
        f->u.qq.env = env;
        f->u.qq.level = level;
        f->u.qq.rename_scope = rename_scope;
        f->u.qq.rename_pkg = rename_pkg;
        f->u.qq.in_quote = in_quote;
        f->u.qq.saved = first;
        machine_qq_begin(L, m, lisp_cdr(expr), env, level, rename_scope, rename_pkg, 1);
        return;
    }

    /* General cons: walk car then cdr, rebuild with fresh cons cells. */
    Frame *f = frame_new(m, FRAME_QQ);
    f->u.qq.phase = QQ_CAR;
    f->u.qq.expr = expr;
    f->u.qq.env = env;
    f->u.qq.level = level;
    f->u.qq.rename_scope = rename_scope;
    f->u.qq.rename_pkg = rename_pkg;
    f->u.qq.in_quote = in_quote;
    f->u.qq.saved = NIL;
    machine_qq_begin(L, m, first, env, level, rename_scope, rename_pkg, in_quote);
}

static void sf_quasiquote(Lisp *L, Machine *m, LispObject *list)
{
    LispObject *rest = lisp_cdr(list);
    if (rest == NIL)
        lisp_raise_typed(L, sym_program_error, "quasiquote requires an argument");
    Environment *scope = (L->macro_expansion != NULL) ? current_template_scope(L) : NULL;
    Package *pkg = (L->macro_expansion != NULL) ? current_template_package(L) : NULL;
    machine_qq_begin(L, m, lisp_car(rest), m->env, 1, scope, pkg, 0);
}

static void sf_if(Lisp *L, Machine *m, LispObject *list)
{
    LispObject *args = lisp_cdr(list);
    if (args == NIL)
        lisp_raise_typed(L, sym_program_error, "if requires at least 2 arguments");

    LispObject *cond = lisp_car(args);
    LispObject *rest = lisp_cdr(args);
    if (rest == NIL)
        lisp_raise_typed(L, sym_program_error, "if requires at least 2 arguments");

    LispObject *then_expr = lisp_car(rest);
    LispObject *else_rest = lisp_cdr(rest);
    LispObject *else_expr = (else_rest != NIL) ? lisp_car(else_rest) : NIL;

    Frame *f = frame_new(m, FRAME_IF);
    f->u.if_.then_expr = then_expr;
    f->u.if_.else_expr = else_expr;
    f->u.if_.env = m->env;
    f->u.if_.tail = m->tail;
    machine_set_eval(m, cond, m->env, 0);
}

static void sf_define(Lisp *L, Machine *m, LispObject *list)
{
    LispObject *args = lisp_cdr(list);
    if (args == NIL)
        lisp_raise_typed(L, sym_program_error, "define requires 2 arguments");

    LispObject *name = lisp_car(args);
    LispObject *value_expr;

    if (LISP_TYPE(name) == LISP_CONS) {
        LispObject *fn_name = lisp_car(name);
        if (LISP_TYPE(fn_name) != LISP_SYMBOL)
            lisp_raise_typed(L, sym_type_error, "define: function name must be a symbol");
        LispObject *params = lisp_cdr(name);
        LispObject *body = lisp_cdr(args);
        if (body == NIL)
            lisp_raise_typed(L, sym_program_error, "define requires a body");
        value_expr = lisp_make_cons(sym_lambda, lisp_make_cons(params, body));
        name = fn_name;
    } else {
        if (LISP_TYPE(name) != LISP_SYMBOL)
            lisp_raise_typed(L, sym_type_error, "define requires a symbol as first argument");
        LispObject *rest = lisp_cdr(args);
        if (rest == NIL)
            lisp_raise_typed(L, sym_program_error, "define requires 2 arguments");
        value_expr = lisp_car(rest);
    }

    Frame *f = frame_new(m, FRAME_DEFINE);
    f->u.define.name = name;
    f->u.define.env = m->env;
    machine_set_eval(m, value_expr, m->env, 0);
}

static void finish_define(Lisp *L, LispObject *name, Environment *env, LispObject *value)
{
    if (LISP_TYPE(value) == LISP_LAMBDA && LISP_LAMBDA_NAME(value) == NULL)
        LISP_LAMBDA_NAME(value) = GC_strdup(LISP_SYM_VAL(name)->name);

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
            lisp_raise_typed(L, sym_package_error, msg);
        }
        lisp_package_define(pkg, LISP_SYM_VAL(name), value, doc);
    } else {
        env_define_local(env, LISP_SYM_VAL(name), value, doc);
    }
}

static void sf_set_bang(Lisp *L, Machine *m, LispObject *list)
{
    LispObject *args = lisp_cdr(list);
    if (args == NIL)
        lisp_raise_typed(L, sym_program_error, "set! requires 2 arguments");

    LispObject *name = lisp_car(args);
    if (LISP_TYPE(name) != LISP_SYMBOL)
        lisp_raise_typed(L, sym_type_error, "set! requires a symbol as first argument");

    LispObject *rest = lisp_cdr(args);
    if (rest == NIL)
        lisp_raise_typed(L, sym_program_error, "set! requires 2 arguments");

    LispObject *value_expr = lisp_car(rest);
    Frame *f = frame_new(m, FRAME_SET);
    f->u.set.name = name;
    f->u.set.env = m->env;
    machine_set_eval(m, value_expr, m->env, 0);
}

static void finish_set(Lisp *L, LispObject *name, Environment *env, LispObject *value)
{
    Symbol *sym = LISP_SYM_VAL(name);
    Binding *binding = lisp_resolve_binding(L, env, sym);
    if (binding == NULL) {
        char error[256];
        if (sym->namespace != NULL)
            snprintf(error, sizeof(error), "set!: cannot set undefined variable: %s%s%s", sym->namespace,
                     sym->namespace_private ? "::" : ":", sym->name);
        else
            snprintf(error, sizeof(error), "set!: cannot set undefined variable: %s", sym->name);
        lisp_raise_typed_data(L, sym_unbound_variable, error, name);
    }
    if (binding->owner != NULL && binding->owner->sealed) {
        char msg[256];
        snprintf(msg, sizeof(msg), "set!: package '%s' is sealed", binding->owner->name->name);
        lisp_raise_typed(L, sym_package_error, msg);
    }
    if (binding == env_lookup_local(L->env, LISP_SYM_VAL(sym_star_load_path_star))) {
        lisp_raise_typed(L, sym_program_error, "set!: *load-path* is owned by the host; use fs:add-load-path");
    }
    binding->value = value;
}

static void sf_lambda(Lisp *L, Machine *m, LispObject *list)
{
    LispObject *args = lisp_cdr(list);
    if (args == NIL)
        lisp_raise_typed(L, sym_program_error, "lambda requires at least 2 arguments");

    LispObject *params = lisp_car(args);
    LispObject *rest = lisp_cdr(args);
    if (rest == NIL)
        lisp_raise_typed(L, sym_program_error, "lambda requires a body");

    LispObject *required_params = NULL;
    LispObject *optional_params = NULL;
    LispObject *optional_defaults = NULL;
    LispObject *rest_param = NULL;
    int required_count = 0;
    int optional_count = 0;
    char *error_msg = NULL;

    if (parse_lambda_params(params, &required_params, &optional_params, &optional_defaults, &rest_param, &required_count,
                            &optional_count, &error_msg) != 0) {
        lisp_raise_typed(L, sym_program_error, error_msg);
    }

    LispObject *body = rest;
    char *docstring = NULL;
    LispObject *first_expr = lisp_car(body);
    size_t body_length = lisp_list_length(body);

    if (first_expr != NIL && LISP_TYPE(first_expr) == LISP_STRING && body_length > 1) {
        docstring = GC_strdup(LISP_STR_VAL(first_expr));
        body = lisp_cdr(body);
    }

    LispObject *lambda = lisp_make_lambda_ext(params, required_params, optional_params, optional_defaults, rest_param,
                                              required_count, optional_count, body, m->env, NULL);
    if (docstring != NULL)
        LISP_LAMBDA_DOCSTRING(lambda) = docstring;
    LISP_LAMBDA_PACKAGE(lambda) = lisp_code_package(L, m->env);
    machine_set_return(m, lambda);
}

static void sf_defmacro(Lisp *L, Machine *m, LispObject *list)
{
    LispObject *args = lisp_cdr(list);
    if (args == NIL)
        lisp_raise_typed(L, sym_program_error, "defmacro requires at least 3 arguments");

    LispObject *name = lisp_car(args);
    LispObject *params;
    LispObject *body;

    if (LISP_TYPE(name) == LISP_CONS) {
        LispObject *macro_name = lisp_car(name);
        if (LISP_TYPE(macro_name) != LISP_SYMBOL)
            lisp_raise_typed(L, sym_type_error, "defmacro: macro name must be a symbol");
        params = lisp_cdr(name);
        body = lisp_cdr(args);
        name = macro_name;
    } else {
        if (LISP_TYPE(name) != LISP_SYMBOL)
            lisp_raise_typed(L, sym_type_error, "defmacro requires a symbol as first argument");
        LispObject *rest = lisp_cdr(args);
        if (rest == NIL)
            lisp_raise_typed(L, sym_program_error, "defmacro requires parameter list");
        params = lisp_car(rest);
        body = lisp_cdr(rest);
    }

    if (body == NIL)
        lisp_raise_typed(L, sym_program_error, "defmacro requires a body");

    char *docstring = NULL;
    LispObject *first_expr = lisp_car(body);
    size_t body_length = lisp_list_length(body);

    if (first_expr != NIL && LISP_TYPE(first_expr) == LISP_STRING && body_length > 1) {
        docstring = GC_strdup(LISP_STR_VAL(first_expr));
        body = lisp_cdr(body);
    }

    Environment *env = m->env;
    LispObject *macro = lisp_make_macro(params, body, env, LISP_SYM_VAL(name)->name);
    if (docstring != NULL)
        LISP_MACRO_DOCSTRING(macro) = docstring;
    LISP_MACRO_PACKAGE(macro) = lisp_code_package(L, env);

    if (env == L->env) {
        Package *pkg = lisp_code_package(L, env);
        if (pkg != NULL && pkg->sealed) {
            char msg[256];
            snprintf(msg, sizeof(msg), "defmacro: package '%s' is sealed", pkg->name->name);
            lisp_raise_typed(L, sym_package_error, msg);
        }
        lisp_package_define(pkg, LISP_SYM_VAL(name), macro, docstring);
    } else {
        env_define_local(env, LISP_SYM_VAL(name), macro, docstring);
    }

    machine_set_return(m, macro);
}

/* ---- let / let* / named let ---------------------------------------------- */

static void machine_let_next(Lisp *L, Machine *m, Frame *f)
{
    if (f->u.let.bindings == NIL || f->u.let.bindings == NULL) {
        LispObject *body = f->u.let.body;
        Environment *new_env = f->u.let.new_env;
        int tail = f->u.let.tail;
        m->cont = f->parent;
        machine_begin_progn(L, m, body, new_env, tail);
        return;
    }
    LispObject *binding = lisp_car(f->u.let.bindings);
    if (LISP_TYPE(binding) != LISP_CONS)
        lisp_raise_typed(L, sym_type_error, "let binding must be a list");
    LispObject *name = lisp_car(binding);
    if (LISP_TYPE(name) != LISP_SYMBOL)
        lisp_raise_typed(L, sym_type_error, "let binding name must be a symbol");
    LispObject *value_list = lisp_cdr(binding);
    if (value_list == NIL)
        lisp_raise_typed(L, sym_program_error, "let binding requires a value");
    f->u.let.name = name;
    machine_set_eval(m, lisp_car(value_list), f->u.let.outer_env, 0);
}

static void sf_let(Lisp *L, Machine *m, LispObject *list)
{
    LispObject *args = lisp_cdr(list);
    if (args == NIL)
        lisp_raise_typed(L, sym_program_error, "let requires at least 2 arguments");

    LispObject *bindings = lisp_car(args);
    LispObject *body = lisp_cdr(args);
    if (body == NIL)
        lisp_raise_typed(L, sym_program_error, "let requires a body");

    if (LISP_TYPE(bindings) == LISP_SYMBOL) {
        LispObject *real_bindings = lisp_car(body);
        LispObject *real_body = lisp_cdr(body);
        if (real_body == NIL)
            lisp_raise_typed(L, sym_program_error, "named let requires a body");
        machine_named_let_begin(L, m, bindings, real_bindings, real_body);
        return;
    }

    Environment *new_env = env_create(m->env);
    Frame *f = frame_new(m, FRAME_LET);
    f->u.let.bindings = bindings;
    f->u.let.name = NIL;
    f->u.let.new_env = new_env;
    f->u.let.outer_env = m->env;
    f->u.let.body = body;
    f->u.let.tail = m->tail;
    machine_let_next(L, m, f);
}

static void machine_letstar_next(Lisp *L, Machine *m, Frame *f)
{
    if (f->u.letstar.bindings == NIL || f->u.letstar.bindings == NULL) {
        LispObject *body = f->u.letstar.body;
        Environment *new_env = f->u.letstar.new_env;
        int tail = f->u.letstar.tail;
        m->cont = f->parent;
        machine_begin_progn(L, m, body, new_env, tail);
        return;
    }
    LispObject *binding = lisp_car(f->u.letstar.bindings);
    if (LISP_TYPE(binding) != LISP_CONS)
        lisp_raise_typed(L, sym_type_error, "let* binding must be a list");
    LispObject *name = lisp_car(binding);
    if (LISP_TYPE(name) != LISP_SYMBOL)
        lisp_raise_typed(L, sym_type_error, "let* binding name must be a symbol");
    LispObject *value_list = lisp_cdr(binding);
    if (value_list == NIL)
        lisp_raise_typed(L, sym_program_error, "let* binding requires a value");
    f->u.letstar.name = name;
    machine_set_eval(m, lisp_car(value_list), f->u.letstar.new_env, 0);
}

static void sf_let_star(Lisp *L, Machine *m, LispObject *list)
{
    LispObject *args = lisp_cdr(list);
    if (args == NIL)
        lisp_raise_typed(L, sym_program_error, "let* requires at least 2 arguments");

    LispObject *bindings = lisp_car(args);
    LispObject *body = lisp_cdr(args);
    if (body == NIL)
        lisp_raise_typed(L, sym_program_error, "let* requires a body");

    Environment *new_env = env_create(m->env);
    Frame *f = frame_new(m, FRAME_LETSTAR);
    f->u.letstar.bindings = bindings;
    f->u.letstar.name = NIL;
    f->u.letstar.new_env = new_env;
    f->u.letstar.body = body;
    f->u.letstar.tail = m->tail;
    machine_letstar_next(L, m, f);
}

static void machine_named_let_next(Lisp *L, Machine *m, Frame *f)
{
    if (f->u.named_let.inits == NIL || f->u.named_let.inits == NULL) {
        LispObject *lambda = f->u.named_let.lambda;
        LispObject *args = f->u.named_let.acc;
        Environment *env = f->u.named_let.env;
        int tail = f->u.named_let.tail;
        m->cont = f->parent;
        machine_apply(L, m, lambda, args, env, tail);
        return;
    }
    LispObject *init_expr = lisp_car(f->u.named_let.inits);
    f->u.named_let.inits = lisp_cdr(f->u.named_let.inits);
    machine_set_eval(m, init_expr, f->u.named_let.env, 0);
}

static void machine_named_let_begin(Lisp *L, Machine *m, LispObject *name, LispObject *bindings, LispObject *body)
{
    LispObject *params = NIL;
    LispObject *init_exprs = NIL;
    Environment *env = m->env;

    while (bindings != NIL && bindings != NULL) {
        LispObject *binding = lisp_car(bindings);
        if (LISP_TYPE(binding) != LISP_CONS)
            lisp_raise_typed(L, sym_type_error, "named let binding must be a list");
        LispObject *param_name = lisp_car(binding);
        if (LISP_TYPE(param_name) != LISP_SYMBOL)
            lisp_raise_typed(L, sym_type_error, "named let binding name must be a symbol");
        LispObject *value_list = lisp_cdr(binding);
        if (value_list == NIL)
            lisp_raise_typed(L, sym_program_error, "named let binding requires a value");
        params = lisp_make_cons(param_name, params);
        init_exprs = lisp_make_cons(lisp_car(value_list), init_exprs);
        bindings = lisp_cdr(bindings);
    }

    params = reverse_list(params);
    init_exprs = reverse_list(init_exprs);

    int required_count = 0;
    LispObject *count_p = params;
    while (count_p != NIL && count_p != NULL) {
        required_count++;
        count_p = lisp_cdr(count_p);
    }

    Environment *closure_env = env_create(env);
    LispObject *lambda = lisp_make_lambda_ext(params, params, NIL, NIL, NULL, required_count, 0, body, closure_env,
                                              LISP_SYM_VAL(name)->name);
    LISP_LAMBDA_PACKAGE(lambda) = lisp_code_package(L, env);
    env_define(closure_env, LISP_SYM_VAL(name), lambda, NULL);

    Frame *f = frame_new(m, FRAME_NAMED_LET);
    f->u.named_let.inits = init_exprs;
    f->u.named_let.env = env;
    f->u.named_let.lambda = lambda;
    f->u.named_let.acc = NIL;
    f->u.named_let.acc_tail = NULL;
    f->u.named_let.tail = m->tail;
    machine_named_let_next(L, m, f);
}

/* ---- progn / do / cond / case / and / or --------------------------------- */

static void sf_progn(Lisp *L, Machine *m, LispObject *list)
{
    machine_begin_progn(L, m, lisp_cdr(list), m->env, m->tail);
}

static void machine_do_next_init(Lisp *L, Machine *m, Frame *f)
{
    while (f->u.do_.cursor != NIL && f->u.do_.cursor != NULL) {
        LispObject *binding = lisp_car(f->u.do_.cursor);
        if (LISP_TYPE(binding) != LISP_CONS)
            lisp_raise_typed(L, sym_type_error, "do binding must be a list");
        LispObject *name = lisp_car(binding);
        if (LISP_TYPE(name) != LISP_SYMBOL)
            lisp_raise_typed(L, sym_type_error, "do binding name must be a symbol");
        LispObject *init_list = lisp_cdr(binding);
        if (init_list == NIL)
            lisp_raise_typed(L, sym_program_error, "do binding requires an initial value");
        LispObject *init_val = lisp_car(init_list);
        f->u.do_.name = name;
        machine_set_eval(m, init_val, f->u.do_.outer_env, 0);
        return;
    }
    f->u.do_.phase = DO_TEST;
    machine_set_eval(m, f->u.do_.test_expr, f->u.do_.loop_env, 0);
}

static void machine_do_next_body(Lisp *L, Machine *m, Frame *f)
{
    while (f->u.do_.body_cursor != NIL && f->u.do_.body_cursor != NULL) {
        LispObject *expr = lisp_car(f->u.do_.body_cursor);
        f->u.do_.body_cursor = lisp_cdr(f->u.do_.body_cursor);
        machine_set_eval(m, expr, f->u.do_.loop_env, 0);
        return;
    }
    f->u.do_.phase = DO_STEP;
    f->u.do_.cursor = f->u.do_.bindings;
    machine_do_next_step(L, m, f);
}

static void machine_do_next_step(Lisp *L, Machine *m, Frame *f)
{
    while (f->u.do_.cursor != NIL && f->u.do_.cursor != NULL) {
        LispObject *binding = lisp_car(f->u.do_.cursor);
        LispObject *init_list = lisp_cdr(binding);
        LispObject *step_list = lisp_cdr(init_list);
        if (step_list != NIL) {
            f->u.do_.name = lisp_car(binding);
            machine_set_eval(m, lisp_car(step_list), f->u.do_.loop_env, 0);
            return;
        }
        f->u.do_.cursor = lisp_cdr(f->u.do_.cursor);
    }
    f->u.do_.phase = DO_TEST;
    machine_set_eval(m, f->u.do_.test_expr, f->u.do_.loop_env, 0);
}

static void sf_do(Lisp *L, Machine *m, LispObject *list)
{
    LispObject *args = lisp_cdr(list);
    if (args == NIL)
        lisp_raise_typed(L, sym_program_error, "do requires at least 2 arguments");

    LispObject *bindings = lisp_car(args);
    LispObject *rest = lisp_cdr(args);
    if (rest == NIL)
        lisp_raise_typed(L, sym_program_error, "do requires a test clause");

    LispObject *test_clause = lisp_car(rest);
    LispObject *body_exprs = lisp_cdr(rest);
    if (LISP_TYPE(test_clause) != LISP_CONS)
        lisp_raise_typed(L, sym_type_error, "do test clause must be a list");

    LispObject *test_expr = lisp_car(test_clause);
    LispObject *result_rest = lisp_cdr(test_clause);
    Environment *loop_env = env_create(m->env);

    Frame *f = frame_new(m, FRAME_DO);
    f->u.do_.phase = DO_INIT;
    f->u.do_.bindings = bindings;
    f->u.do_.test_expr = test_expr;
    f->u.do_.result_rest = result_rest;
    f->u.do_.body_exprs = body_exprs;
    f->u.do_.loop_env = loop_env;
    f->u.do_.outer_env = m->env;
    f->u.do_.cursor = bindings;
    f->u.do_.body_cursor = NIL;
    f->u.do_.name = NIL;
    machine_do_next_init(L, m, f);
}

static void machine_cond_next(Lisp *L, Machine *m, LispObject *clauses, Environment *env, int tail)
{
    while (clauses != NIL && clauses != NULL) {
        LispObject *clause = lisp_car(clauses);
        if (LISP_TYPE(clause) != LISP_CONS)
            lisp_raise_typed(L, sym_type_error, "cond clause must be a list");
        LispObject *test = lisp_car(clause);
        LispObject *result = lisp_cdr(clause);
        if (LISP_TYPE(test) == LISP_SYMBOL && test == sym_else) {
            if (result != NIL && result != NULL)
                machine_begin_progn(L, m, result, env, tail);
            else
                machine_set_return(m, NIL);
            return;
        }
        Frame *f = frame_new(m, FRAME_COND);
        f->u.cond_.clauses = clauses;
        f->u.cond_.result = result;
        f->u.cond_.env = env;
        f->u.cond_.tail = tail;
        machine_set_eval(m, test, env, 0);
        return;
    }
    machine_set_return(m, NIL);
}

static void sf_cond(Lisp *L, Machine *m, LispObject *list)
{
    machine_cond_next(L, m, lisp_cdr(list), m->env, m->tail);
}

static void machine_case_select(Lisp *L, Machine *m, LispObject *key, LispObject *clauses, Environment *env, int tail)
{
    while (clauses != NIL && clauses != NULL) {
        LispObject *clause = lisp_car(clauses);
        if (LISP_TYPE(clause) != LISP_CONS)
            lisp_raise_typed(L, sym_type_error, "case clause must be a list");
        LispObject *values = lisp_car(clause);
        LispObject *result = lisp_cdr(clause);
        if (LISP_TYPE(values) == LISP_SYMBOL && values == sym_else) {
            if (result != NIL && result != NULL)
                machine_begin_progn(L, m, result, env, tail);
            else
                machine_set_return(m, NIL);
            return;
        }
        if (LISP_TYPE(values) == LISP_CONS) {
            LispObject *val_list = values;
            while (val_list != NIL && val_list != NULL) {
                LispObject *val = lisp_car(val_list);
                if (LISP_TYPE(val) == LISP_CONS)
                    lisp_raise_typed(L, sym_program_error, "case value must not be a list");
                if (case_value_equal(key, val)) {
                    if (result != NIL && result != NULL)
                        machine_begin_progn(L, m, result, env, tail);
                    else
                        machine_set_return(m, NIL);
                    return;
                }
                val_list = lisp_cdr(val_list);
            }
        }
        clauses = lisp_cdr(clauses);
    }
    machine_set_return(m, NIL);
}

static void sf_case(Lisp *L, Machine *m, LispObject *list)
{
    LispObject *args = lisp_cdr(list);
    if (args == NIL)
        lisp_raise_typed(L, sym_program_error, "case requires at least 1 argument");
    LispObject *key_expr = lisp_car(args);
    LispObject *clauses = lisp_cdr(args);
    Frame *f = frame_new(m, FRAME_CASE);
    f->u.case_.clauses = clauses;
    f->u.case_.env = m->env;
    f->u.case_.tail = m->tail;
    machine_set_eval(m, key_expr, m->env, 0);
}

static void sf_and(Lisp *L, Machine *m, LispObject *list)
{
    LispObject *args = lisp_cdr(list);
    if (args == NIL) {
        machine_set_return(m, LISP_TRUE);
        return;
    }
    LispObject *first = lisp_car(args);
    LispObject *rest = lisp_cdr(args);
    if (rest == NIL) {
        machine_set_eval(m, first, m->env, m->tail);
        return;
    }
    Frame *f = frame_new(m, FRAME_AND);
    f->u.logic.forms = rest;
    f->u.logic.env = m->env;
    f->u.logic.tail = m->tail;
    machine_set_eval(m, first, m->env, 0);
}

static void sf_or(Lisp *L, Machine *m, LispObject *list)
{
    LispObject *args = lisp_cdr(list);
    if (args == NIL) {
        machine_set_return(m, NIL);
        return;
    }
    LispObject *first = lisp_car(args);
    LispObject *rest = lisp_cdr(args);
    if (rest == NIL) {
        machine_set_eval(m, first, m->env, m->tail);
        return;
    }
    Frame *f = frame_new(m, FRAME_OR);
    f->u.logic.forms = rest;
    f->u.logic.env = m->env;
    f->u.logic.tail = m->tail;
    machine_set_eval(m, first, m->env, 0);
}

static void sf_condition_case(Lisp *L, Machine *m, LispObject *list)
{
    LispObject *args = lisp_cdr(list);
    if (args == NIL)
        lisp_raise_typed(L, sym_program_error, "condition-case requires at least 3 arguments");

    LispObject *var = lisp_car(args);
    if (var != NIL && LISP_TYPE(var) != LISP_SYMBOL)
        lisp_raise_typed(L, sym_type_error, "condition-case: VAR must be a symbol or nil");

    LispObject *rest = lisp_cdr(args);
    if (rest == NIL)
        lisp_raise_typed(L, sym_program_error, "condition-case: missing body");

    LispObject *bodyform = lisp_car(rest);
    LispObject *handlers = lisp_cdr(rest);

    for (LispObject *h = handlers; h != NIL && LISP_TYPE(h) == LISP_CONS; h = lisp_cdr(h)) {
        LispObject *handler = lisp_car(h);
        if (handler == NIL || LISP_TYPE(handler) != LISP_CONS)
            lisp_raise_typed(L, sym_type_error, "condition-case: handler must be a list");
        LispObject *handler_type = lisp_car(handler);
        if (handler_type == NIL || LISP_TYPE(handler_type) != LISP_SYMBOL)
            lisp_raise_typed(L, sym_type_error, "condition-case: handler type must be a symbol");
    }

    Frame *f = frame_new(m, FRAME_CC);
    f->u.cc.var = var;
    f->u.cc.handlers = handlers;
    f->u.cc.env = m->env;
    f->u.cc.tail = m->tail;
    machine_set_eval(m, bodyform, m->env, 0);
}

static void sf_unwind_protect(Lisp *L, Machine *m, LispObject *list)
{
    LispObject *args = lisp_cdr(list);
    if (args == NIL)
        lisp_raise_typed(L, sym_program_error, "unwind-protect requires at least 1 argument");

    LispObject *bodyform = lisp_car(args);
    LispObject *cleanup_forms = lisp_cdr(args);

    Frame *f = frame_new(m, FRAME_UW);
    f->u.uw.phase = UW_BODY;
    f->u.uw.cleanup_forms = cleanup_forms;
    f->u.uw.env = m->env;
    f->u.uw.saved = NIL;
    machine_set_eval(m, bodyform, m->env, 0);
}

/* ---- Macro expansion (synchronous island in v1) -------------------------- */

static LispObject *expand_macro(Lisp *L, LispObject *macro, LispObject *args, Environment *env)
{
    (void)env; /* macros use their own closure environment */
    Environment *new_env = env_create(LISP_MACRO_CLOSURE(macro));
    if (LISP_MACRO_PACKAGE(macro) != NULL)
        new_env->package = LISP_MACRO_PACKAGE(macro);

    LispObject *params = LISP_MACRO_PARAMS(macro);
    LispObject *arg_list = args;

    while (params != NIL && params != NULL) {
        if (LISP_TYPE(params) == LISP_SYMBOL) {
            env_define(new_env, LISP_SYM_VAL(params), arg_list, NULL);
            arg_list = NIL;
            break;
        }
        if (LISP_TYPE(params) != LISP_CONS)
            lisp_raise_typed(L, sym_program_error, "Invalid macro parameter list");
        LispObject *param = lisp_car(params);
        if (LISP_TYPE(param) != LISP_SYMBOL)
            lisp_raise_typed(L, sym_type_error, "Macro parameter must be a symbol");
        if (arg_list == NIL)
            lisp_raise_typed(L, sym_program_error, "Too few arguments to macro");
        LispObject *arg = lisp_car(arg_list);
        env_define(new_env, LISP_SYM_VAL(param), arg, NULL);
        params = lisp_cdr(params);
        arg_list = lisp_cdr(arg_list);
    }

    if (arg_list != NIL)
        lisp_raise_typed(L, sym_program_error, "Too many arguments to macro");

    MacroExpansion ctx;
    ctx.parent = (MacroExpansion *)L->macro_expansion;
    ctx.renames = NULL;
    L->macro_expansion = &ctx;

    const char *macro_name = LISP_MACRO_NAME(macro) ? LISP_MACRO_NAME(macro) : "macro";
    push_call_frame_context(L, macro_name, LISP_MACRO_CLOSURE(macro), LISP_MACRO_PACKAGE(macro));

    LispObject *result = machine_run_progn(L, LISP_MACRO_BODY(macro), new_env, 0);

    pop_call_frame(L);
    L->macro_expansion = ctx.parent;
    return result;
}

/* ---- Return dispatch ------------------------------------------------------ */

static void machine_return(Lisp *L, Machine *m)
{
    Frame *f = m->cont;
    LispObject *v = m->value;

    switch (f->kind) {
    case FRAME_SEQ:
    {
        LispObject *forms = f->u.seq.forms;
        LispObject *first = lisp_car(forms);
        LispObject *rest = lisp_cdr(forms);
        if (rest == NIL || rest == NULL) {
            m->cont = f->parent;
            machine_set_eval(m, first, f->u.seq.env, f->u.seq.tail);
        } else {
            f->u.seq.forms = rest;
            machine_set_eval(m, first, f->u.seq.env, 0);
        }
        return;
    }
    case FRAME_ARGS:
    {
        if (f->u.args.phase == ARGS_OP) {
            LispObject *func = v;
            LispObject *args = f->u.args.args;
            Environment *env = f->u.args.env;
            int tail = f->u.args.tail;
            m->cont = f->parent;
            machine_begin_call(L, m, func, args, env, tail);
            return;
        }
        LispObject *func = f->u.args.func;
        LispObject *args = f->u.args.args;
        LispObject *acc = f->u.args.acc;
        LispObject *acc_tail = f->u.args.acc_tail;
        Environment *env = f->u.args.env;
        int tail = f->u.args.tail;
        m->cont = f->parent;
        LispObject *node = lisp_make_cons(v, NIL);
        if (acc == NIL) {
            acc = node;
            acc_tail = node;
        } else {
            LISP_CDR(acc_tail) = node;
            acc_tail = node;
        }
        if (lisp_object_has_alias(v))
            lisp_mark_cons_chain(acc);
        machine_eval_args(L, m, func, args, acc, acc_tail, env, tail);
        return;
    }
    case FRAME_IF:
    {
        LispObject *expr = lisp_is_truthy(v) ? f->u.if_.then_expr : f->u.if_.else_expr;
        Environment *env = f->u.if_.env;
        int tail = f->u.if_.tail;
        m->cont = f->parent;
        machine_set_eval(m, expr, env, tail);
        return;
    }
    case FRAME_DEFINE:
    {
        LispObject *name = f->u.define.name;
        Environment *env = f->u.define.env;
        m->cont = f->parent;
        finish_define(L, name, env, v);
        /* value v is already in m->value; deliver it to the parent */
        return;
    }
    case FRAME_SET:
    {
        LispObject *name = f->u.set.name;
        Environment *env = f->u.set.env;
        m->cont = f->parent;
        finish_set(L, name, env, v);
        return;
    }
    case FRAME_LET:
    {
        LispObject *name = f->u.let.name;
        env_define(f->u.let.new_env, LISP_SYM_VAL(name), v, NULL);
        f->u.let.bindings = lisp_cdr(f->u.let.bindings);
        machine_let_next(L, m, f);
        return;
    }
    case FRAME_LETSTAR:
    {
        LispObject *name = f->u.letstar.name;
        env_define(f->u.letstar.new_env, LISP_SYM_VAL(name), v, NULL);
        f->u.letstar.bindings = lisp_cdr(f->u.letstar.bindings);
        machine_letstar_next(L, m, f);
        return;
    }
    case FRAME_NAMED_LET:
    {
        LispObject *node = lisp_make_cons(v, NIL);
        if (f->u.named_let.acc == NIL) {
            f->u.named_let.acc = node;
            f->u.named_let.acc_tail = node;
        } else {
            LISP_CDR(f->u.named_let.acc_tail) = node;
            f->u.named_let.acc_tail = node;
        }
        if (lisp_object_has_alias(v))
            lisp_mark_cons_chain(f->u.named_let.acc);
        machine_named_let_next(L, m, f);
        return;
    }
    case FRAME_DO:
    {
        DoPhase phase = f->u.do_.phase;
        if (phase == DO_INIT) {
            env_define(f->u.do_.loop_env, LISP_SYM_VAL(f->u.do_.name), v, NULL);
            f->u.do_.cursor = lisp_cdr(f->u.do_.cursor);
            machine_do_next_init(L, m, f);
            return;
        }
        if (phase == DO_TEST) {
            if (lisp_is_truthy(v)) {
                f->u.do_.phase = DO_RESULT;
                if (f->u.do_.result_rest == NIL || f->u.do_.result_rest == NULL) {
                    m->cont = f->parent;
                    machine_set_return(m, NIL);
                } else {
                    machine_begin_progn(L, m, f->u.do_.result_rest, f->u.do_.loop_env, 0);
                }
            } else {
                f->u.do_.phase = DO_BODY;
                f->u.do_.body_cursor = f->u.do_.body_exprs;
                machine_do_next_body(L, m, f);
            }
            return;
        }
        if (phase == DO_BODY) {
            machine_do_next_body(L, m, f);
            return;
        }
        if (phase == DO_STEP) {
            env_set(f->u.do_.loop_env, LISP_SYM_VAL(f->u.do_.name), v);
            f->u.do_.cursor = lisp_cdr(f->u.do_.cursor);
            machine_do_next_step(L, m, f);
            return;
        }
        /* DO_RESULT: result progn finished; deliver its value to the parent */
        m->cont = f->parent;
        return;
    }
    case FRAME_COND:
    {
        LispObject *clauses = f->u.cond_.clauses;
        LispObject *result = f->u.cond_.result;
        Environment *env = f->u.cond_.env;
        int tail = f->u.cond_.tail;
        m->cont = f->parent;
        if (lisp_is_truthy(v)) {
            if (result != NIL && result != NULL)
                machine_begin_progn(L, m, result, env, tail);
            else
                machine_set_return(m, v);
        } else {
            machine_cond_next(L, m, lisp_cdr(clauses), env, tail);
        }
        return;
    }
    case FRAME_CASE:
    {
        LispObject *clauses = f->u.case_.clauses;
        Environment *env = f->u.case_.env;
        int tail = f->u.case_.tail;
        m->cont = f->parent;
        machine_case_select(L, m, v, clauses, env, tail);
        return;
    }
    case FRAME_AND:
    case FRAME_OR:
    {
        int is_and = (f->kind == FRAME_AND);
        int short_circuit = is_and ? !lisp_is_truthy(v) : lisp_is_truthy(v);
        if (short_circuit) {
            m->cont = f->parent;
            machine_set_return(m, v);
            return;
        }
        LispObject *forms = f->u.logic.forms;
        LispObject *first = lisp_car(forms);
        LispObject *rest = lisp_cdr(forms);
        if (rest == NIL || rest == NULL) {
            m->cont = f->parent;
            machine_set_eval(m, first, f->u.logic.env, f->u.logic.tail);
        } else {
            f->u.logic.forms = rest;
            machine_set_eval(m, first, f->u.logic.env, 0);
        }
        return;
    }
    case FRAME_QQ:
    {
        QqPhase phase = f->u.qq.phase;
        if (phase == QQ_CAR) {
            f->u.qq.saved = v;
            f->u.qq.phase = QQ_CDR;
            machine_qq_begin(L, m, lisp_cdr(f->u.qq.expr), f->u.qq.env, f->u.qq.level, f->u.qq.rename_scope,
                             f->u.qq.rename_pkg, f->u.qq.in_quote);
            return;
        }
        if (phase == QQ_CDR) {
            LispObject *result = lisp_make_cons(f->u.qq.saved, v);
            m->cont = f->parent;
            machine_set_return(m, result);
            return;
        }
        if (phase == QQ_WRAP) {
            LispObject *result = lisp_make_cons(f->u.qq.saved, lisp_make_cons(v, NIL));
            m->cont = f->parent;
            machine_set_return(m, result);
            return;
        }
        if (phase == QQ_SPLICE_VAL) {
            f->u.qq.saved = v;
            f->u.qq.phase = QQ_SPLICE_REST;
            machine_qq_begin(L, m, lisp_cdr(f->u.qq.expr), f->u.qq.env, f->u.qq.level, f->u.qq.rename_scope,
                             f->u.qq.rename_pkg, f->u.qq.in_quote);
            return;
        }
        /* QQ_SPLICE_REST: v is the rest result; splice saved ahead of it. */
        LispObject *reversed = NIL;
        LispObject *current = f->u.qq.saved;
        while (current != NIL && current != NULL && LISP_TYPE(current) == LISP_CONS) {
            reversed = lisp_make_cons(lisp_car(current), reversed);
            current = lisp_cdr(current);
        }
        LispObject *result = v;
        while (reversed != NIL && reversed != NULL && LISP_TYPE(reversed) == LISP_CONS) {
            result = lisp_make_cons(lisp_car(reversed), result);
            reversed = lisp_cdr(reversed);
        }
        m->cont = f->parent;
        machine_set_return(m, result);
        return;
    }
    case FRAME_CALL:
    {
        if (f->u.call.phase == CALL_DEFAULT) {
            env_define(f->u.call.env, LISP_SYM_VAL(f->u.call.param_sym), v, NULL);
            f->u.call.opt_params = lisp_cdr(f->u.call.opt_params);
            if (f->u.call.opt_defaults != NIL && f->u.call.opt_defaults != NULL)
                f->u.call.opt_defaults = lisp_cdr(f->u.call.opt_defaults);
            f->u.call.phase = CALL_BIND;
            machine_call_continue_bind(L, m, f);
            return;
        }
        assert(f->u.call.phase == CALL_BODY);
        assert(L->call_stack != NULL);
        assert(L->call_stack->parent == f->u.call.prev_call_stack);
        pop_call_frame(L);
        m->cont = f->parent;
        return;
    }
    case FRAME_CC:
    {
        m->cont = f->parent;
        return;
    }
    case FRAME_UW:
    {
        if (f->u.uw.phase == UW_BODY) {
            if (f->u.uw.cleanup_forms != NIL && f->u.uw.cleanup_forms != NULL) {
                f->u.uw.phase = UW_CLEANUP_NORMAL;
                f->u.uw.saved = v;
                machine_begin_progn(L, m, f->u.uw.cleanup_forms, f->u.uw.env, 0);
                return;
            }
            m->cont = f->parent;
            return;
        }
        if (f->u.uw.phase == UW_CLEANUP_NORMAL) {
            LispObject *saved = f->u.uw.saved;
            m->cont = f->parent;
            machine_set_return(m, saved);
            return;
        }
        /* UW_CLEANUP_ERROR: cleanup finished normally; resume unwinding the
         * error that was pending when the cleanup started. */
        LispObject *saved = f->u.uw.saved;
        m->cont = f->parent;
        machine_resume_unwind(L, m, saved);
        return;
    }
    case FRAME_PROMPT:
    {
        FiberInfo *fiber = f->u.prompt.fiber;
        fiber->state = FIBER_FULFILLED;
        fiber->value = v;
        fiber->wait_token = NIL;
        m->cont = f->parent;
        machine_set_return(m, v);
        return;
    }
    case FRAME_ITER:
    {
        IterKind kind = f->u.iter.kind;
        if (kind == ITER_MAP) {
            iter_append(L, f, v);
        } else if (kind == ITER_FILTER) {
            if (v != NIL && !(LISP_TYPE(v) == LISP_BOOLEAN && LISP_BOOL_VAL(v) == 0))
                iter_append(L, f, f->u.iter.item);
        }
        LispObject *next = lisp_cdr(f->u.iter.cursor);
        if (next != NIL && next != NULL && LISP_TYPE(next) != LISP_CONS)
            iter_list_error(L, kind);
        if (next == NIL || next == NULL) {
            m->cont = f->parent;
            machine_set_return(m, (kind == ITER_FOREACH) ? NIL : f->u.iter.acc);
            return;
        }
        f->u.iter.cursor = next;
        f->u.iter.item = lisp_car(next);
        machine_apply(L, m, f->u.iter.func, lisp_make_cons(f->u.iter.item, NIL), f->u.iter.env, 0);
        return;
    }
    }
}

/* ---- Dispatch ------------------------------------------------------------- */

static void machine_dispatch_cons(Lisp *L, Machine *m)
{
    LispObject *list = m->expr;
    LispObject *first = lisp_car(list);
    if (first == NULL)
        lisp_raise_typed(L, sym_program_error, "Empty list in function position");

    if (LISP_TYPE(first) == LISP_SYMBOL) {
        if (first == sym_quote) {
            sf_quote(L, m, list);
            return;
        }
        if (first == sym_quasiquote) {
            sf_quasiquote(L, m, list);
            return;
        }
        if (first == sym_if) {
            sf_if(L, m, list);
            return;
        }
        if (first == sym_define) {
            sf_define(L, m, list);
            return;
        }
        if (first == sym_set) {
            sf_set_bang(L, m, list);
            return;
        }
        if (first == sym_lambda) {
            sf_lambda(L, m, list);
            return;
        }
        if (first == sym_defmacro) {
            sf_defmacro(L, m, list);
            return;
        }
        if (first == sym_let) {
            sf_let(L, m, list);
            return;
        }
        if (first == sym_let_star) {
            sf_let_star(L, m, list);
            return;
        }
        if (first == sym_progn) {
            sf_progn(L, m, list);
            return;
        }
        if (first == sym_do) {
            sf_do(L, m, list);
            return;
        }
        if (first == sym_cond) {
            sf_cond(L, m, list);
            return;
        }
        if (first == sym_case) {
            sf_case(L, m, list);
            return;
        }
        if (first == sym_and) {
            sf_and(L, m, list);
            return;
        }
        if (first == sym_or) {
            sf_or(L, m, list);
            return;
        }
        if (first == sym_condition_case) {
            sf_condition_case(L, m, list);
            return;
        }
        if (first == sym_unwind_protect) {
            sf_unwind_protect(L, m, list);
            return;
        }
    }

    /* Function application. Evaluate the operator: atoms resolve inline. */
    LispObject *args = lisp_cdr(list);
    lisp_check_interrupt(L);
    LispObject *func = NIL;
    if (machine_try_eval_atomic(L, first, m->env, &func)) {
        machine_begin_call(L, m, func, args, m->env, m->tail);
        return;
    }
    Frame *f = frame_new(m, FRAME_ARGS);
    f->u.args.phase = ARGS_OP;
    f->u.args.func = NULL;
    f->u.args.args = args;
    f->u.args.acc = NIL;
    f->u.args.acc_tail = NULL;
    f->u.args.env = m->env;
    f->u.args.tail = m->tail;
    machine_set_eval(m, first, m->env, 0);
}

/* ---- Public C API --------------------------------------------------------- */

LispObject *lisp_eval(Lisp *L, LispObject *expr, Environment *env)
{
    return machine_run_eval(L, expr, env, 1);
}

LispObject *lisp_apply(Lisp *L, LispObject *func, LispObject *args, Environment *env)
{
    if (func == NULL || func == NIL)
        return lisp_raise_typed(L, sym_type_error, "lisp_apply: nil is not a function");
    if (LISP_TYPE(func) != LISP_BUILTIN && LISP_TYPE(func) != LISP_LAMBDA)
        return lisp_raise_typed(L, sym_type_error, "lisp_apply: not a function");
    return machine_run_apply(L, func, args, env);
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
    return lisp_apply(L, func, lisp_make_cons(arg1, lisp_make_cons(arg2, lisp_make_cons(arg3, NIL))), env);
}
