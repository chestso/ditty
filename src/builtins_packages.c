#include "builtins_internal.h"
#include "condition_internal.h"

/* ---- Package export registry ---- */
/* A per-interpreter hash table mapping package name (string) -> list of
 * exported symbols. If a package has no entry, all its bindings are
 * considered exported (default). */
static LispObject *get_export_table(Lisp *L)
{
    if (L->export_table == NULL)
        L->export_table = lisp_make_hash_table();
    return L->export_table;
}

/* Check if a symbol is in the export list for a package.
 * Returns 1 if exported (or if no export list exists = all exported), 0 if not. */
static int is_symbol_exported(Lisp *L, const char *pkg_name, LispObject *sym)
{
    LispObject *table = get_export_table(L);
    LispObject *key = lisp_make_string(pkg_name);
    struct HashEntry *entry = hash_table_get_entry(table, key);
    if (entry == NULL)
        return 1; /* No export list = all bindings exported (default) */

    LispObject *exports = entry->value;
    while (exports != NIL && LISP_TYPE(exports) == LISP_CONS) {
        if (LISP_TYPE(lisp_car(exports)) == LISP_SYMBOL &&
            LISP_SYM_VAL(lisp_car(exports)) == LISP_SYM_VAL(sym))
            return 1;
        exports = lisp_cdr(exports);
    }
    return 0;
}

/* ---- Feature list (*features*) helpers ---- */

/* Check if a feature symbol is already in *features*. */
static int feature_provided(Environment *env, Symbol *feature_sym)
{
    LispObject *features = env_lookup(env, LISP_SYM_VAL(sym_star_features_star));
    while (features != NULL && features != NIL && LISP_TYPE(features) == LISP_CONS) {
        if (LISP_TYPE(lisp_car(features)) == LISP_SYMBOL &&
            LISP_SYM_VAL(lisp_car(features)) == feature_sym)
            return 1;
        features = lisp_cdr(features);
    }
    return 0;
}

/* Add a feature to *features* if not already present (idempotent). */
static void add_feature(Environment *env, LispObject *feature_sym)
{
    Symbol *feature_s = LISP_SYM_VAL(feature_sym);
    if (feature_provided(env, feature_s))
        return;

    LispObject *features = env_lookup(env, LISP_SYM_VAL(sym_star_features_star));
    LispObject *new_list = lisp_make_cons(feature_sym, features ? features : NIL);
    env_set(env, LISP_SYM_VAL(sym_star_features_star), new_list);
}

/* Check if a value needs constructor forms (not just lisp_print + quote) */
static int needs_constructor(LispObject *obj)
{
    if (obj == NULL || obj == NIL)
        return 0;
    switch (LISP_TYPE(obj)) {
    case LISP_LAMBDA:
    case LISP_MACRO:
    case LISP_BUILTIN:
    case LISP_HASH_TABLE:
        return 1;
    case LISP_CONS:
    {
        LispObject *cur = obj;
        while (cur != NIL && LISP_TYPE(cur) == LISP_CONS) {
            if (needs_constructor(lisp_car(cur)))
                return 1;
            cur = lisp_cdr(cur);
        }
        if (cur != NIL && needs_constructor(cur))
            return 1;
        return 0;
    }
    case LISP_VECTOR:
        for (size_t i = 0; i < LISP_VECTOR_SIZE(obj); i++) {
            if (needs_constructor(LISP_VECTOR_ITEMS(obj)[i]))
                return 1;
        }
        return 0;
    default:
        return 0;
    }
}

/* Write a string to FILE with proper escaping for Lisp readability */
static void write_escaped_string(FILE *f, const char *str)
{
    fputc('"', f);
    for (const char *p = str; *p; p++) {
        switch (*p) {
        case '\\':
            fputs("\\\\", f);
            break;
        case '"':
            fputs("\\\"", f);
            break;
        case '\n':
            fputs("\\n", f);
            break;
        case '\t':
            fputs("\\t", f);
            break;
        case '\r':
            fputs("\\r", f);
            break;
        default:
            fputc(*p, f);
            break;
        }
    }
    fputc('"', f);
}

/* Extracted lambda tracking for :defun mode */
typedef struct ExtractedLambda
{
    LispObject *obj;
    char name[256];
    struct ExtractedLambda *next;
} ExtractedLambda;

static void collect_lambdas(LispObject *val, ExtractedLambda **list, int *counter,
                            const char *binding_name)
{
    if (val == NULL || val == NIL)
        return;
    switch (LISP_TYPE(val)) {
    case LISP_LAMBDA:
    {
        /* Check if already collected (pointer equality) */
        for (ExtractedLambda *e = *list; e != NULL; e = e->next) {
            if (e->obj == val)
                return;
        }
        ExtractedLambda *entry = GC_MALLOC(sizeof(ExtractedLambda));
        entry->obj = val;
        if (LISP_LAMBDA_NAME(val) && strncmp(LISP_LAMBDA_NAME(val), "lambda", 6) != 0) {
            snprintf(entry->name, sizeof(entry->name), "%s", LISP_LAMBDA_NAME(val));
        } else {
            snprintf(entry->name, sizeof(entry->name), "%s--fn-%d", binding_name, (*counter)++);
        }
        entry->next = NULL;
        /* Append to end of list to maintain discovery order */
        if (*list == NULL) {
            *list = entry;
        } else {
            ExtractedLambda *tail = *list;
            while (tail->next != NULL)
                tail = tail->next;
            tail->next = entry;
        }
        /* Recurse into lambda body to find nested lambdas */
        LispObject *body = LISP_LAMBDA_BODY(val);
        while (body != NIL && LISP_TYPE(body) == LISP_CONS) {
            collect_lambdas(lisp_car(body), list, counter, binding_name);
            body = lisp_cdr(body);
        }
        break;
    }
    case LISP_CONS:
    {
        LispObject *cur = val;
        while (cur != NIL && LISP_TYPE(cur) == LISP_CONS) {
            collect_lambdas(lisp_car(cur), list, counter, binding_name);
            cur = lisp_cdr(cur);
        }
        if (cur != NIL)
            collect_lambdas(cur, list, counter, binding_name);
        break;
    }
    case LISP_VECTOR:
        for (size_t i = 0; i < LISP_VECTOR_SIZE(val); i++) {
            collect_lambdas(LISP_VECTOR_ITEMS(val)[i], list, counter, binding_name);
        }
        break;
    case LISP_HASH_TABLE:
    {
        struct HashEntry **buckets = (struct HashEntry **)LISP_HT_BUCKETS(val);
        size_t bucket_count = LISP_HT_BUCKET_COUNT(val);
        for (size_t i = 0; i < bucket_count; i++) {
            struct HashEntry *entry = buckets[i];
            while (entry != NULL) {
                collect_lambdas(entry->value, list, counter, binding_name);
                entry = entry->next;
            }
        }
        break;
    }
    default:
        break;
    }
}

static const char *find_lambda_name(ExtractedLambda *list, LispObject *obj)
{
    for (ExtractedLambda *e = list; e != NULL; e = e->next) {
        if (e->obj == obj)
            return e->name;
    }
    return NULL;
}

static void write_defun(FILE *f, const char *name, LispObject *lambda)
{
    fprintf(f, "(defun %s %s", name, lisp_print(LISP_LAMBDA_PARAMS(lambda)));
    if (LISP_LAMBDA_DOCSTRING(lambda)) {
        fprintf(f, "\n  ");
        write_escaped_string(f, LISP_LAMBDA_DOCSTRING(lambda));
    }
    LispObject *body = LISP_LAMBDA_BODY(lambda);
    while (body != NIL && LISP_TYPE(body) == LISP_CONS) {
        fprintf(f, "\n  %s", lisp_print(lisp_car(body)));
        body = lisp_cdr(body);
    }
    fprintf(f, ")\n\n");
}

static void write_value_expr(FILE *f, LispObject *val, ExtractedLambda *extracted)
{
    if (val == NULL || val == NIL) {
        fprintf(f, "nil");
        return;
    }
    switch (LISP_TYPE(val)) {
    case LISP_LAMBDA:
    {
        /* In defun mode, emit extracted name instead of inline lambda */
        const char *extracted_name = extracted ? find_lambda_name(extracted, val) : NULL;
        if (extracted_name) {
            fprintf(f, "%s", extracted_name);
        } else {
            fprintf(f, "(lambda %s", lisp_print(LISP_LAMBDA_PARAMS(val)));
            /* Emit docstring if present */
            if (LISP_LAMBDA_DOCSTRING(val)) {
                fprintf(f, " ");
                write_escaped_string(f, LISP_LAMBDA_DOCSTRING(val));
            }
            LispObject *body = LISP_LAMBDA_BODY(val);
            while (body != NIL && LISP_TYPE(body) == LISP_CONS) {
                fprintf(f, " %s", lisp_print(lisp_car(body)));
                body = lisp_cdr(body);
            }
            fprintf(f, ")");
        }
        break;
    }
    case LISP_MACRO:
    {
        /* Macros are handled at the define level, but if we get here
           (e.g. nested in a list), emit as a lambda-like form */
        fprintf(f, "(lambda %s", lisp_print(LISP_MACRO_PARAMS(val)));
        if (LISP_MACRO_DOCSTRING(val)) {
            fprintf(f, " ");
            write_escaped_string(f, LISP_MACRO_DOCSTRING(val));
        }
        LispObject *body = LISP_MACRO_BODY(val);
        while (body != NIL && LISP_TYPE(body) == LISP_CONS) {
            fprintf(f, " %s", lisp_print(lisp_car(body)));
            body = lisp_cdr(body);
        }
        fprintf(f, ")");
        break;
    }
    case LISP_BUILTIN:
        /* Emit the builtin's name as a symbol reference */
        fprintf(f, "%s", LISP_BUILTIN_NAME(val));
        break;
    case LISP_HASH_TABLE:
    {
        fprintf(f, "(let ((ht (make-hash-table)))");
        struct HashEntry **buckets = (struct HashEntry **)LISP_HT_BUCKETS(val);
        size_t bucket_count = LISP_HT_BUCKET_COUNT(val);
        for (size_t i = 0; i < bucket_count; i++) {
            struct HashEntry *entry = buckets[i];
            while (entry != NULL) {
                fprintf(f, " (hash-set! ht ");
                write_value_expr(f, entry->key, extracted);
                fprintf(f, " ");
                write_value_expr(f, entry->value, extracted);
                fprintf(f, ")");
                entry = entry->next;
            }
        }
        fprintf(f, " ht)");
        break;
    }
    case LISP_CONS:
    {
        if (needs_constructor(val)) {
            /* Use (list ...) constructor form */
            fprintf(f, "(list");
            LispObject *cur = val;
            while (cur != NIL && LISP_TYPE(cur) == LISP_CONS) {
                fprintf(f, " ");
                write_value_expr(f, lisp_car(cur), extracted);
                cur = lisp_cdr(cur);
            }
            if (cur != NIL) {
                /* Dotted pair - can't use list, fall back to cons */
                /* This is a rare edge case */
                fprintf(f, " . ");
                write_value_expr(f, cur, extracted);
            }
            fprintf(f, ")");
        } else {
            fprintf(f, "'%s", lisp_print(val));
        }
        break;
    }
    case LISP_VECTOR:
    {
        if (needs_constructor(val)) {
            fprintf(f, "(vector");
            for (size_t i = 0; i < LISP_VECTOR_SIZE(val); i++) {
                fprintf(f, " ");
                write_value_expr(f, LISP_VECTOR_ITEMS(val)[i], extracted);
            }
            fprintf(f, ")");
        } else {
            fprintf(f, "%s", lisp_print(val));
        }
        break;
    }
    case LISP_BOOLEAN:
        fprintf(f, "%s", LISP_BOOL_VAL(val) ? "#t" : "#f");
        break;
    case LISP_SYMBOL:
        /* Quote the symbol to prevent evaluation */
        fprintf(f, "'%s", lisp_print(val));
        break;
    default:
        /* Numbers, integers, chars, strings, keywords — lisp_print roundtrips */
        fprintf(f, "%s", lisp_print(val));
        break;
    }
}

/* Save user session bindings to a file */
static LispObject *builtin_package_save(Lisp *L, LispObject *args, Environment *env)
{
    if (args == NIL) {
        return lisp_raise_typed(L, sym_program_error, "package-save requires 1-2 arguments");
    }

    LispObject *first_arg = lisp_car(args);
    LispObject *filename_obj = first_arg;
    Symbol *target_pkg = NULL;
    int defun_mode = 0;
    int format_mode = 0;

    /* Scan remaining args for package name, :defun, and :format keywords */
    LispObject *rest = lisp_cdr(args);
    while (rest != NIL && LISP_TYPE(rest) == LISP_CONS) {
        LispObject *arg = lisp_car(rest);
        if (LISP_TYPE(arg) == LISP_KEYWORD && strcmp(LISP_SYM_VAL(arg)->name, ":defun") == 0) {
            defun_mode = 1;
        } else if (LISP_TYPE(arg) == LISP_KEYWORD && strcmp(LISP_SYM_VAL(arg)->name, ":format") == 0) {
            format_mode = 1;
        } else if (LISP_TYPE(arg) == LISP_STRING) {
            target_pkg = LISP_SYM_VAL(lisp_intern(L, LISP_STR_VAL(arg)));
        } else if (LISP_TYPE(arg) == LISP_SYMBOL) {
            target_pkg = LISP_SYM_VAL(arg);
        }
        rest = lisp_cdr(rest);
    }
    if (target_pkg == NULL) {
        target_pkg = env_current_package(env);
    }

    if (LISP_TYPE(filename_obj) != LISP_STRING) {
        return lisp_raise_typed(L, sym_type_error, "package-save requires a string filename");
    }

    FILE *f = file_open(LISP_STR_VAL(filename_obj), "w");
    if (f == NULL) {
        char error[512];
        snprintf(error, sizeof(error), "package-save: cannot open '%s': %s", LISP_STR_VAL(filename_obj),
                 strerror(errno));
        return lisp_raise_typed_data(L, sym_file_error, error, filename_obj);
    }

    fprintf(f, ";; Ditty Lisp package saved by package-save\n");
    fprintf(f, ";; Load with: (load \"%s\")\n", LISP_STR_VAL(filename_obj));
    fprintf(f, "(in-package \"%s\")\n\n", target_pkg->name);

    /* Collect bindings matching target package from all env frames */
    LispObject *bindings = NIL;
    Environment *e = env;
    while (e != NULL) {
        ENV_FOR_EACH_BINDING(e, binding)
        {
            if (binding->package == target_pkg) {
                /* Skip *package* itself and macro-private alias bindings. */
                if (binding->symbol == LISP_SYM_VAL(sym_star_package_star))
                    continue;
                if (binding->symbol->base != NULL || binding->symbol->uninterned)
                    continue;
                LispObject *pair = lisp_make_cons(lisp_make_string(binding->symbol->name), binding->value);
                bindings = lisp_make_cons(pair, bindings);
            }
        }
        e = e->parent;
    }

    /* Iterate in definition order */
    LispObject *cur = bindings;
    while (cur != NIL && LISP_TYPE(cur) == LISP_CONS) {
        LispObject *pair = lisp_car(cur);
        const char *name = LISP_STR_VAL(lisp_car(pair));
        LispObject *val = lisp_cdr(pair);

        /* Skip non-serializable types */
        if (val != NULL && (LISP_TYPE(val) == LISP_FILE_STREAM ||
                            LISP_TYPE(val) == LISP_STRING_PORT ||
                            LISP_TYPE(val) == LISP_HANDLE)) {
            const char *kind = LISP_TYPE(val) == LISP_FILE_STREAM ? "file-stream"
                               : LISP_TYPE(val) == LISP_HANDLE    ? "handle"
                                                                  : "string-port";
            fprintf(f, ";; Skipped %s (non-serializable %s)\n", name, kind);
            cur = lisp_cdr(cur);
            continue;
        }

        if (val != NULL && LISP_TYPE(val) == LISP_MACRO) {
            /* Emit defmacro form */
            fprintf(f, "(defmacro %s %s", name, lisp_print(LISP_MACRO_PARAMS(val)));
            if (LISP_MACRO_DOCSTRING(val)) {
                fprintf(f, "\n  ");
                write_escaped_string(f, LISP_MACRO_DOCSTRING(val));
            }
            LispObject *body = LISP_MACRO_BODY(val);
            while (body != NIL && LISP_TYPE(body) == LISP_CONS) {
                fprintf(f, "\n  %s", lisp_print(lisp_car(body)));
                body = lisp_cdr(body);
            }
            fprintf(f, ")\n\n");
        } else if (defun_mode && val != NULL && LISP_TYPE(val) == LISP_LAMBDA) {
            /* Top-level lambda: emit as defun directly */
            write_defun(f, name, val);
        } else if (defun_mode && val != NULL) {
            /* Extract nested lambdas, emit defuns, then define */
            ExtractedLambda *extracted = NULL;
            int counter = 0;
            collect_lambdas(val, &extracted, &counter, name);
            for (ExtractedLambda *el = extracted; el != NULL; el = el->next) {
                write_defun(f, el->name, el->obj);
            }
            fprintf(f, "(define %s ", name);
            write_value_expr(f, val, extracted);
            fprintf(f, ")\n\n");
        } else {
            fprintf(f, "(define %s ", name);
            write_value_expr(f, val, NULL);
            fprintf(f, ")\n\n");
        }

        cur = lisp_cdr(cur);
    }

    fclose(f);

    /* Optionally format the output using lisp-fmt's format-file. The
     * symbol is interned once over the program's lifetime — cheaper than
     * doing the string lookup on every package-save :format call. */
    if (format_mode) {
        static LispObject *fmt_sym = NULL;
        if (fmt_sym == NULL)
            fmt_sym = lisp_intern(L, "format-file");
        LispObject *fmt_func = env_lookup(env, LISP_SYM_VAL(fmt_sym));
        if (fmt_func == NULL) {
            return lisp_raise_error(L, "package-save: :format requires lisp-fmt.lisp to be loaded first");
        }
        LispObject *call = lisp_make_cons(fmt_sym, lisp_make_cons(filename_obj, NIL));
        LispObject *result = lisp_eval(L, call, env);
        if (result != NULL && LISP_TYPE(result) == LISP_STRING) {
            FILE *f2 = file_open(LISP_STR_VAL(filename_obj), "w");
            if (f2 != NULL) {
                fputs(LISP_STR_VAL(result), f2);
                fclose(f2);
            }
        }
    }

    return LISP_TRUE;
}

static LispObject *builtin_in_package(Lisp *L, LispObject *args, Environment *env)
{
    CHECK_ARGS_1("in-package");

    LispObject *arg = lisp_car(args);
    LispObject *pkg_sym_obj;

    if (LISP_TYPE(arg) == LISP_STRING) {
        pkg_sym_obj = lisp_intern(L, LISP_STR_VAL(arg));
    } else if (LISP_TYPE(arg) == LISP_SYMBOL) {
        pkg_sym_obj = arg;
    } else {
        return lisp_raise_typed(L, sym_type_error, "in-package requires a string or symbol argument");
    }

    env_set(env, LISP_SYM_VAL(sym_star_package_star), pkg_sym_obj);
    return pkg_sym_obj;
}

static LispObject *builtin_current_package(Lisp *L, LispObject *args, Environment *env)
{
    (void)args;
    Symbol *pkg = env_current_package(env);
    return lisp_intern(L, pkg->name);
}

/* ---- provide: add a feature to *features* ---- */
static LispObject *builtin_provide(Lisp *L, LispObject *args, Environment *env)
{
    CHECK_ARGS_1("provide");

    LispObject *arg = lisp_car(args);
    LispObject *feature_sym;

    if (LISP_TYPE(arg) == LISP_STRING) {
        feature_sym = lisp_intern(L, LISP_STR_VAL(arg));
    } else if (LISP_TYPE(arg) == LISP_SYMBOL) {
        feature_sym = arg;
    } else {
        return lisp_raise_typed(L, sym_type_error, "provide requires a string or symbol argument");
    }

    add_feature(env, feature_sym);
    return feature_sym;
}

/* ---- provided?: check if a feature is in *features* ---- */
static LispObject *builtin_provided_question(Lisp *L, LispObject *args, Environment *env)
{
    CHECK_ARGS_1("provided?");

    LispObject *arg = lisp_car(args);
    Symbol *feature_s;

    if (LISP_TYPE(arg) == LISP_STRING) {
        feature_s = LISP_SYM_VAL(lisp_intern(L, LISP_STR_VAL(arg)));
    } else if (LISP_TYPE(arg) == LISP_SYMBOL) {
        feature_s = LISP_SYM_VAL(arg);
    } else {
        return lisp_raise_typed(L, sym_type_error, "provided? requires a string or symbol argument");
    }

    return feature_provided(env, feature_s) ? LISP_TRUE : NIL;
}

/* ---- require: load a library if not already loaded ---- */
static LispObject *builtin_require(Lisp *L, LispObject *args, Environment *env)
{
    CHECK_ARGS_1("require");

    LispObject *arg = lisp_car(args);
    LispObject *feature_sym;
    const char *name_str;

    if (LISP_TYPE(arg) == LISP_STRING) {
        name_str = LISP_STR_VAL(arg);
        feature_sym = lisp_intern(L, name_str);
    } else if (LISP_TYPE(arg) == LISP_SYMBOL) {
        feature_sym = arg;
        name_str = LISP_SYM_VAL(arg)->name;
    } else {
        return lisp_raise_typed(L, sym_type_error, "require requires a string or symbol argument");
    }

    /* Already loaded? Return immediately. */
    if (feature_provided(env, LISP_SYM_VAL(feature_sym)))
        return feature_sym;

    /* Resolve library file. *load-path* is the source of truth when it is a
     * non-empty list of directory strings; otherwise (embedded use, or the
     * CLI before it populates *load-path*) fall back to file_resolve_library
     * which re-derives the search list from DITTY_LISP_PATH / XDG dirs. */
    char resolved[4096];
    const char *path = NULL;

    LispObject *load_path = env_lookup(env, LISP_SYM_VAL(sym_star_load_path_star));
    if (load_path == NULL)
        load_path = NIL;

    if (load_path != NIL) {
        /* Collect directory strings from *load-path* into a C array. */
        int n_dirs = 0;
        int cap = 8;
        const char **dirs = malloc(sizeof(char *) * cap);
        if (dirs) {
            LispObject *node = load_path;
            while (node != NIL && LISP_TYPE(node) == LISP_CONS) {
                LispObject *entry = LISP_CAR(node);
                if (LISP_TYPE(entry) == LISP_STRING && LISP_STR_VAL(entry) &&
                    LISP_STR_VAL(entry)[0]) {
                    if (n_dirs >= cap) {
                        cap *= 2;
                        const char **grown = realloc(dirs, sizeof(char *) * cap);
                        if (!grown)
                            break;
                        dirs = grown;
                    }
                    dirs[n_dirs++] = LISP_STR_VAL(entry);
                }
                node = LISP_CDR(node);
            }
            if (n_dirs > 0)
                path = file_resolve_library_in_dirs(name_str, dirs, n_dirs,
                                                    resolved, sizeof(resolved));
            free(dirs);
        }
    }

    if (path == NULL)
        path = file_resolve_library(L, name_str, resolved, sizeof(resolved));

    if (path == NULL) {
        char msg[512];
        snprintf(msg, sizeof(msg), "require: cannot find library '%s'", name_str);
        return lisp_raise_typed(L, sym_file_error, msg);
    }

    /* Save *package* and restore it on the normal path and on any signal
     * that unwinds out of the loaded file. */
    LispObject *volatile saved_pkg = env_lookup(env, LISP_SYM_VAL(sym_star_package_star));
    Symbol *feature_s = LISP_SYM_VAL(feature_sym);

    /* Load the library file. */
    LispObject *result;
    LISP_UNWIND_PROTECT(L, result, lisp_load_file(L, path, env), {
        if (saved_pkg)
            env_set(env, LISP_SYM_VAL(sym_star_package_star), saved_pkg);
    });
    (void)result;

    /* Verify the file called provide for this feature. */
    if (!feature_provided(env, feature_s)) {
        char msg[512];
        snprintf(msg, sizeof(msg),
                 "require: file for '%s' did not call (provide '%s)",
                 name_str, name_str);
        return lisp_raise_typed(L, sym_file_error, msg);
    }

    return feature_sym;
}

/* ---- export: mark symbols as exported in the current package ---- */
static LispObject *builtin_export(Lisp *L, LispObject *args, Environment *env)
{
    if (args == NIL)
        return lisp_raise_typed(L, sym_program_error, "export requires at least one argument");

    Symbol *pkg = env_current_package(env);
    LispObject *table = get_export_table(L);
    LispObject *key = lisp_make_string(pkg->name);

    /* Get or create the export list for this package. */
    struct HashEntry *entry = hash_table_get_entry(table, key);
    LispObject *exports;
    if (entry == NULL) {
        exports = NIL;
    } else {
        exports = entry->value;
    }

    /* Add each argument symbol to the export list (avoiding duplicates). */
    LispObject *cur = args;
    while (cur != NIL && LISP_TYPE(cur) == LISP_CONS) {
        LispObject *sym = lisp_car(cur);
        if (LISP_TYPE(sym) != LISP_SYMBOL) {
            return lisp_raise_typed(L, sym_type_error, "export requires symbol arguments");
        }

        /* Check if already in export list. */
        int found = 0;
        LispObject *scan = exports;
        while (scan != NIL && LISP_TYPE(scan) == LISP_CONS) {
            if (LISP_TYPE(lisp_car(scan)) == LISP_SYMBOL &&
                LISP_SYM_VAL(lisp_car(scan)) == LISP_SYM_VAL(sym)) {
                found = 1;
                break;
            }
            scan = lisp_cdr(scan);
        }

        if (!found) {
            exports = lisp_make_cons(sym, exports);
        }

        cur = lisp_cdr(cur);
    }

    /* Store the updated export list. */
    hash_table_set_entry(table, key, exports);

    return LISP_TRUE;
}

/* ---- package-exports: return the list of exported symbols for a package ---- */
static LispObject *builtin_package_exports(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("package-exports");

    LispObject *arg = lisp_car(args);
    const char *pkg_name;

    if (LISP_TYPE(arg) == LISP_STRING) {
        pkg_name = LISP_STR_VAL(arg);
    } else if (LISP_TYPE(arg) == LISP_SYMBOL) {
        pkg_name = LISP_SYM_VAL(arg)->name;
    } else {
        return lisp_raise_typed(L, sym_type_error, "package-exports requires a string or symbol argument");
    }

    LispObject *table = get_export_table(L);
    LispObject *key = lisp_make_string(pkg_name);
    struct HashEntry *entry = hash_table_get_entry(table, key);

    if (entry == NULL)
        return NIL; /* No explicit exports = nil (but use-package imports all) */

    return entry->value;
}

/* ---- use-package: import exported symbols from one package into current ---- */
static LispObject *builtin_use_package(Lisp *L, LispObject *args, Environment *env)
{
    CHECK_ARGS_1("use-package");

    LispObject *arg = lisp_car(args);
    Symbol *src_pkg;

    if (LISP_TYPE(arg) == LISP_STRING) {
        src_pkg = LISP_SYM_VAL(lisp_intern(L, LISP_STR_VAL(arg)));
    } else if (LISP_TYPE(arg) == LISP_SYMBOL) {
        src_pkg = LISP_SYM_VAL(arg);
    } else {
        return lisp_raise_typed(L, sym_type_error, "use-package requires a string or symbol argument");
    }

    /* Check if the package exists by looking for any bindings. */
    int pkg_exists = 0;
    Environment *e = env;
    while (e != NULL) {
        ENV_FOR_EACH_BINDING(e, binding)
        {
            if (binding->package == src_pkg) {
                pkg_exists = 1;
                break;
            }
        }
        if (pkg_exists)
            break;
        e = e->parent;
    }

    if (!pkg_exists) {
        char msg[256];
        snprintf(msg, sizeof(msg), "use-package: unknown package '%s'", src_pkg->name);
        return lisp_raise_typed(L, sym_package_error, msg);
    }

    /* Import exported bindings from src_pkg into the current package.
     * If an explicit export list exists, only import exported symbols.
     * If no export list exists, import all bindings (default = all exported).
     * Only import bindings that don't already exist (in any package) to avoid
     * re-tagging bindings from other packages. Since env_lookup finds bindings
     * regardless of package, imported symbols are accessible unqualified
     * immediately after use-package. */
    Symbol *cur_pkg = env_current_package(env);
    e = env;
    while (e != NULL) {
        ENV_FOR_EACH_BINDING(e, binding)
        {
            if (binding->package == src_pkg) {
                if (binding->symbol->base != NULL || binding->symbol->uninterned)
                    continue;
                LispObject *sym = lisp_intern(L, binding->symbol->name);
                if (is_symbol_exported(L, src_pkg->name, sym)) {
                    /* Only define if no binding exists yet (any package).
                     * If a binding already exists, the value is already
                     * accessible via env_lookup (unqualified) and
                     * env_lookup_in_package (qualified). */
                    LispObject *existing = env_lookup(env, binding->symbol);
                    if (existing == NULL) {
                        env_define(env, binding->symbol, binding->value, cur_pkg);
                    }
                }
            }
        }
        e = e->parent;
    }

    return LISP_TRUE;
}

static LispObject *builtin_package_symbols(Lisp *L, LispObject *args, Environment *env)
{
    CHECK_ARGS_1("package-symbols");

    LispObject *arg = lisp_car(args);
    Symbol *target_pkg;

    if (LISP_TYPE(arg) == LISP_STRING) {
        target_pkg = LISP_SYM_VAL(lisp_intern(L, LISP_STR_VAL(arg)));
    } else if (LISP_TYPE(arg) == LISP_SYMBOL) {
        target_pkg = LISP_SYM_VAL(arg);
    } else {
        return lisp_raise_typed(L, sym_type_error, "package-symbols requires a string or symbol argument");
    }

    LispObject *result = NIL;
    Environment *e = env;
    while (e != NULL) {
        ENV_FOR_EACH_BINDING(e, binding)
        {
            if (binding->package == target_pkg) {
                if (binding->symbol->base != NULL || binding->symbol->uninterned)
                    continue;
                LispObject *sym = lisp_intern(L, binding->symbol->name);
                LispObject *pair = lisp_make_cons(sym, binding->value);
                result = lisp_make_cons(pair, result);
            }
        }
        e = e->parent;
    }
    return result;
}

static LispObject *builtin_list_packages(Lisp *L, LispObject *args, Environment *env)
{
    (void)args;

    /* Collect distinct package names from all bindings */
    LispObject *packages = NIL;
    Environment *e = env;
    while (e != NULL) {
        ENV_FOR_EACH_BINDING(e, binding)
        {
            if (binding->package != NULL) {
                /* Check if already in list (pointer comparison) */
                int found = 0;
                LispObject *cur = packages;
                while (cur != NIL && LISP_TYPE(cur) == LISP_CONS) {
                    if (LISP_TYPE(lisp_car(cur)) == LISP_SYMBOL &&
                        LISP_SYM_VAL(lisp_car(cur)) == binding->package) {
                        found = 1;
                        break;
                    }
                    cur = lisp_cdr(cur);
                }
                if (!found) {
                    packages = lisp_make_cons(lisp_intern(L, binding->package->name), packages);
                }
            }
        }
        e = e->parent;
    }
    return packages;
}

void register_packages_builtins(Lisp *L, Environment *env)
{
    REGISTER("in-package", builtin_in_package);
    REGISTER("current-package", builtin_current_package);
    REGISTER("package-symbols", builtin_package_symbols);
    REGISTER("list-packages", builtin_list_packages);
    REGISTER("package-save", builtin_package_save);
    REGISTER("provide", builtin_provide);
    REGISTER("require", builtin_require);
    REGISTER("provided?", builtin_provided_question);
    REGISTER("export", builtin_export);
    REGISTER("package-exports", builtin_package_exports);
    REGISTER("use-package", builtin_use_package);
}
