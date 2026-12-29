#include "builtins_internal.h"
#include "ditty_version.h"
#include <gc.h>
#include <pcre2.h>

/* Assign docstrings to special form symbols from the generated doc table.
 * Special forms are syntax, not package bindings, so their docs stay on the
 * pre-interned symbols. */
#define SET_SF_DOC(c_name, lisp_name, ...)                \
    do {                                                  \
        const char *_d = lookup_builtin_doc(lisp_name);   \
        if (_d)                                           \
            LISP_SYM_VAL(c_name)->docstring = (char *)_d; \
    } while (0);

/* DITTY_VERSION, DITTY_VERSION_MAJOR/MINOR/PATCH come from
 * ditty_version.h (regenerated each build from git state). */
#ifndef DITTY_VERSION
#define DITTY_VERSION "unknown"
#endif

/* Create ditty-version alist with version information.
 * Called during initialization to define the ditty-version variable.
 */
static LispObject *create_ditty_version_alist(Lisp *L)
{
    /* Build association list using tail-pointer pattern */
    LispObject *result = NIL;
    LispObject *tail = NULL;

    /* Helper macro to add key-value pairs */
#define ADD_VERSION_PAIR(key_name, value_expr)            \
    do {                                                  \
        LispObject *key = lisp_make_symbol(L, key_name);  \
        LispObject *value = (value_expr);                 \
        LispObject *pair = lisp_make_cons(key, value);    \
        LispObject *new_cons = lisp_make_cons(pair, NIL); \
        if (result == NIL) {                              \
            result = new_cons;                            \
            tail = new_cons;                              \
        } else {                                          \
            LISP_CDR(tail) = new_cons;                    \
            tail = new_cons;                              \
        }                                                 \
    } while (0)

    /* Version information */
    ADD_VERSION_PAIR("version", lisp_make_string(DITTY_VERSION));
    ADD_VERSION_PAIR("major", lisp_make_integer(DITTY_VERSION_MAJOR));
    ADD_VERSION_PAIR("minor", lisp_make_integer(DITTY_VERSION_MINOR));
    ADD_VERSION_PAIR("patch", lisp_make_integer(DITTY_VERSION_PATCH));

    /* Library versions (runtime queries) */
    unsigned gc_v = GC_get_version();
    char gc_buf[32];
    snprintf(gc_buf, sizeof(gc_buf), "%u.%u.%u", gc_v >> 16, (gc_v >> 8) & 0xff, gc_v & 0xff);
    ADD_VERSION_PAIR("bdw-gc", lisp_make_string(gc_buf));

    char pcre2_buf[64];
    pcre2_config(PCRE2_CONFIG_VERSION, pcre2_buf);
    char *sp = strchr(pcre2_buf, ' ');
    if (sp)
        *sp = '\0';
    ADD_VERSION_PAIR("pcre2", lisp_make_string(pcre2_buf));

#ifdef NACRE_VERSION
    ADD_VERSION_PAIR("nacre", lisp_make_string(NACRE_VERSION));
#endif

#undef ADD_VERSION_PAIR

    return result;
}

void register_builtins(Lisp *L, Environment *env)
{
    register_arithmetic_builtins(L, env);
    register_math_builtins(L, env);
    register_comparison_builtins(L, env);
    register_strings_builtins(L, env);
    register_characters_builtins(L, env);
    register_lists_builtins(L, env);
    register_vectors_builtins(L, env);
    register_bytevectors_builtins(L, env);
    register_hash_tables_builtins(L, env);
    register_regex_builtins(L, env);
    register_file_io_builtins(L, env);
    register_string_ports_builtins(L, env);
    register_type_predicates_builtins(L, env);
    register_symbols_builtins(L, env);
    register_functions_builtins(L, env);
    register_printing_builtins(L, env);
    register_errors_builtins(L, env);
    register_packages_builtins(L, env);
    register_filesystem_builtins(L, env);
    register_time_profiling_builtins(L, env);
    register_terminal_builtins(L, env);

    /* Assign docstrings to special form symbols */
    SPECIAL_FORMS(SET_SF_DOC)
#undef SET_SF_DOC

    /* Define version information variable */
    env_define(env, LISP_SYM_VAL(lisp_intern(L, "ditty-version")),
               create_ditty_version_alist(L), pkg_core);
}

/* ========================================================================== */
/* Completion API for REPL and eval mode                                       */
/* ========================================================================== */

/*
 * Check if a value is callable (function, macro, special form, builtin).
 */
static int is_callable(LispObject *value)
{
    if (!value)
        return 0;

    switch (LISP_TYPE(value)) {
    case LISP_BUILTIN:
    case LISP_LAMBDA:
    case LISP_MACRO:
        return 1;
    default:
        return 0;
    }
}

/*
 * Case-insensitive prefix match.
 */
static int prefix_match(const char *str, const char *prefix)
{
    while (*prefix) {
        if (tolower((unsigned char)*str) != tolower((unsigned char)*prefix))
            return 0;
        str++;
        prefix++;
    }
    return 1;
}

typedef struct CompletionState
{
    char **results;
    char **seen;
    int count;
    int seen_count;
    int capacity;
    const char *prefix;
    LispCompleteContext ctx;
} CompletionState;

static int completion_add(CompletionState *st, const char *name, int callable)
{
    if (name == NULL || !prefix_match(name, st->prefix))
        return 0;
    for (int i = 0; i < st->seen_count; i++) {
        if (strcmp(st->seen[i], name) == 0)
            return 0;
    }
    if (st->ctx == LISP_COMPLETE_CALLABLE && !callable)
        return 0;
    if (st->ctx == LISP_COMPLETE_VARIABLE && callable)
        return 0;

    if (st->count >= st->capacity - 1) {
        int new_capacity = st->capacity * 2;
        char **new_results = realloc(st->results, new_capacity * sizeof(char *));
        if (!new_results)
            return -1;
        st->results = new_results;
        char **new_seen = realloc(st->seen, new_capacity * sizeof(char *));
        if (!new_seen)
            return -1;
        st->seen = new_seen;
        st->capacity = new_capacity;
    }
    st->results[st->count] = strdup(name);
    if (!st->results[st->count])
        return -1;
    st->seen[st->seen_count++] = st->results[st->count];
    st->count++;
    return 0;
}

static int completion_add_bindings(CompletionState *st, Environment *table, Package *export_filter,
                                   Lisp *L)
{
    if (table == NULL)
        return 0;
    ENV_FOR_EACH_BINDING(table, b)
    {
        if (b->symbol->base != NULL || b->symbol->uninterned)
            continue;
        if (export_filter != NULL &&
            !lisp_package_is_exported(L, export_filter, b->symbol))
            continue;
        if (completion_add(st, b->symbol->name, is_callable(b->value)) != 0)
            return -1;
    }
    return 0;
}

/*
 * Get completion candidates from the current lexical and package scope.
 */
char **lisp_get_completions(Environment *env, const char *prefix, LispCompleteContext ctx)
{
    if (!env || !prefix)
        return NULL;

    CompletionState st;
    memset(&st, 0, sizeof(st));
    st.capacity = 64;
    st.prefix = prefix;
    st.ctx = ctx;
    st.results = malloc(st.capacity * sizeof(char *));
    st.seen = malloc(st.capacity * sizeof(char *));
    if (!st.results || !st.seen) {
        free(st.results);
        free(st.seen);
        return NULL;
    }

    Lisp *L = env->L;
    /* Local variables (including root dynamic specials). */
    for (Environment *e = env; e != NULL; e = e->parent) {
        for (size_t i = 0; i < e->bucket_count; i++) {
            for (Binding *b = e->buckets[i]; b != NULL; b = b->next) {
                if (b->symbol->base != NULL || b->symbol->uninterned)
                    continue;
                if (completion_add(&st, b->symbol->name, is_callable(b->value)) != 0)
                    goto fail;
            }
        }
    }

    if (L != NULL) {
        Package *pkg = lisp_code_package(L, env);
        if (pkg != NULL) {
            if (completion_add_bindings(&st, pkg->bindings, NULL, L) != 0)
                goto fail;
            for (LispObject *u = pkg->uses; u != NIL && u != NULL && LISP_TYPE(u) == LISP_CONS;
                 u = lisp_cdr(u)) {
                LispObject *name_obj = lisp_car(u);
                if (name_obj == NULL || LISP_TYPE(name_obj) != LISP_SYMBOL)
                    continue;
                Package *used = lisp_package_find_symbol(L, LISP_SYM_VAL(name_obj));
                if (used == NULL || used == pkg)
                    continue;
                if (completion_add_bindings(&st, used->bindings, used, L) != 0)
                    goto fail;
            }
        }
        Package *core = lisp_core_package(L);
        if (core != NULL && core != pkg) {
            if (completion_add_bindings(&st, core->bindings, NULL, L) != 0)
                goto fail;
        }
    }

    /* Special forms (syntax keywords, not bindings). */
    for (int i = 0; lisp_special_forms[i]; i++) {
        if (completion_add(&st, lisp_special_forms[i], 1) != 0)
            goto fail;
    }

    st.results[st.count] = NULL;
    free(st.seen);
    if (st.count == 0) {
        free(st.results);
        return NULL;
    }
    return st.results;

fail:
    for (int i = 0; i < st.count; i++)
        free(st.results[i]);
    free(st.results);
    free(st.seen);
    return NULL;
}

/*
 * Free completion array.
 */
void lisp_free_completions(char **completions)
{
    if (!completions)
        return;

    for (int i = 0; completions[i]; i++) {
        free(completions[i]);
    }
    free(completions);
}
