#include "../include/lisp.h"
#include "ditty_clock.h"
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif

/* Get current time in nanoseconds */
uint64_t profile_get_time_ns(void)
{
    return ditty_monotonic_ns();
}

/* Find or create profile entry for function */
static ProfileEntry *profile_find_or_create(Lisp *L, const char *function_name)
{
    ProfileEntry *entry = L->profile.entries;
    while (entry != NULL) {
        if (strcmp(entry->function_name, function_name) == 0) {
            return entry;
        }
        entry = entry->next;
    }
    /* Create new entry */
    entry = GC_malloc(sizeof(ProfileEntry));
    entry->function_name = GC_strdup(function_name);
    entry->call_count = 0;
    entry->total_time_ns = 0;
    entry->next = L->profile.entries;
    L->profile.entries = entry;
    return entry;
}

/* Record a function call with elapsed time */
void profile_record(Lisp *L, const char *function_name, uint64_t elapsed_ns)
{
    ProfileEntry *entry = profile_find_or_create(L, function_name);
    entry->call_count++;
    entry->total_time_ns += elapsed_ns;
}

/* Reset profiling data */
void profile_reset(Lisp *L)
{
    L->profile.entries = NULL;
    L->profile.start_time_ns = 0;
}

static inline size_t hash_symbol(Symbol *sym, size_t bucket_count)
{
    uintptr_t h = (uintptr_t)sym;
    h = (h >> 4) * 2654435761u;
    return h & (bucket_count - 1);
}

static void env_resize(Environment *env)
{
    size_t new_count = env->bucket_count * 2;
    struct Binding **new_buckets = GC_malloc(new_count * sizeof(struct Binding *));
    /* GC_malloc zeroes memory, so all buckets start as NULL */

    for (size_t i = 0; i < env->bucket_count; i++) {
        struct Binding *b = env->buckets[i];
        while (b != NULL) {
            struct Binding *next = b->next;
            size_t idx = hash_symbol(b->symbol, new_count);
            b->next = new_buckets[idx];
            new_buckets[idx] = b;
            b = next;
        }
    }
    env->buckets = new_buckets;
    env->bucket_count = new_count;
}

Environment *env_create(Environment *parent)
{
    Environment *env = GC_malloc(sizeof(Environment));
    /* GC_malloc zeroes memory, so inline_buckets are all NULL */
    env->buckets = env->inline_buckets;
    env->bucket_count = ENV_INLINE_BUCKETS;
    env->binding_count = 0;
    env->parent = parent;
    env->L = parent ? parent->L : NULL;
    env->package = parent ? parent->package : NULL;
    env->is_root = 0;
    return env;
}

static Binding *binding_find_one(Environment *env, Symbol *sym)
{
    size_t idx = hash_symbol(sym, env->bucket_count);
    for (Binding *binding = env->buckets[idx]; binding != NULL; binding = binding->next) {
        if (binding->symbol == sym)
            return binding;
    }
    return NULL;
}

static Binding *binding_define_one(Environment *env, Symbol *sym, LispObject *value,
                                   const char *docstring, Package *owner)
{
    Binding *binding = binding_find_one(env, sym);
    if (binding != NULL) {
        binding->value = value;
        binding->docstring = docstring ? GC_strdup(docstring) : NULL;
        binding->owner = owner;
        return binding;
    }

    /* Resize if load factor exceeded (> 3/4) */
    if (env->binding_count * 4 >= env->bucket_count * 3) {
        env_resize(env);
    }
    size_t idx = hash_symbol(sym, env->bucket_count);
    binding = GC_malloc(sizeof(Binding));
    binding->symbol = sym;
    binding->value = value;
    binding->docstring = docstring ? GC_strdup(docstring) : NULL;
    binding->owner = owner;
    binding->next = env->buckets[idx];
    env->buckets[idx] = binding;
    env->binding_count++;
    return binding;
}

Binding *env_define_local(Environment *env, Symbol *sym, LispObject *value, const char *docstring)
{
    Binding *binding = binding_define_one(env, sym, value, docstring, NULL);
    if (env != NULL && env->is_root && sym == LISP_SYM_VAL(sym_star_package_star) &&
        value != NULL && LISP_TYPE(value) == LISP_SYMBOL && env->L != NULL) {
        env->package = lisp_package_ensure(env->L, LISP_SYM_VAL(value));
    }
    return binding;
}

void env_define(Environment *env, Symbol *sym, LispObject *value, Symbol *package)
{
    if (env == NULL)
        return;
    if (package != NULL && env->L != NULL) {
        Package *pkg = lisp_package_ensure(env->L, package);
        lisp_package_define(pkg, sym, value, NULL);
        return;
    }
    env_define_local(env, sym, value, NULL);
}

Binding *env_lookup_local(Environment *env, Symbol *sym)
{
    while (env != NULL) {
        Binding *binding = binding_find_one(env, sym);
        if (binding != NULL)
            return binding;
        env = env->parent;
    }
    return NULL;
}

LispObject *env_lookup(Environment *env, Symbol *sym)
{
    if (env != NULL && env->L != NULL)
        return lisp_resolve_value(env->L, env, sym);
    Binding *binding = env_lookup_local(env, sym);
    return binding ? binding->value : NULL;
}

/* ---- Package registry and package-aware lookup ---- */

Package *lisp_package_find(Lisp *L, const char *name)
{
    if (L == NULL || name == NULL)
        return NULL;
    for (Package *p = L->packages; p != NULL; p = p->next) {
        if (strcmp(p->name->name, name) == 0)
            return p;
    }
    return NULL;
}

Package *lisp_package_find_symbol(Lisp *L, Symbol *name)
{
    if (L == NULL || name == NULL)
        return NULL;
    return lisp_package_find(L, name->name);
}

Package *lisp_package_ensure(Lisp *L, Symbol *name)
{
    if (L == NULL || name == NULL)
        return NULL;
    /* Package names are unqualified interned symbols. */
    Symbol *plain = LISP_SYM_VAL(lisp_intern(L, name->name));
    Package *p = lisp_package_find_symbol(L, plain);
    if (p != NULL)
        return p;

    p = GC_malloc(sizeof(Package));
    p->name = plain;
    p->bindings = env_create(NULL);
    p->bindings->L = L;
    p->bindings->package = NULL;
    p->exports = NIL;
    p->uses = NIL;
    p->exports_all = 0;
    p->sealed = 0;
    p->host_module = 0;
    p->next = L->packages;
    L->packages = p;
    return p;
}

Package *lisp_package_ensure_named(Lisp *L, const char *name)
{
    if (L == NULL || name == NULL)
        return NULL;
    return lisp_package_ensure(L, LISP_SYM_VAL(lisp_intern(L, name)));
}

Package *lisp_core_package(Lisp *L)
{
    if (L == NULL)
        return NULL;
    for (Package *p = L->packages; p != NULL; p = p->next) {
        if (p->name == pkg_core)
            return p;
    }
    return lisp_package_find(L, "core");
}

Package *lisp_user_package(Lisp *L)
{
    if (L == NULL)
        return NULL;
    for (Package *p = L->packages; p != NULL; p = p->next) {
        if (p->name == pkg_user)
            return p;
    }
    return lisp_package_find(L, "user");
}

void lisp_packages_init(Lisp *L)
{
    if (L == NULL)
        return;
    Package *core = lisp_package_ensure_named(L, "core");
    Package *user = lisp_package_ensure_named(L, "user");
    core->exports_all = 1;
    /* Core is sealed after the standard library has been loaded; both exist
     * as packages before any builtin is registered. */
    (void)user;
}

Package *lisp_code_package(Lisp *L, Environment *env)
{
    if (L == NULL)
        return NULL;
    for (Environment *e = env; e != NULL; e = e->parent) {
        if (e->package != NULL)
            return e->package;
    }
    if (L->env != NULL && L->env->package != NULL)
        return L->env->package;
    Symbol *pkg_sym = env_current_package(env ? env : L->env);
    return lisp_package_ensure(L, pkg_sym);
}

Binding *lisp_package_lookup(Package *pkg, Symbol *sym)
{
    if (pkg == NULL || pkg->bindings == NULL || sym == NULL)
        return NULL;
    return binding_find_one(pkg->bindings, sym);
}

Binding *lisp_package_define(Package *pkg, Symbol *sym, LispObject *value, const char *docstring)
{
    if (pkg == NULL || pkg->bindings == NULL)
        return NULL;
    return binding_define_one(pkg->bindings, sym, value, docstring, pkg);
}

int lisp_package_is_exported(Lisp *L, Package *pkg, Symbol *sym)
{
    if (pkg == NULL || sym == NULL)
        return 0;
    if (pkg->exports_all)
        return 1;
    if (pkg == lisp_core_package(L))
        return 1;
    Symbol *root = lisp_symbol_root(sym);
    for (LispObject *e = pkg->exports; e != NIL && e != NULL && LISP_TYPE(e) == LISP_CONS;
         e = lisp_cdr(e)) {
        LispObject *item = lisp_car(e);
        if (item != NULL && LISP_TYPE(item) == LISP_SYMBOL &&
            lisp_symbol_root(LISP_SYM_VAL(item)) == root)
            return 1;
    }
    return 0;
}

void lisp_package_export(Lisp *L, Package *pkg, Symbol *sym)
{
    if (L == NULL || pkg == NULL || sym == NULL)
        return;
    Symbol *plain = lisp_symbol_root(sym);
    for (LispObject *e = pkg->exports; e != NIL && e != NULL && LISP_TYPE(e) == LISP_CONS;
         e = lisp_cdr(e)) {
        LispObject *item = lisp_car(e);
        if (item != NULL && LISP_TYPE(item) == LISP_SYMBOL &&
            lisp_symbol_root(LISP_SYM_VAL(item)) == plain)
            return;
    }
    LispObject *name_obj = lisp_intern(L, plain->name);
    pkg->exports = lisp_make_cons(name_obj, pkg->exports);
}

/* Resolve an unqualified symbol: local chain, own package, used packages,
 * then core. */
static Binding *lookup_unqualified(Lisp *L, Environment *env, Package *pkg, Symbol *sym)
{
    Binding *b = env_lookup_local(env, sym);
    if (b != NULL)
        return b;
    if (pkg != NULL) {
        b = lisp_package_lookup(pkg, sym);
        if (b != NULL)
            return b;
        for (LispObject *u = pkg->uses; u != NIL && u != NULL && LISP_TYPE(u) == LISP_CONS;
             u = lisp_cdr(u)) {
            LispObject *name_obj = lisp_car(u);
            if (name_obj == NULL || LISP_TYPE(name_obj) != LISP_SYMBOL)
                continue;
            Package *used = lisp_package_find_symbol(L, LISP_SYM_VAL(name_obj));
            if (used == NULL || used == pkg)
                continue;
            if (!lisp_package_is_exported(L, used, sym))
                continue;
            b = lisp_package_lookup(used, sym);
            if (b != NULL)
                return b;
        }
    }
    Package *core = lisp_core_package(L);
    if (core != NULL && core != pkg) {
        b = lisp_package_lookup(core, sym);
        if (b != NULL)
            return b;
    }
    return NULL;
}

/* Resolve pkg:name / pkg::name, including a literal qualified-symbol binding
 * in the current lexical/package scope (for names that contain a colon). */
static Binding *lookup_qualified(Lisp *L, Environment *env, Package *pkg, Symbol *sym)
{
    Binding *b = env_lookup_local(env, sym);
    if (b != NULL)
        return b;
    if (pkg != NULL) {
        b = lisp_package_lookup(pkg, sym);
        if (b != NULL)
            return b;
    }
    Package *target = lisp_package_find(L, sym->namespace);
    if (target == NULL)
        return NULL;
    Symbol *plain = LISP_SYM_VAL(lisp_intern(L, sym->name));
    if (!sym->namespace_private && !lisp_package_is_exported(L, target, plain))
        return NULL;
    return lisp_package_lookup(target, plain);
}

Binding *lisp_resolve_binding(Lisp *L, Environment *env, Symbol *sym)
{
    if (L == NULL || sym == NULL)
        return NULL;
    Package *pkg = lisp_code_package(L, env);
    while (sym != NULL) {
        Binding *b = (sym->namespace != NULL)
                         ? lookup_qualified(L, env, pkg, sym)
                         : lookup_unqualified(L, env, pkg, sym);
        if (b != NULL)
            return b;
        if (sym->base == NULL || LISP_TYPE(sym->base) != LISP_SYMBOL)
            return NULL;
        env = sym->scope;
        if (env == NULL)
            return NULL;
        pkg = sym->package;
        if (pkg == NULL)
            pkg = lisp_code_package(L, env);
        sym = LISP_SYM_VAL(sym->base);
    }
    return NULL;
}

LispObject *lisp_resolve_value(Lisp *L, Environment *env, Symbol *sym)
{
    Binding *b = lisp_resolve_binding(L, env, sym);
    return b ? b->value : NULL;
}

const char *lisp_resolve_documentation(Lisp *L, Environment *env, Symbol *sym)
{
    if (L == NULL || sym == NULL)
        return NULL;
    Binding *b = lisp_resolve_binding(L, env, sym);
    if (b != NULL) {
        if (b->docstring != NULL)
            return b->docstring;
        LispObject *value = b->value;
        if (value != NULL && value != NIL) {
            if (LISP_TYPE(value) == LISP_LAMBDA && LISP_LAMBDA_DOCSTRING(value) != NULL)
                return LISP_LAMBDA_DOCSTRING(value);
            if (LISP_TYPE(value) == LISP_MACRO && LISP_MACRO_DOCSTRING(value) != NULL)
                return LISP_MACRO_DOCSTRING(value);
        }
        return NULL;
    }
    /* Special forms and syntax keywords carry docs on their symbols. */
    Symbol *root = lisp_symbol_root(sym);
    if (root != NULL && root->docstring != NULL)
        return root->docstring;
    return NULL;
}

LispObject *lisp_symbol_object(Lisp *L, Symbol *sym)
{
    if (sym == NULL)
        return NULL;
    if (sym->base != NULL)
        sym = lisp_symbol_root(sym);
    if (sym->namespace != NULL)
        return lisp_intern_qualified_ex(L, sym->namespace, sym->name, sym->namespace_private);
    return lisp_intern(L, sym->name);
}

LispObject *env_lookup_symbol(Environment *env, Symbol *sym)
{
    if (env != NULL && env->L != NULL)
        return lisp_resolve_value(env->L, env, sym);
    return env_lookup(env, sym);
}

int env_set_symbol(Environment *env, Symbol *sym, LispObject *value)
{
    if (env == NULL || sym == NULL)
        return 0;
    if (env->L != NULL) {
        Binding *b = lisp_resolve_binding(env->L, env, sym);
        if (b != NULL) {
            b->value = value;
            return 1;
        }
        return 0;
    }
    return env_set(env, sym, value);
}

LispObject *env_lookup_in_package(Environment *env, Symbol *sym, Symbol *package)
{
    if (env == NULL || env->L == NULL)
        return NULL;
    Package *pkg = lisp_package_find_symbol(env->L, package);
    if (pkg == NULL)
        return NULL;
    Binding *b = lisp_package_lookup(pkg, sym);
    return b ? b->value : NULL;
}

Symbol *env_current_package(Environment *env)
{
    Lisp *L = env ? env->L : NULL;
    if (L != NULL && L->env != NULL && L->env->package != NULL)
        return L->env->package->name;
    LispObject *val = env_lookup(env, LISP_SYM_VAL(sym_star_package_star));
    if (val != NULL && LISP_TYPE(val) == LISP_SYMBOL)
        return LISP_SYM_VAL(val);
    return pkg_core;
}

void lisp_set_current_package(Lisp *L, Symbol *pkg_name)
{
    if (L == NULL || pkg_name == NULL)
        return;
    Symbol *plain = LISP_SYM_VAL(lisp_intern(L, pkg_name->name));
    Package *pkg = lisp_package_ensure(L, plain);
    LispObject *pkg_obj = lisp_intern(L, plain->name);
    if (L->env != NULL) {
        L->env->package = pkg;
        Binding *b = binding_find_one(L->env, LISP_SYM_VAL(sym_star_package_star));
        if (b != NULL)
            b->value = pkg_obj;
        else
            binding_define_one(L->env, LISP_SYM_VAL(sym_star_package_star), pkg_obj, NULL, NULL);
    }
}

int env_set(Environment *env, Symbol *sym, LispObject *value)
{
    /* Look for binding in current or parent environments */
    while (env != NULL) {
        size_t idx = hash_symbol(sym, env->bucket_count);
        struct Binding *binding = env->buckets[idx];
        while (binding != NULL) {
            if (binding->symbol == sym) {
                binding->value = value;
                /* *package* is the sole dynamic variable that also drives
                 * top-level code resolution. */
                if (env->is_root && sym == LISP_SYM_VAL(sym_star_package_star) &&
                    value != NULL && LISP_TYPE(value) == LISP_SYMBOL && env->L != NULL) {
                    env->L->env->package = lisp_package_ensure(env->L, LISP_SYM_VAL(value));
                }
                return 1; /* Successfully updated */
            }
            binding = binding->next;
        }
        env = env->parent;
    }
    return 0; /* Variable not found */
}

int env_set_in_package(Environment *env, Symbol *sym, Symbol *package, LispObject *value)
{
    if (env == NULL || env->L == NULL)
        return 0;
    Package *pkg = lisp_package_find_symbol(env->L, package);
    if (pkg == NULL)
        return 0;
    Binding *b = lisp_package_lookup(pkg, sym);
    if (b == NULL)
        return 0;
    b->value = value;
    return 1;
}

void env_free(Environment *env)
{
    /* GC handles cleanup automatically */
    /* We don't need to free individual bindings or the environment */
    (void)env; /* Suppress unused parameter warning */
}

/* Call stack functions. The call stack lives on the interpreter (L): it
 * describes what is currently active, not what env is reachable. */
void push_call_frame_context(Lisp *L, const char *function_name, Environment *closure,
                             Package *package)
{
    CallStackFrame *frame;
    if (L->frame_free_list != NULL) {
        frame = L->frame_free_list;
        L->frame_free_list = frame->parent;
    } else {
        frame = GC_malloc(sizeof(CallStackFrame));
    }
    frame->function_name = (char *)function_name;
    frame->parent = L->call_stack;
    frame->entry_time_ns = 0;
    frame->closure = closure;
    frame->package = package;

    if (L->profile.enabled) {
        frame->entry_time_ns = profile_get_time_ns();
    }

    L->call_stack = frame;
    L->call_stack_depth++;
}

void push_call_frame_closure(Lisp *L, const char *function_name, Environment *closure)
{
    push_call_frame_context(L, function_name, closure, NULL);
}

void push_call_frame(Lisp *L, const char *function_name)
{
    push_call_frame_context(L, function_name, NULL, NULL);
}

void pop_call_frame(Lisp *L)
{
    if (L->call_stack != NULL) {
        if (L->profile.enabled && L->call_stack->entry_time_ns != 0) {
            uint64_t elapsed = profile_get_time_ns() - L->call_stack->entry_time_ns;
            profile_record(L, L->call_stack->function_name, elapsed);
        }
        CallStackFrame *frame = L->call_stack;
        L->call_stack = frame->parent;
        if (L->call_stack_depth > 0)
            L->call_stack_depth--;
        frame->parent = L->frame_free_list;
        L->frame_free_list = frame;
    }
}

LispObject *capture_call_stack(Lisp *L)
{
    LispObject *stack = NIL;
    CallStackFrame *frame = L->call_stack;
    int depth = 0;
    const int MAX_STACK_DEPTH = 20;

    /* Traverse and collect frames */
    while (frame != NULL && depth < MAX_STACK_DEPTH) {
        stack = lisp_make_cons(lisp_make_string(frame->function_name), stack);
        frame = frame->parent;
        depth++;
    }

    /* Reverse the list to get chronological order */
    LispObject *reversed = NIL;
    LispObject *current = stack;
    while (current != NIL && LISP_TYPE(current) == LISP_CONS) {
        reversed = lisp_make_cons(lisp_car(current), reversed);
        current = lisp_cdr(current);
    }

    return reversed;
}
