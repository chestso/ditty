#include "builtins_internal.h"

static LispObject *builtin_symbol_to_string(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("symbol->string");
    LispObject *arg = lisp_car(args);
    if (LISP_TYPE(arg) != LISP_SYMBOL) {
        return lisp_raise_typed(L, sym_type_error, "symbol->string requires a symbol argument");
    }
    Symbol *sym = lisp_symbol_root(LISP_SYM_VAL(arg));
    if (sym->namespace != NULL) {
        size_t ns_len = strlen(sym->namespace);
        size_t name_len = strlen(sym->name);
        size_t sep_len = sym->namespace_private ? 2 : 1;
        char *full = GC_malloc(ns_len + sep_len + name_len + 1);
        memcpy(full, sym->namespace, ns_len);
        full[ns_len] = ':';
        if (sym->namespace_private)
            full[ns_len + 1] = ':';
        memcpy(full + ns_len + sep_len, sym->name, name_len);
        full[ns_len + sep_len + name_len] = '\0';
        return lisp_make_string(full);
    }
    return lisp_make_string(sym->name);
}

static LispObject *builtin_string_to_symbol(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("string->symbol");
    LispObject *arg = lisp_car(args);
    if (LISP_TYPE(arg) != LISP_STRING) {
        return lisp_raise_typed(L, sym_type_error, "string->symbol requires a string argument");
    }
    return lisp_intern(L, LISP_STR_VAL(arg));
}

static LispObject *builtin_keyword_name(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("keyword-name");
    LispObject *arg = lisp_car(args);
    if (LISP_TYPE(arg) != LISP_KEYWORD) {
        return lisp_raise_typed(L, sym_type_error, "keyword-name requires a keyword argument");
    }
    /* Return name without the leading colon */
    const char *name = LISP_SYM_VAL(arg)->name;
    if (name[0] == ':') {
        return lisp_make_string(name + 1);
    }
    return lisp_make_string(name);
}

static LispObject *builtin_gensym(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    const char *prefix = "g";
    if (args != NIL) {
        LispObject *arg = lisp_car(args);
        if (LISP_TYPE(arg) != LISP_STRING) {
            return lisp_raise_typed(L, sym_type_error, "gensym: prefix must be a string");
        }
        prefix = LISP_STR_VAL(arg);
    }
    return lisp_make_gensym(L, prefix);
}

void register_symbols_builtins(Lisp *L, Environment *env)
{
    REGISTER("symbol->string", builtin_symbol_to_string);
    REGISTER("string->symbol", builtin_string_to_symbol);
    REGISTER("keyword-name", builtin_keyword_name);
    REGISTER("gensym", builtin_gensym);
}
