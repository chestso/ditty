#include "builtins_internal.h"
#include "condition_internal.h"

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

static LispObject *builtin_in_package(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("in-package");

    LispObject *arg = lisp_car(args);
    const char *name;

    if (LISP_TYPE(arg) == LISP_STRING) {
        name = LISP_STR_VAL(arg);
    } else if (LISP_TYPE(arg) == LISP_SYMBOL) {
        name = LISP_SYM_VAL(arg)->name;
    } else {
        return lisp_raise_typed(L, sym_type_error, "in-package requires a string or symbol argument");
    }

    Package *pkg = lisp_package_ensure_named(L, name);
    lisp_set_current_package(L, pkg->name);
    return lisp_intern(L, pkg->name->name);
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

    /* Host modules are granted, not loaded from files: require succeeds only
     * when the host registered the module in this interpreter. */
    Package *granted = lisp_package_find(L, name_str);
    if (granted != NULL && granted->host_module) {
        add_feature(env, feature_sym);
        return feature_sym;
    }

    /* A ditty grant module that was not granted fails clearly, even when a
     * file of the same name sits on the load path: the grant is the only
     * way to obtain the module. */
    static const char *const grant_modules[] = {
        "fs", "os", "tty", "dns", "net", "http", NULL
    };
    for (int i = 0; grant_modules[i] != NULL; i++) {
        if (strcmp(name_str, grant_modules[i]) == 0) {
            char msg[256];
            snprintf(msg, sizeof(msg),
                     "require: module '%s' is not granted by the host", name_str);
            return lisp_raise_typed(L, sym_package_error, msg);
        }
    }

    /* Resolve the library in the host-owned load path only: bare names,
     * no cwd, no environment variables. The host sets the path with
     * lisp_set_load_path (the CLI derives it from DITTY_LISP_PATH / XDG at
     * startup); fs:add-load-path extends it. The root binding is the source
     * of truth — a lexical shadow of *load-path* does not move the search. */
    char resolved[4096];
    const char *path = NULL;

    LispObject *load_path = env_lookup(L->env, LISP_SYM_VAL(sym_star_load_path_star));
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

    if (path == NULL) {
        char msg[512];
        snprintf(msg, sizeof(msg), "require: cannot find library '%s' in *load-path*", name_str);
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

    Package *pkg = lisp_code_package(L, env);
    if (pkg != NULL && pkg->sealed) {
        char msg[256];
        snprintf(msg, sizeof(msg), "export: package '%s' is sealed", pkg->name->name);
        return lisp_raise_typed(L, sym_package_error, msg);
    }

    LispObject *cur = args;
    while (cur != NIL && LISP_TYPE(cur) == LISP_CONS) {
        LispObject *sym = lisp_car(cur);
        if (LISP_TYPE(sym) != LISP_SYMBOL)
            return lisp_raise_typed(L, sym_type_error, "export requires symbol arguments");
        lisp_package_export(L, pkg, lisp_symbol_root(LISP_SYM_VAL(sym)));
        cur = lisp_cdr(cur);
    }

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

    Package *pkg = lisp_package_find(L, pkg_name);
    if (pkg == NULL)
        return NIL;
    return pkg->exports ? pkg->exports : NIL;
}

/* ---- use-package: make a package's exports visible in the current package ---- */
static LispObject *builtin_use_package(Lisp *L, LispObject *args, Environment *env)
{
    CHECK_ARGS_1("use-package");

    LispObject *arg = lisp_car(args);
    const char *name;

    if (LISP_TYPE(arg) == LISP_STRING) {
        name = LISP_STR_VAL(arg);
    } else if (LISP_TYPE(arg) == LISP_SYMBOL) {
        name = LISP_SYM_VAL(arg)->name;
    } else {
        return lisp_raise_typed(L, sym_type_error, "use-package requires a string or symbol argument");
    }

    Package *src = lisp_package_find(L, name);
    if (src == NULL) {
        char msg[256];
        snprintf(msg, sizeof(msg), "use-package: unknown package '%s'", name);
        return lisp_raise_typed(L, sym_package_error, msg);
    }
    Package *cur = lisp_code_package(L, env);
    if (cur == NULL)
        cur = lisp_user_package(L);
    if (cur != NULL && cur->sealed) {
        char msg[256];
        snprintf(msg, sizeof(msg), "use-package: package '%s' is sealed", cur->name->name);
        return lisp_raise_typed(L, sym_package_error, msg);
    }
    /* Core is always the implicit fallback; using it is a no-op. */
    if (src == lisp_core_package(L))
        return LISP_TRUE;

    /* Already using it? Idempotent. */
    for (LispObject *u = cur->uses; u != NIL && u != NULL && LISP_TYPE(u) == LISP_CONS;
         u = lisp_cdr(u)) {
        LispObject *item = lisp_car(u);
        if (item != NULL && LISP_TYPE(item) == LISP_SYMBOL &&
            lisp_symbol_root(LISP_SYM_VAL(item)) == lisp_symbol_root(src->name))
            return LISP_TRUE;
    }

    /* Check for conflicts with our own bindings and the exports of packages
     * we already use. */
    for (LispObject *e = src->exports; e != NIL && e != NULL && LISP_TYPE(e) == LISP_CONS;
         e = lisp_cdr(e)) {
        LispObject *name_obj = lisp_car(e);
        if (name_obj == NULL || LISP_TYPE(name_obj) != LISP_SYMBOL)
            continue;
        Symbol *sym = lisp_symbol_root(LISP_SYM_VAL(name_obj));
        int conflict = lisp_package_lookup(cur, sym) != NULL;
        if (!conflict) {
            for (LispObject *u = cur->uses; u != NIL && u != NULL && LISP_TYPE(u) == LISP_CONS;
                 u = lisp_cdr(u)) {
                LispObject *uname = lisp_car(u);
                if (uname == NULL || LISP_TYPE(uname) != LISP_SYMBOL)
                    continue;
                Package *used = lisp_package_find_symbol(L, LISP_SYM_VAL(uname));
                if (used == NULL || used == src || used == cur)
                    continue;
                if (lisp_package_is_exported(L, used, sym) &&
                    lisp_package_lookup(used, sym) != NULL) {
                    conflict = 1;
                    break;
                }
            }
        }
        if (conflict) {
            char msg[256];
            snprintf(msg, sizeof(msg),
                     "use-package: symbol '%s' from package '%s' conflicts",
                     sym->name, src->name->name);
            return lisp_raise_typed(L, sym_package_error, msg);
        }
    }

    cur->uses = lisp_make_cons(lisp_intern(L, src->name->name), cur->uses);
    return LISP_TRUE;
}

static LispObject *builtin_package_symbols(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("package-symbols");

    LispObject *arg = lisp_car(args);
    const char *name;

    if (LISP_TYPE(arg) == LISP_STRING) {
        name = LISP_STR_VAL(arg);
    } else if (LISP_TYPE(arg) == LISP_SYMBOL) {
        name = LISP_SYM_VAL(arg)->name;
    } else {
        return lisp_raise_typed(L, sym_type_error, "package-symbols requires a string or symbol argument");
    }

    Package *target = lisp_package_find(L, name);
    if (target == NULL)
        return NIL;

    LispObject *result = NIL;
    if (target->bindings != NULL) {
        ENV_FOR_EACH_BINDING(target->bindings, binding)
        {
            if (binding->symbol->base != NULL || binding->symbol->uninterned)
                continue;
            LispObject *sym = lisp_symbol_object(L, binding->symbol);
            LispObject *pair = lisp_make_cons(sym, binding->value);
            result = lisp_make_cons(pair, result);
        }
    }
    return result;
}

static LispObject *builtin_list_packages(Lisp *L, LispObject *args, Environment *env)
{
    (void)args;
    (void)env;
    LispObject *packages = NIL;
    for (Package *p = L->packages; p != NULL; p = p->next) {
        packages = lisp_make_cons(lisp_intern(L, p->name->name), packages);
    }
    return packages;
}

void register_packages_builtins(Lisp *L, Environment *env)
{
    REGISTER("in-package", builtin_in_package);
    REGISTER("current-package", builtin_current_package);
    REGISTER("package-symbols", builtin_package_symbols);
    REGISTER("list-packages", builtin_list_packages);
    REGISTER("provide", builtin_provide);
    REGISTER("require", builtin_require);
    REGISTER("provided?", builtin_provided_question);
    REGISTER("export", builtin_export);
    REGISTER("package-exports", builtin_package_exports);
    REGISTER("use-package", builtin_use_package);
}
