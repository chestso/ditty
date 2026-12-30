#include "../include/lisp.h"
#include "../include/file_utils.h"
#include "condition_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* NIL and LISP_TRUE are tagged immediates (NIL = 0x3, LISP_TRUE = 0xB) —
 * see lisp_value.h. No heap objects behind them. */

/* Shared, immutable well-known symbol wrappers (seeded into every
 * interpreter's symbol table on creation). */
static LispObject *sym_core_obj = NULL;
static LispObject *sym_user_obj = NULL;
static int well_known_ready = 0;
static int gc_initialized = 0;

/* Define special form symbol globals (third column ignored) */
#define DEFINE_SYM(c_name, lisp_name, ...) LispObject *c_name = NULL;
SPECIAL_FORMS(DEFINE_SYM)
#undef DEFINE_SYM

/* Non-special-form pre-interned symbols */
LispObject *sym_unquote = NULL;
LispObject *sym_unquote_splicing = NULL;
LispObject *sym_else = NULL;
LispObject *sym_optional = NULL;
LispObject *sym_rest = NULL;
/* Error-type symbols (ERROR_TYPES X-macro) */
#define DEFINE_ERROR_SYM(c_name, lisp_name, ...) LispObject *c_name = NULL;
ERROR_TYPES(DEFINE_ERROR_SYM)
#undef DEFINE_ERROR_SYM
LispObject *sym_star_package_star = NULL;
LispObject *sym_star_features_star = NULL;
LispObject *sym_star_load_path_star = NULL;
LispObject *sym_star_load_pathname_star = NULL;

/* Name array for completion API (third column ignored) */
const char *lisp_special_forms[] = {
#define SF_NAME(c_name, lisp_name, ...) lisp_name,
    SPECIAL_FORMS(SF_NAME)
#undef SF_NAME
        NULL
};
Symbol *pkg_core = NULL;
Symbol *pkg_user = NULL;

/* Special form classification — built from the same X-macro, single source of truth */
typedef struct
{
    const char *name;
    LispObject **sym_ptr;
    SfKind kind;
} SfInfo;

/* Auto-generate the table: each row captures the symbol pointer and its kind */
#define SF_INFO(c_name, lisp_name, kind) \
    { lisp_name, &c_name, kind },

static const SfInfo sf_table[] = {
    SPECIAL_FORMS(SF_INFO)
};
#undef SF_INFO

#define SF_TABLE_COUNT (sizeof(sf_table) / sizeof(sf_table[0]))

int lisp_sf_kind(LispObject *sym)
{
    if (!sym)
        return -1;
    for (size_t i = 0; i < SF_TABLE_COUNT; i++) {
        if (sym == *sf_table[i].sym_ptr)
            return (int)sf_table[i].kind;
    }
    return -1;
}

size_t lisp_sf_count(void)
{
    return SF_TABLE_COUNT;
}

/* Object creation functions */
LispObject *lisp_make_number(double value)
{
    LispObject *obj = GC_malloc_atomic(sizeof(LispObject));
    obj->type = LISP_NUMBER;
    obj->value.number = value;
    return obj;
}

/* Fixnum range: signed values that survive the (n << 3) shift without
 * losing the sign bit. */
#define FIXNUM_MIN ((long long)-(1LL << 60))
#define FIXNUM_MAX ((long long)((1LL << 60) - 1))

LispObject *lisp_make_integer(long long value)
{
    if (value >= FIXNUM_MIN && value <= FIXNUM_MAX) {
        /* Tagged fixnum — no allocation. Shift on the unsigned type: left-shifting
         * a negative signed value is undefined behavior (UBSan traps it). Casting to
         * uintptr_t first is well-defined and yields the identical bit pattern; the
         * decode side (lisp_value.h) uses an arithmetic right shift to recover the sign. */
        return (LispObject *)(((uintptr_t)value << 3) | LISP_TAG_FIXNUM);
    }
    /* Big int falls back to the heap. */
    LispObject *obj = GC_malloc_atomic(sizeof(LispObject));
    obj->type = LISP_INTEGER;
    obj->value.integer = value;
    return obj;
}

LispObject *lisp_make_char(unsigned int codepoint)
{
    /* Codepoint is 21 bits; fits comfortably with a 3-bit tag. */
    return (LispObject *)((uintptr_t)(((uintptr_t)codepoint << 3) | LISP_TAG_CHAR));
}

LispObject *lisp_make_boolean(int value)
{
    return value ? LISP_TRUE : NIL; /* #f is NIL */
}

LispObject *lisp_make_string(const char *value)
{
    LispObject *obj = GC_malloc(sizeof(LispObject));
    obj->type = LISP_STRING;
    obj->value.string = GC_strdup(value);
    return obj;
}

LispObject *lisp_intern(Lisp *L, const char *name)
{
    if (L->symbol_table == NULL) {
        L->symbol_table = lisp_make_hash_table();
    }

    /* Look up symbol in this interpreter's intern table */
    LispObject *name_key = lisp_make_string(name);
    struct HashEntry *entry = hash_table_get_entry(L->symbol_table, name_key);
    if (entry != NULL) {
        return entry->value; /* Return existing symbol */
    }

    /* Create new symbol struct */
    Symbol *sym = GC_malloc(sizeof(Symbol));
    sym->name = GC_strdup(name);
    sym->namespace = NULL;
    sym->docstring = NULL;
    sym->base = NULL;
    sym->scope = NULL;
    sym->package = NULL;
    sym->uninterned = 0;
    sym->namespace_private = 0;

    /* Create LispObject wrapper */
    LispObject *obj = GC_malloc(sizeof(LispObject));
    obj->type = LISP_SYMBOL;
    obj->flags = 0;
    obj->value.symbol = sym;

    /* Add to intern table */
    hash_table_set_entry(L->symbol_table, name_key, obj);

    return obj;
}

LispObject *lisp_intern_qualified_ex(Lisp *L, const char *namespace, const char *name,
                                     int is_private)
{
    if (L->symbol_table == NULL) {
        L->symbol_table = lisp_make_hash_table();
    }

    /* Build the full intern key: "namespace:name" or "namespace::name" */
    size_t ns_len = strlen(namespace);
    size_t name_len = strlen(name);
    size_t sep_len = is_private ? 2 : 1;
    char *full_name = GC_malloc(ns_len + sep_len + name_len + 1);
    memcpy(full_name, namespace, ns_len);
    full_name[ns_len] = ':';
    if (is_private)
        full_name[ns_len + 1] = ':';
    memcpy(full_name + ns_len + sep_len, name, name_len);
    full_name[ns_len + sep_len + name_len] = '\0';

    /* Look up symbol in intern table by the full key */
    LispObject *name_key = lisp_make_string(full_name);
    struct HashEntry *entry = hash_table_get_entry(L->symbol_table, name_key);
    if (entry != NULL) {
        return entry->value; /* Return existing qualified symbol */
    }

    /* Create new symbol struct with namespace field set */
    Symbol *sym = GC_malloc(sizeof(Symbol));
    sym->name = GC_strdup(name);
    sym->namespace = GC_strdup(namespace);
    sym->docstring = NULL;
    sym->base = NULL;
    sym->scope = NULL;
    sym->package = NULL;
    sym->uninterned = 0;
    sym->namespace_private = is_private ? 1 : 0;

    /* Create LispObject wrapper */
    LispObject *obj = GC_malloc(sizeof(LispObject));
    obj->type = LISP_SYMBOL;
    obj->flags = 0;
    obj->value.symbol = sym;

    /* Add to intern table under the full key */
    hash_table_set_entry(L->symbol_table, name_key, obj);

    return obj;
}

LispObject *lisp_intern_qualified(Lisp *L, const char *namespace, const char *name)
{
    return lisp_intern_qualified_ex(L, namespace, name, 0);
}

void lisp_set_docstring(Lisp *L, const char *name, const char *docstring)
{
    LispObject *sym = lisp_intern(L, name);
    LISP_SYM_VAL(sym)->docstring = GC_strdup(docstring);
}

LispObject *lisp_make_symbol(Lisp *L, const char *name)
{
    return lisp_intern(L, name);
}

/* Build an uninterned symbol wrapper around NAME. */
static LispObject *make_uninterned_symbol(const char *name)
{
    Symbol *sym = GC_malloc(sizeof(Symbol));
    sym->name = GC_strdup(name);
    sym->namespace = NULL;
    sym->docstring = NULL;
    sym->base = NULL;
    sym->scope = NULL;
    sym->package = NULL;
    sym->uninterned = 1;
    sym->namespace_private = 0;

    LispObject *obj = GC_malloc(sizeof(LispObject));
    obj->type = LISP_SYMBOL;
    obj->flags = 0;
    obj->value.symbol = sym;
    return obj;
}

LispObject *lisp_make_alias_symbol(Lisp *L, LispObject *base, Environment *scope)
{
    (void)L;
    Symbol *base_sym = (base != NULL && LISP_TYPE(base) == LISP_SYMBOL) ? LISP_SYM_VAL(base) : NULL;
    Symbol *sym = GC_malloc(sizeof(Symbol));
    /* Alias names print as the original name; the chain keeps identity. */
    sym->name = base_sym ? base_sym->name : "";
    sym->namespace = NULL;
    sym->docstring = NULL;
    sym->base = base;
    sym->scope = scope;
    sym->package = NULL;
    sym->uninterned = 1;
    sym->namespace_private = 0;

    LispObject *obj = GC_malloc(sizeof(LispObject));
    obj->type = LISP_SYMBOL;
    obj->flags = 0;
    obj->value.symbol = sym;
    return obj;
}

LispObject *lisp_make_gensym(Lisp *L, const char *prefix)
{
    if (prefix == NULL)
        prefix = "g";
    L->gensym_counter++;
    unsigned long long n = L->gensym_counter;
    /* Decimal digits of n (max 20) + prefix + NUL. */
    size_t len = strlen(prefix) + 24;
    char *name = GC_malloc(len);
    snprintf(name, len, "%s%llu", prefix, n);
    return make_uninterned_symbol(name);
}

LispObject *lisp_make_keyword(Lisp *L, const char *name)
{
    if (L->keyword_table == NULL) {
        L->keyword_table = lisp_make_hash_table();
    }

    /* Look up keyword in this interpreter's intern table */
    LispObject *name_key = lisp_make_string(name);
    struct HashEntry *entry = hash_table_get_entry(L->keyword_table, name_key);
    if (entry != NULL) {
        return entry->value; /* Return existing keyword */
    }

    /* Create new symbol struct for keyword (reuses Symbol struct) */
    Symbol *sym = GC_malloc(sizeof(Symbol));
    sym->name = GC_strdup(name);
    sym->namespace = NULL;
    sym->docstring = NULL;
    sym->base = NULL;
    sym->scope = NULL;
    sym->package = NULL;
    sym->uninterned = 0;
    sym->namespace_private = 0;

    /* Create LispObject wrapper with LISP_KEYWORD type */
    LispObject *obj = GC_malloc(sizeof(LispObject));
    obj->type = LISP_KEYWORD;
    obj->flags = 0;
    obj->value.symbol = sym;

    /* Add to intern table */
    hash_table_set_entry(L->keyword_table, name_key, obj);

    return obj;
}

LispObject *lisp_make_cons(LispObject *car, LispObject *cdr)
{
    LispObject *obj = GC_malloc(sizeof(LispObject));
    obj->type = LISP_CONS;
    obj->flags = (lisp_object_has_alias(car) || lisp_object_has_alias(cdr))
                     ? LISP_FLAG_HAS_ALIAS
                     : 0;
    obj->value.cons.car = car;
    obj->value.cons.cdr = cdr;
    return obj;
}

void lisp_mark_cons_chain(LispObject *list)
{
    while (list != NULL && list != NIL && LISP_TYPE(list) == LISP_CONS) {
        LISP_OBJECT_FLAGS(list) |= LISP_FLAG_HAS_ALIAS;
        list = LISP_CDR(list);
    }
}

/* Pure error constructor: builds the object only. No stack trace is
 * captured (lisp_raise does that at the signal point) and nothing is
 * signaled. Used by the reader, which returns parse results as values, and
 * by the lisp_raise* family. */
LispObject *lisp_make_typed_error(LispObject *error_type, const char *message, LispObject *data)
{
    LispObject *obj = GC_malloc(sizeof(LispObject));
    obj->type = LISP_ERROR;
    obj->value.error_with_stack = GC_malloc(sizeof(ErrorInfo));
    LISP_ERROR_TYPE(obj) = error_type;
    LISP_ERROR_MESSAGE(obj) = GC_strdup(message);
    LISP_ERROR_DATA(obj) = data;
    LISP_ERROR_STACK_TRACE(obj) = NIL;
    return obj;
}

LispObject *lisp_make_builtin(BuiltinFunc func, const char *name)
{
    LispObject *obj = GC_malloc(sizeof(LispObject));
    obj->type = LISP_BUILTIN;
    obj->value.builtin.func = func;
    obj->value.builtin.name = name;
    return obj;
}

LispObject *lisp_make_lambda(LispObject *params, LispObject *body, Environment *closure, const char *name)
{
    LispObject *obj = GC_malloc(sizeof(LispObject));
    obj->type = LISP_LAMBDA;
    obj->value.lambda = GC_malloc(sizeof(LambdaInfo));
    LISP_LAMBDA_PARAMS(obj) = params;
    LISP_LAMBDA_REQUIRED_PARAMS(obj) = params; /* For backward compat: all params are required */
    LISP_LAMBDA_OPTIONAL_PARAMS(obj) = NIL;
    LISP_LAMBDA_OPTIONAL_DEFAULTS(obj) = NIL;
    LISP_LAMBDA_REST_PARAM(obj) = NULL;
    LISP_LAMBDA_REQUIRED_COUNT(obj) = 0; /* Will be computed during apply */
    LISP_LAMBDA_OPTIONAL_COUNT(obj) = 0;
    LISP_LAMBDA_BODY(obj) = body;
    LISP_LAMBDA_CLOSURE(obj) = closure;
    LISP_LAMBDA_PACKAGE(obj) = NULL;
    LISP_LAMBDA_NAME(obj) = name ? GC_strdup(name) : NULL;
    LISP_LAMBDA_DOCSTRING(obj) = NULL;
    return obj;
}

LispObject *lisp_make_lambda_ext(LispObject *params, LispObject *required_params, LispObject *optional_params,
                                 LispObject *optional_defaults, LispObject *rest_param, int required_count,
                                 int optional_count, LispObject *body, Environment *closure, const char *name)
{
    LispObject *obj = GC_malloc(sizeof(LispObject));
    obj->type = LISP_LAMBDA;
    obj->value.lambda = GC_malloc(sizeof(LambdaInfo));
    LISP_LAMBDA_PARAMS(obj) = params;
    LISP_LAMBDA_REQUIRED_PARAMS(obj) = required_params;
    LISP_LAMBDA_OPTIONAL_PARAMS(obj) = optional_params;
    LISP_LAMBDA_OPTIONAL_DEFAULTS(obj) = optional_defaults ? optional_defaults : NIL;
    LISP_LAMBDA_REST_PARAM(obj) = rest_param;
    LISP_LAMBDA_REQUIRED_COUNT(obj) = required_count;
    LISP_LAMBDA_OPTIONAL_COUNT(obj) = optional_count;
    LISP_LAMBDA_BODY(obj) = body;
    LISP_LAMBDA_CLOSURE(obj) = closure;
    LISP_LAMBDA_PACKAGE(obj) = NULL;
    LISP_LAMBDA_NAME(obj) = name ? GC_strdup(name) : NULL;
    LISP_LAMBDA_DOCSTRING(obj) = NULL;
    return obj;
}

LispObject *lisp_make_macro(LispObject *params, LispObject *body, Environment *closure, const char *name)
{
    LispObject *obj = GC_malloc(sizeof(LispObject));
    obj->type = LISP_MACRO;
    obj->value.macro = GC_malloc(sizeof(MacroInfo));
    LISP_MACRO_PARAMS(obj) = params;
    LISP_MACRO_BODY(obj) = body;
    LISP_MACRO_CLOSURE(obj) = closure;
    LISP_MACRO_PACKAGE(obj) = NULL;
    LISP_MACRO_NAME(obj) = name ? GC_strdup(name) : NULL;
    LISP_MACRO_DOCSTRING(obj) = NULL;
    return obj;
}

LispObject *lisp_make_tail_call(LispObject *func, LispObject *args)
{
    LispObject *obj = GC_malloc(sizeof(LispObject));
    obj->type = LISP_TAIL_CALL;
    obj->value.tail_call.func = func;
    obj->value.tail_call.args = args;
    return obj;
}

LispObject *lisp_make_string_port(const char *str)
{
    LispObject *obj = GC_malloc(sizeof(LispObject));
    obj->type = LISP_STRING_PORT;
    obj->value.string_port = GC_malloc(sizeof(StringPortInfo));
    obj->value.string_port->buffer = GC_strdup(str);
    obj->value.string_port->byte_len = strlen(str);
    obj->value.string_port->char_len = utf8_strlen(str);
    obj->value.string_port->byte_pos = 0;
    obj->value.string_port->char_pos = 0;
    obj->value.string_port->capacity = obj->value.string_port->byte_len + 1;
    obj->value.string_port->is_output = 0;
    return obj;
}

/* Create a writable (output) string port backed by a growable GC buffer. */
LispObject *lisp_make_output_string_port(void)
{
    LispObject *obj = GC_malloc(sizeof(LispObject));
    obj->type = LISP_STRING_PORT;
    obj->value.string_port = GC_malloc(sizeof(StringPortInfo));
    size_t cap = 64;
    obj->value.string_port->buffer = GC_malloc(cap);
    obj->value.string_port->buffer[0] = '\0';
    obj->value.string_port->byte_len = 0;
    obj->value.string_port->char_len = 0;
    obj->value.string_port->byte_pos = 0;
    obj->value.string_port->char_pos = 0;
    obj->value.string_port->capacity = cap;
    obj->value.string_port->is_output = 1;
    return obj;
}

/* Append UTF-8 bytes to an output string port, growing the buffer by doubling.
 * Keeps a trailing NUL so the buffer stays a valid C string. */
int lisp_string_port_write(LispObject *port, const char *data, size_t byte_len,
                           size_t char_count)
{
    StringPortInfo *sp = port->value.string_port;
    size_t needed = sp->byte_len + byte_len + 1;
    if (needed > sp->capacity) {
        size_t newcap = sp->capacity ? sp->capacity : 64;
        while (newcap < needed) {
            newcap *= 2;
        }
        char *nb = GC_realloc(sp->buffer, newcap);
        if (!nb) {
            return -1;
        }
        sp->buffer = nb;
        sp->capacity = newcap;
    }
    memcpy(sp->buffer + sp->byte_len, data, byte_len);
    sp->byte_len += byte_len;
    sp->buffer[sp->byte_len] = '\0';
    sp->char_len += char_count;
    return 0;
}

/* PCRE2's compiled pattern is allocated outside Boehm GC, so the wrapping
 * LispObject installs a finalizer to release it when the wrapper becomes
 * unreachable. */
static void regex_finalizer(void *obj, void *cd)
{
    (void)cd;
    LispObject *r = obj;
    if (LISP_REGEX_CODE(r) != NULL) {
        pcre2_code_free(LISP_REGEX_CODE(r));
        r->value.regex.code = NULL;
    }
}

LispObject *lisp_make_regex(pcre2_code *code)
{
    LispObject *obj = GC_malloc(sizeof(LispObject));
    obj->type = LISP_REGEX;
    obj->value.regex.code = code;
    GC_register_finalizer(obj, regex_finalizer, NULL, NULL, NULL);
    return obj;
}

/* Object utilities */
int lisp_is_truthy(LispObject *obj)
{
    /* Traditional Lisp semantics: only nil is false, everything else is true */
    if (obj == NULL || obj == NIL) {
        return 0;
    }

    if (LISP_TYPE(obj) == LISP_NIL) {
        return 0;
    }

    /* Boolean false (#f) is falsy (since #f == nil) */
    if (LISP_TYPE(obj) == LISP_BOOLEAN && LISP_BOOL_VAL(obj) == 0) {
        return 0;
    }

    /* Everything else is truthy, including:
     * - Integer 0
     * - Float 0.0
     * - Empty strings ""
     * - Empty vectors
     * - Empty hash tables
     */
    return 1;
}

int lisp_is_list(LispObject *obj)
{
    if (obj == NIL)
        return 1;
    if (LISP_TYPE(obj) != LISP_CONS)
        return 0;

    while (obj != NIL && LISP_TYPE(obj) == LISP_CONS) {
        obj = LISP_CDR(obj);
    }

    return (obj == NIL);
}

int lisp_is_callable(LispObject *obj)
{
    return obj != NULL && obj != NIL &&
           (LISP_TYPE(obj) == LISP_BUILTIN || LISP_TYPE(obj) == LISP_LAMBDA);
}

size_t lisp_list_length(LispObject *list)
{
    size_t len = 0;
    while (list != NIL && LISP_TYPE(list) == LISP_CONS) {
        len++;
        list = LISP_CDR(list);
    }
    return len;
}

LispObject *lisp_make_vector(size_t capacity)
{
    LispObject *obj = GC_malloc(sizeof(LispObject));
    obj->type = LISP_VECTOR;
    obj->flags = 0;
    obj->value.vector = GC_malloc(sizeof(VectorInfo));
    LISP_VECTOR_CAPACITY(obj) = capacity > 0 ? capacity : 8;
    LISP_VECTOR_SIZE(obj) = 0;
    LISP_VECTOR_ITEMS(obj) = GC_malloc(sizeof(LispObject *) * LISP_VECTOR_CAPACITY(obj));
    /* Initialize to NULL */
    for (size_t i = 0; i < LISP_VECTOR_CAPACITY(obj); i++) {
        LISP_VECTOR_ITEMS(obj)
        [i] = NIL;
    }
    return obj;
}

LispObject *lisp_make_bytevector(size_t length)
{
    LispObject *obj = GC_malloc(sizeof(LispObject));
    obj->type = LISP_BYTEVECTOR;
    obj->value.bytevector.len = length;
    obj->value.bytevector.data = NULL;
    if (length > 0) {
        obj->value.bytevector.data = GC_malloc_atomic(length);
        memset(obj->value.bytevector.data, 0, length);
    }
    return obj;
}

LispObject *lisp_make_hash_table(void)
{
    LispObject *obj = GC_malloc(sizeof(LispObject));
    obj->type = LISP_HASH_TABLE;
    obj->value.hash_table = GC_malloc(sizeof(HashTableInfo));
    LISP_HT_CAPACITY(obj) = 16;
    LISP_HT_BUCKET_COUNT(obj) = 16;
    LISP_HT_ENTRY_COUNT(obj) = 0;
    LISP_HT_BUCKETS(obj) = GC_malloc(sizeof(void *) * 16);
    /* Initialize buckets to NULL */
    for (size_t i = 0; i < 16; i++) {
        ((void **)LISP_HT_BUCKETS(obj))[i] = NULL;
    }
    return obj;
}

/* Copy plain data into DST's interpreter. MAP records already-copied
 * compound objects so shared structure and cycles survive. */
static LispObject *lisp_copy_value(Lisp *dst, LispObject *value, LispObject *map)
{
    if (value == NULL)
        return NIL;

    switch (LISP_TYPE(value)) {
    case LISP_NIL:
    case LISP_BOOLEAN:
        return value;
    case LISP_INTEGER:
        return lisp_make_integer(LISP_INT_VAL(value));
    case LISP_NUMBER:
        return lisp_make_number(LISP_NUM_VAL(value));
    case LISP_CHAR:
        return lisp_make_char(LISP_CHAR_VAL(value));
    case LISP_STRING:
        return lisp_make_string(LISP_STR_VAL(value));
    case LISP_SYMBOL:
    {
        Symbol *sym = LISP_SYM_VAL(value);
        if (sym->base != NULL) {
            /* Aliases belong to code in their source interpreter; plain
             * data crosses as the original symbol. */
            return lisp_copy_value(dst, lisp_symbol_original(value), map);
        }
        if (sym->uninterned) {
            /* Preserve gensym identity: do not intern the copied name, and
             * keep repeated occurrences mapped to the same copied symbol. */
            struct HashEntry *entry = hash_table_get_entry(map, value);
            if (entry != NULL)
                return entry->value;
            LispObject *copy = make_uninterned_symbol(sym->name);
            hash_table_set_entry(map, value, copy);
            return copy;
        }
        if (sym->namespace != NULL)
            return lisp_intern_qualified_ex(dst, sym->namespace, sym->name,
                                            sym->namespace_private);
        return lisp_intern(dst, sym->name);
    }
    case LISP_KEYWORD:
        return lisp_make_keyword(dst, LISP_SYM_VAL(value)->name);
    case LISP_BYTEVECTOR:
    {
        size_t len = LISP_BYTEVECTOR_LEN(value);
        LispObject *copy = lisp_make_bytevector(len);
        if (len > 0)
            memcpy(LISP_BYTEVECTOR_DATA(copy), LISP_BYTEVECTOR_DATA(value), len);
        return copy;
    }
    case LISP_CONS:
    {
        struct HashEntry *entry = hash_table_get_entry(map, value);
        if (entry != NULL)
            return entry->value;
        LispObject *copy = lisp_make_cons(NIL, NIL);
        hash_table_set_entry(map, value, copy);
        LispObject *car = lisp_copy_value(dst, LISP_CAR(value), map);
        if (car == NULL)
            return NULL;
        LispObject *cdr = lisp_copy_value(dst, LISP_CDR(value), map);
        if (cdr == NULL)
            return NULL;
        LISP_CAR(copy) = car;
        LISP_CDR(copy) = cdr;
        return copy;
    }
    case LISP_VECTOR:
    {
        struct HashEntry *entry = hash_table_get_entry(map, value);
        if (entry != NULL)
            return entry->value;
        size_t n = LISP_VECTOR_SIZE(value);
        LispObject *copy = lisp_make_vector(n);
        hash_table_set_entry(map, value, copy);
        for (size_t i = 0; i < n; i++) {
            LispObject *item = lisp_copy_value(dst, LISP_VECTOR_ITEMS(value)[i], map);
            if (item == NULL)
                return NULL;
            LISP_VECTOR_ITEMS(copy)
            [i] = item;
            LISP_VECTOR_SIZE(copy) = i + 1;
        }
        return copy;
    }
    case LISP_HASH_TABLE:
    {
        struct HashEntry *entry = hash_table_get_entry(map, value);
        if (entry != NULL)
            return entry->value;
        LispObject *copy = lisp_make_hash_table();
        hash_table_set_entry(map, value, copy);
        struct HashEntry **buckets = (struct HashEntry **)LISP_HT_BUCKETS(value);
        for (size_t i = 0; i < LISP_HT_BUCKET_COUNT(value); i++) {
            for (struct HashEntry *e = buckets[i]; e != NULL; e = e->next) {
                LispObject *key = lisp_copy_value(dst, e->key, map);
                if (key == NULL)
                    return NULL;
                LispObject *val = lisp_copy_value(dst, e->value, map);
                if (val == NULL)
                    return NULL;
                hash_table_set_entry(copy, key, val);
            }
        }
        return copy;
    }
    default:
        /* Functions, macros, errors, streams and handles are not plain
         * data. */
        return NULL;
    }
}

LispObject *lisp_copy(Lisp *dst, LispObject *value)
{
    if (dst == NULL)
        return NULL;
    return lisp_copy_value(dst, value, lisp_make_hash_table());
}

/* List utilities */
LispObject *lisp_car(LispObject *obj)
{
    if (obj == NIL || obj == NULL)
        return NIL;
    if (LISP_TYPE(obj) != LISP_CONS)
        return NIL;
    return LISP_CAR(obj);
}

LispObject *lisp_cdr(LispObject *obj)
{
    if (obj == NIL || obj == NULL)
        return NIL;
    if (LISP_TYPE(obj) != LISP_CONS)
        return NIL;
    return LISP_CDR(obj);
}

LispObject *lisp_set_car(Lisp *L, LispObject *cell, LispObject *new_car)
{
    if (cell == NULL || cell == NIL || LISP_TYPE(cell) != LISP_CONS)
        return lisp_raise_typed(L, sym_type_error, "set-car: argument must be a cons cell");
    LISP_CAR(cell) = new_car;
    if (lisp_object_has_alias(new_car))
        LISP_OBJECT_FLAGS(cell) |= LISP_FLAG_HAS_ALIAS;
    return cell;
}

LispObject *lisp_set_cdr(Lisp *L, LispObject *cell, LispObject *new_cdr)
{
    if (cell == NULL || cell == NIL || LISP_TYPE(cell) != LISP_CONS)
        return lisp_raise_typed(L, sym_type_error, "set-cdr: argument must be a cons cell");
    LISP_CDR(cell) = new_cdr;
    if (lisp_object_has_alias(new_cdr))
        LISP_OBJECT_FLAGS(cell) |= LISP_FLAG_HAS_ALIAS;
    return cell;
}

/* c*r combination helpers */
LispObject *lisp_caar(LispObject *obj)
{
    return lisp_car(lisp_car(obj));
}

LispObject *lisp_cadr(LispObject *obj)
{
    return lisp_car(lisp_cdr(obj));
}

LispObject *lisp_cdar(LispObject *obj)
{
    return lisp_cdr(lisp_car(obj));
}

LispObject *lisp_cddr(LispObject *obj)
{
    return lisp_cdr(lisp_cdr(obj));
}

LispObject *lisp_caddr(LispObject *obj)
{
    return lisp_car(lisp_cddr(obj));
}

LispObject *lisp_cadddr(LispObject *obj)
{
    return lisp_car(lisp_cdr(lisp_cddr(obj)));
}

LispObject *lisp_cdddr(LispObject *obj)
{
    return lisp_cdr(lisp_cddr(obj));
}

/* Forward declaration for builtin registration */
void register_builtins(Lisp *L, Environment *env);

/* Standard library macros (embedded to avoid file dependency) */
static const char *stdlib_code =
    ";; defun macro\n"
    "(defmacro defun (name params . body) `(define ,name (lambda ,params ,@body)))\n"
    "\n"
    ";; when - execute body when condition is true\n"
    "(defmacro when (condition . body)\n"
    "  \"Execute BODY when CONDITION is true.\"\n"
    "  `(if ,condition (progn ,@body) nil))\n"
    "\n"
    ";; unless - execute body when condition is false\n"
    "(defmacro unless (condition . body)\n"
    "  \"Execute BODY when CONDITION is false.\"\n"
    "  `(if ,condition nil (progn ,@body)))\n"
    "\n"
    ";; defvar - define variable only if unbound\n"
    ";; Usage: (defvar name) or (defvar name value) or (defvar name value docstring)\n"
    "(defmacro defvar (name . rest)\n"
    "  \"Define NAME as a variable. Only sets value if NAME is not already bound.\"\n"
    "  (let ((value (if (null? rest) nil (car rest)))\n"
    "        (docstring (if (or (null? rest) (null? (cdr rest))) nil (car (cdr rest)))))\n"
    "    `(progn\n"
    "       (unless (bound? ',name)\n"
    "         (define ,name ,value))\n"
    "       ,(if docstring\n"
    "            `(set-documentation! ',name ,docstring)\n"
    "            nil)\n"
    "       ',name)))\n"
    "\n"
    ";; defconst - define constant (always sets value)\n"
    ";; Usage: (defconst name value) or (defconst name value docstring)\n"
    "(defmacro defconst (name value . rest)\n"
    "  \"Define NAME as a constant. Always sets value (unlike defvar).\"\n"
    "  (let ((docstring (if (null? rest) nil (car rest))))\n"
    "    `(progn\n"
    "       (define ,name ,value)\n"
    "       ,(if docstring\n"
    "            `(set-documentation! ',name ,docstring)\n"
    "            nil)\n"
    "       ',name)))\n"
    "\n"
    ";; defalias - create alias for function\n"
    ";; Usage: (defalias alias target) or (defalias alias target docstring)\n"
    "(defmacro defalias (alias target . rest)\n"
    "  \"Define ALIAS as an alias for TARGET function.\"\n"
    "  (let ((docstring (if (null? rest) nil (car rest))))\n"
    "    `(progn\n"
    "       (define ,alias ,target)\n"
    "       ,(if docstring\n"
    "            `(set-documentation! ',alias ,docstring)\n"
    "            nil)\n"
    "       ',alias)))\n"
    "\n"
    ";; with-output-to-string - bind a fresh output string port, run body,\n"
    ";; return the accumulated string. Usage: (with-output-to-string (p) body...)\n"
    "(defmacro with-output-to-string (binding . body)\n"
    "  \"Bind (car BINDING) to a fresh output string port, run BODY, return the string.\"\n"
    "  (let ((port (car binding)))\n"
    "    `(let ((,port (open-output-string)))\n"
    "       ,@body\n"
    "       (get-output-string ,port))))\n"
    "\n"
    ";; begin - evaluate forms in order (Scheme/CL spelling of progn)\n"
    "(defmacro begin body\n"
    "  \"Evaluate BODY forms in order, returning the value of the last.\"\n"
    "  (cons 'progn body))\n"
    "\n"
    ";; Short aliases\n"
    "(defalias newline terpri \"Alias for `terpri`.\")\n"
    "(defalias doc documentation \"Shorthand for `documentation`.\")\n"
    "(defalias doc-set! set-documentation! \"Shorthand for `set-documentation!`.\")\n"
    "(defalias string-append concat \"Alias for `concat`.\")\n"
    "(defalias string-split split \"Alias for `split`.\")\n"
    "(defalias string-join join \"Alias for `join`.\")\n"
    "(defalias string-length length \"Alias for `length` (also works on lists and vectors).\")\n"
    "\n"
    ";; Package aliases (package- prefix for discoverability)\n"
    "(defalias package-set in-package \"Alias for `in-package`. Set the current package.\")\n"
    "(defalias package-current current-package \"Alias for `current-package`. Return current package name.\")\n"
    "(defalias package-list list-packages \"Alias for `list-packages`. Return list of all package names.\")\n";

/* Helper to load stdlib from embedded string */
static int load_stdlib(Lisp *L, Environment *env)
{
    const char *input = stdlib_code;
    while (*input) {
        /* Skip whitespace and comments */
        while (*input && (*input == ' ' || *input == '\t' || *input == '\n' || *input == '\r')) {
            input++;
        }
        if (*input == ';') {
            while (*input && *input != '\n')
                input++;
            continue;
        }
        if (!*input)
            break;

        LispObject *expr = lisp_read(L, &input);
        if (expr == NULL)
            break;
        if (LISP_TYPE(expr) == LISP_ERROR) {
            return 0; /* Parse error */
        }

        /* The stdlib runs before any user frame exists: use the protected
         * entry point, which establishes one. */
        LispObject *result = NULL;
        if (lisp_try_eval(L, expr, env, &result) != LISP_OK) {
            return 0; /* Eval error */
        }
    }
    return 1; /* Success */
}

/* Seed an existing shared symbol wrapper into L's intern table. */
static void seed_symbol(Lisp *L, const char *name, LispObject *sym)
{
    hash_table_set_entry(L->symbol_table, lisp_make_string(name), sym);
}

/* Create the shared well-known symbols on the first interpreter and seed
 * the same immutable wrappers into every later interpreter's symbol table. */
static void init_well_known_symbols(Lisp *L)
{
    if (!well_known_ready) {
#define INIT_SYM(c_name, lisp_name, ...) c_name = lisp_intern(L, lisp_name);
        SPECIAL_FORMS(INIT_SYM)
#undef INIT_SYM
        sym_unquote = lisp_intern(L, "unquote");
        sym_unquote_splicing = lisp_intern(L, "unquote-splicing");
        sym_else = lisp_intern(L, "else");
        sym_optional = lisp_intern(L, "&optional");
        sym_rest = lisp_intern(L, "&rest");
#define INIT_ERROR_SYM(c_name, lisp_name, ...) c_name = lisp_intern(L, lisp_name);
        ERROR_TYPES(INIT_ERROR_SYM)
#undef INIT_ERROR_SYM
        sym_star_package_star = lisp_intern(L, "*package*");
        sym_star_features_star = lisp_intern(L, "*features*");
        sym_star_load_path_star = lisp_intern(L, "*load-path*");
        sym_star_load_pathname_star = lisp_intern(L, "*load-pathname*");
        sym_core_obj = lisp_intern(L, "core");
        pkg_core = LISP_SYM_VAL(sym_core_obj);
        sym_user_obj = lisp_intern(L, "user");
        pkg_user = LISP_SYM_VAL(sym_user_obj);
        condition_init_types();
        well_known_ready = 1;
        return;
    }

#define SEED_SYM(c_name, lisp_name, ...) seed_symbol(L, lisp_name, c_name);
    SPECIAL_FORMS(SEED_SYM)
#undef SEED_SYM
    seed_symbol(L, "unquote", sym_unquote);
    seed_symbol(L, "unquote-splicing", sym_unquote_splicing);
    seed_symbol(L, "else", sym_else);
    seed_symbol(L, "&optional", sym_optional);
    seed_symbol(L, "&rest", sym_rest);
#define SEED_ERROR_SYM(c_name, lisp_name, ...) seed_symbol(L, lisp_name, c_name);
    ERROR_TYPES(SEED_ERROR_SYM)
#undef SEED_ERROR_SYM
    seed_symbol(L, "*package*", sym_star_package_star);
    seed_symbol(L, "*features*", sym_star_features_star);
    seed_symbol(L, "*load-path*", sym_star_load_path_star);
    seed_symbol(L, "*load-pathname*", sym_star_load_pathname_star);
    seed_symbol(L, "core", sym_core_obj);
    seed_symbol(L, "user", sym_user_obj);
}

/* Track an open file stream so lisp_free() can close it. */
void lisp_handle_register(Lisp *L, LispObject *handle)
{
    LispObject *tail = (L->handles == NULL) ? NIL : L->handles;
    L->handles = lisp_make_cons(handle, tail);
}

void lisp_handle_unregister(Lisp *L, LispObject *handle)
{
    LispObject **link = &L->handles;
    while (*link != NULL && *link != NIL && LISP_TYPE(*link) == LISP_CONS) {
        if (LISP_CAR(*link) == handle) {
            *link = LISP_CDR(*link);
            return;
        }
        link = &LISP_CDR(*link);
    }
}

/* ---- Generic handles ----
 *
 * The open-handle registry links HandleInfo through HandleNode; neither
 * points back at the LispObject wrapper, so an unreachable wrapper can still
 * be collected and its finalizer can close the resource while the node is
 * unlinked in O(1). Close hooks must never allocate GC memory or call Lisp:
 * they may run inside a GC allocation.
 */
typedef struct HandleNode
{
    HandleInfo *info;
    struct HandleNode *next;
    struct HandleNode **prev_link; /* &L->open_handles or &prev->next */
} HandleNode;

static void handle_node_unlink(HandleNode *node)
{
    if (!node)
        return;
    *node->prev_link = node->next;
    if (node->next)
        node->next->prev_link = node->prev_link;
}

/* Close the resource and unlink the handle from the interpreter's list. */
static void handle_info_close(HandleInfo *info)
{
    if (!info)
        return;
    if (info->node) {
        HandleNode *node = info->node;
        info->node = NULL;
        handle_node_unlink(node);
    }
    if (info->ptr) {
        void *ptr = info->ptr;
        info->ptr = NULL;
        if (info->close_fn)
            info->close_fn(ptr);
    }
}

static void handle_finalizer(void *obj, void *cd)
{
    (void)cd;
    LispObject *wrapper = obj;
    if (wrapper && wrapper->value.handle)
        handle_info_close(wrapper->value.handle);
}

LispObject *lisp_make_handle(Lisp *L, const char *type, void *ptr,
                             void (*close_fn)(void *))
{
    return lisp_make_handle_poll(L, type, ptr, close_fn, NULL);
}

LispObject *lisp_make_handle_poll(Lisp *L, const char *type, void *ptr,
                                  void (*close_fn)(void *),
                                  const LispHandlePoll *poll)
{
    LispObject *obj = GC_malloc(sizeof(LispObject));
    obj->type = LISP_HANDLE;
    HandleInfo *info = GC_malloc(sizeof(HandleInfo));
    info->type = GC_strdup(type && *type ? type : "handle");
    info->ptr = ptr;
    info->close_fn = close_fn;
    info->poll = poll;
    info->node = NULL;
    obj->value.handle = info;
    GC_register_finalizer(obj, handle_finalizer, NULL, NULL, NULL);

    if (L) {
        HandleNode *node = GC_malloc(sizeof(HandleNode));
        node->info = info;
        node->next = L->open_handles;
        node->prev_link = &L->open_handles;
        if (L->open_handles)
            L->open_handles->prev_link = &node->next;
        L->open_handles = node;
        info->node = node;
    }
    return obj;
}

int lisp_handle_close(LispObject *handle)
{
    if (!handle || LISP_TYPE(handle) != LISP_HANDLE)
        return 0;
    HandleInfo *info = handle->value.handle;
    if (!info)
        return 0;
    int was_open = info->ptr != NULL;
    handle_info_close(info);
    return was_open;
}

void lisp_define_module(Lisp *L, const char *module, const LispExport *exports)
{
    if (!L || !L->env || !module || !module[0] || !exports)
        return;
    Package *pkg = lisp_package_ensure_named(L, module);
    pkg->sealed = 1;
    pkg->host_module = 1;
    pkg->exports_all = 1;
    for (const LispExport *e = exports; e->name != NULL; e++) {
        if (!e->func || !e->name[0])
            continue;
        LispObject *sym = lisp_intern(L, e->name);
        size_t len = strlen(module) + 1 + strlen(e->name) + 1;
        char *full = GC_malloc(len);
        snprintf(full, len, "%s:%s", module, e->name);
        LispObject *fn = lisp_make_builtin(e->func, full);
        lisp_package_define(pkg, LISP_SYM_VAL(sym), fn, e->doc);
        lisp_package_export(L, pkg, LISP_SYM_VAL(sym));
    }
}

Lisp *lisp_new(void)
{
    if (!gc_initialized) {
        /* Initialize Boehm GC once per process. */
        GC_INIT();
        gc_initialized = 1;
    }

    Lisp *L = GC_malloc(sizeof(Lisp)); /* zeroed */
    L->symbol_table = lisp_make_hash_table();
    L->keyword_table = lisp_make_hash_table();
    L->handles = NIL;
    L->open_handles = NULL;
    L->dns = NULL;
    L->dns_destroy = NULL;
    L->tls_config = NULL;
    L->tls_config_destroy = NULL;
    L->http_client = NULL;
    L->http_client_destroy = NULL;

    init_well_known_symbols(L);

    /* Create root environment with builtins and stdlib. The root env holds
     * dynamic special variables; package bindings live in Package tables. */
    Environment *env = env_create(NULL);
    env->L = L;
    env->is_root = 1;
    L->env = env;

    lisp_packages_init(L);
    Package *core = lisp_core_package(L);
    Package *user = lisp_user_package(L);
    env->package = core;

    /* Set *package* to core for builtin and stdlib registration */
    env_define(env, LISP_SYM_VAL(sym_star_package_star), lisp_intern(L, "core"), NULL);

    /* Initialize dynamic special variables (root env bindings, owner NULL) */
    env_define(env, LISP_SYM_VAL(sym_star_features_star), NIL, NULL);
    env_define(env, LISP_SYM_VAL(sym_star_load_path_star), NIL, NULL);
    env_define(env, LISP_SYM_VAL(sym_star_load_pathname_star), NIL, NULL);

    register_builtins(L, env);

    /* Load standard library (defun, defvar, defconst, defalias, aliases) */
    if (!load_stdlib(L, env)) {
        lisp_free(L);
        return NULL;
    }

    /* Seal core now that the host has finished populating it. */
    core->sealed = 1;

    /* Switch to user package for user code */
    (void)user;
    lisp_set_current_package(L, LISP_SYM_VAL(lisp_intern(L, "user")));

    return L;
}

void lisp_free(Lisp *L)
{
    if (!L)
        return;

    /* Close every open handle (file streams). */
    LispObject *node = L->handles;
    while (node != NULL && node != NIL && LISP_TYPE(node) == LISP_CONS) {
        LispObject *handle = lisp_car(node);
        if (handle != NULL && LISP_TYPE(handle) == LISP_FILE_STREAM &&
            LISP_FILE_FP(handle) != NULL) {
            fclose(LISP_FILE_FP(handle));
            LISP_FILE_FP(handle) = NULL;
        }
        node = lisp_cdr(node);
    }

    L->handles = NIL;
    /* Close every open generic handle and detach its HandleInfo so a later
     * GC finalizer is a no-op. */
    HandleNode *hnode = L->open_handles;
    while (hnode) {
        HandleNode *next = hnode->next;
        HandleInfo *info = hnode->info;
        if (info) {
            info->node = NULL;
            if (info->ptr) {
                void *ptr = info->ptr;
                info->ptr = NULL;
                if (info->close_fn)
                    info->close_fn(ptr);
            }
        }
        hnode = next;
    }
    L->open_handles = NULL;
    /* Open handles are closed above, so every request the client owns has
     * been returned to it before the client itself goes away. */
    if (L->http_client) {
        if (L->http_client_destroy)
            L->http_client_destroy(L->http_client);
        L->http_client = NULL;
        L->http_client_destroy = NULL;
    }
    if (L->dns) {
        if (L->dns_destroy)
            L->dns_destroy(L->dns);
        L->dns = NULL;
        L->dns_destroy = NULL;
    }
    if (L->tls_config) {
        if (L->tls_config_destroy)
            L->tls_config_destroy(L->tls_config);
        L->tls_config = NULL;
        L->tls_config_destroy = NULL;
    }
    L->eval_frame = NULL;
    L->call_stack = NULL;
    L->frame_free_list = NULL;
    L->env = NULL;
}

Environment *lisp_env(Lisp *L)
{
    return L ? L->env : NULL;
}

/* ---- Host-owned load path ----
 *
 * The root binding of *load-path* is the source of truth: `require` reads
 * it, the host sets it here, fs:add-load-path extends it. Lisp `set!` on
 * the root binding signals (eval_set_bang); a lexical shadow is ordinary. */
void lisp_set_load_path(Lisp *L, const char *const *dirs, int n_dirs)
{
    if (!L || !L->env)
        return;
    LispObject *list = NIL;
    LispObject **tail = &list;
    for (int i = 0; i < n_dirs; i++) {
        if (!dirs[i] || !dirs[i][0])
            continue;
        *tail = lisp_make_cons(lisp_make_string(dirs[i]), NIL);
        tail = &LISP_CDR(*tail);
    }
    env_set(L->env, LISP_SYM_VAL(sym_star_load_path_star), list);
}

void lisp_add_load_path(Lisp *L, const char *dir)
{
    if (!L || !L->env || !dir || !dir[0])
        return;
    LispObject *cur = env_lookup(L->env, LISP_SYM_VAL(sym_star_load_path_star));
    if (cur == NULL)
        cur = NIL;
    env_set(L->env, LISP_SYM_VAL(sym_star_load_path_star),
            lisp_make_cons(lisp_make_string(dir), cur));
}

void lisp_interrupt(Lisp *L)
{
    if (L)
        L->interrupted = 1;
}

int lisp_interrupt_pending(Lisp *L)
{
    return L != NULL && L->interrupted;
}

void lisp_check_interrupt(Lisp *L)
{
    if (L && L->interrupted) {
        L->interrupted = 0;
        lisp_raise_typed(L, sym_interrupt_error, "Interrupted");
    }
}

/* Evaluate every expression in BUFFER. A reader failure is raised; the
 * first raising form aborts the load. */
static LispObject *eval_all_forms(Lisp *L, const char *buffer, Environment *env)
{
    const char *input = buffer;
    LispObject *result = NIL;

    while (*input) {
        LispObject *expr = lisp_read(L, &input);
        if (expr == NULL)
            break;

        /* The reader returns parse failures as values; here they are a
         * failure of the load. */
        if (LISP_TYPE(expr) == LISP_ERROR)
            lisp_raise(L, expr);

        result = lisp_eval(L, expr, env);
    }

    return result;
}

/* Load file */
LispObject *lisp_load_file(Lisp *L, const char *filename, Environment *env)
{
    /* Resolve filename via XDG data dirs for non-absolute paths */
    char resolved_path[4096];
    const char *path = file_resolve(filename, resolved_path, sizeof(resolved_path));

    /* Use binary mode to avoid ftell/fread size mismatch with CRLF translation */
    FILE *file = file_open(path, "rb");
    if (file == NULL) {
        char message[4096];
        snprintf(message, sizeof(message), "Cannot open file: %s", filename);
        lisp_raise_typed_data(L, sym_file_error, message, lisp_make_string(filename));
    }

    /* Read entire file */
    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    fseek(file, 0, SEEK_SET);

    char *buffer = GC_malloc(size + 1);
    size_t actual_read = fread(buffer, 1, size, file);
    buffer[actual_read] = '\0';
    fclose(file);

    /* Save *load-pathname* and restore it on the normal path and on any
     * signal that unwinds out of the file. */
    LispObject *volatile saved_load_pathname = env_lookup(env, LISP_SYM_VAL(sym_star_load_pathname_star));
    if (saved_load_pathname == NULL)
        saved_load_pathname = NIL;
    env_set(env, LISP_SYM_VAL(sym_star_load_pathname_star), lisp_make_string(path));

    LispObject *result;
    LISP_UNWIND_PROTECT(L, result, eval_all_forms(L, buffer, env),
                        env_set(env, LISP_SYM_VAL(sym_star_load_pathname_star), saved_load_pathname));

    return result;
}
