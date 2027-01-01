#include "builtins_internal.h"
#include "native_builtins.h"

/* List operations */
static LispObject *builtin_car(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("car");

    LispObject *arg = lisp_car(args);
    if (arg == NIL) {
        return NIL;
    }

    if (LISP_TYPE(arg) != LISP_CONS) {
        return lisp_raise_typed(L, sym_type_error, "car requires a list");
    }

    return LISP_CAR(arg);
}

static LispObject *builtin_cdr(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("cdr");

    LispObject *arg = lisp_car(args);
    if (arg == NIL) {
        return NIL;
    }

    if (LISP_TYPE(arg) != LISP_CONS) {
        return lisp_raise_typed(L, sym_type_error, "cdr requires a list");
    }

    return LISP_CDR(arg);
}

/* c*r combination builtins */
#define DEFINE_CXR(cname, opname, func)                                   \
    static LispObject *cname(Lisp *L, LispObject *args, Environment *env) \
    {                                                                     \
        (void)env;                                                        \
        CHECK_ARGS_1(opname);                                             \
        return func(lisp_car(args));                                      \
    }
DEFINE_CXR(builtin_caar, "caar", lisp_caar)
DEFINE_CXR(builtin_cadr, "cadr", lisp_cadr)
DEFINE_CXR(builtin_cdar, "cdar", lisp_cdar)
DEFINE_CXR(builtin_cddr, "cddr", lisp_cddr)
DEFINE_CXR(builtin_caddr, "caddr", lisp_caddr)
DEFINE_CXR(builtin_cadddr, "cadddr", lisp_cadddr)
DEFINE_CXR(builtin_cdddr, "cdddr", lisp_cdddr)
#undef DEFINE_CXR

/* Readable list accessors */
#define DEFINE_ALIAS(cname, target)                                       \
    static LispObject *cname(Lisp *L, LispObject *args, Environment *env) \
    {                                                                     \
        return target(L, args, env);                                      \
    }
DEFINE_ALIAS(builtin_first, builtin_car)
DEFINE_ALIAS(builtin_second, builtin_cadr)
DEFINE_ALIAS(builtin_third, builtin_caddr)
DEFINE_ALIAS(builtin_fourth, builtin_cadddr)
DEFINE_ALIAS(builtin_rest, builtin_cdr)
#undef DEFINE_ALIAS

static LispObject *builtin_set_car_bang(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_2("set-car!");

    LispObject *pair = lisp_car(args);
    LispObject *value = lisp_car(lisp_cdr(args));

    if (pair == NIL || LISP_TYPE(pair) != LISP_CONS) {
        return lisp_raise_typed(L, sym_type_error, "set-car! requires a cons cell as first argument");
    }

    LISP_CAR(pair) = value;
    if (lisp_object_has_alias(value))
        LISP_OBJECT_FLAGS(pair) |= LISP_FLAG_HAS_ALIAS;
    return value;
}

static LispObject *builtin_set_cdr_bang(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_2("set-cdr!");

    LispObject *pair = lisp_car(args);
    LispObject *value = lisp_car(lisp_cdr(args));

    if (pair == NIL || LISP_TYPE(pair) != LISP_CONS) {
        return lisp_raise_typed(L, sym_type_error, "set-cdr! requires a cons cell as first argument");
    }

    LISP_CDR(pair) = value;
    if (lisp_object_has_alias(value))
        LISP_OBJECT_FLAGS(pair) |= LISP_FLAG_HAS_ALIAS;
    return value;
}

static LispObject *builtin_cons(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_2("cons");

    LispObject *car = lisp_car(args);
    LispObject *cdr = lisp_car(lisp_cdr(args));

    return lisp_make_cons(car, cdr);
}

static LispObject *builtin_list(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    return args;
}

static LispObject *builtin_length(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("length");

    LispObject *obj = lisp_car(args);

    switch (LISP_TYPE(obj)) {
    case LISP_CONS:
    case LISP_NIL:
    {
        /* List length */
        long long count = 0;
        LispObject *lst = obj;
        while (lst != NIL && lst != NULL) {
            count++;
            lst = LISP_CDR(lst);
        }
        return lisp_make_integer(count);
    }
    case LISP_STRING:
    {
        /* String length (UTF-8 aware) */
        size_t char_count = utf8_strlen(LISP_STR_VAL(obj));
        return lisp_make_integer((long long)char_count);
    }
    case LISP_VECTOR:
    {
        /* Vector length */
        return lisp_make_integer((long long)LISP_VECTOR_SIZE(obj));
    }
    case LISP_BYTEVECTOR:
    {
        /* Bytevector length (bytes) */
        return lisp_make_integer((long long)LISP_BYTEVECTOR_LEN(obj));
    }
    default:
        return lisp_raise_typed(L, sym_type_error,
                                "length requires a list, string, vector, or bytevector");
    }
}

static LispObject *builtin_list_ref(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_2("list-ref");

    LispObject *lst = lisp_car(args);
    LispObject *index_obj = lisp_car(lisp_cdr(args));

    LispType index_type = LISP_TYPE(index_obj);
    long long index;

    if (index_type == LISP_INTEGER) {
        index = LISP_INT_VAL(index_obj);
    } else if (index_type == LISP_NUMBER) {
        double index_val = LISP_NUM_VAL(index_obj);
        /* Reject NaN, infinities and values outside the long long range
           before casting (the cast itself would be undefined behavior) */
        if (!isfinite(index_val) || index_val > 9.2e18 || index_val < -9.2e18)
            return lisp_raise_typed(L, sym_type_error, "list-ref index out of bounds");
        index = (long long)index_val;
    } else {
        return lisp_raise_typed(L, sym_type_error, "list-ref index must be a number");
    }

    if (index < 0) {
        return lisp_raise_typed(L, sym_type_error, "list-ref index must be non-negative");
    }

    /* Traverse the list, checking type at each step */
    for (long long i = 0; i < index && lst != NIL && lst != NULL; i++) {
        /* Type check before accessing cons fields */
        if (LISP_TYPE(lst) != LISP_CONS) {
            return lisp_raise_typed(L, sym_type_error, "list-ref: not a proper list");
        }
        lst = LISP_CDR(lst);
    }

    if (lst == NIL || lst == NULL) {
        return lisp_raise_typed(L, sym_type_error, "list-ref index out of bounds");
    }

    /* Final type check before accessing car */
    if (LISP_TYPE(lst) != LISP_CONS) {
        return lisp_raise_typed(L, sym_type_error, "list-ref: not a proper list");
    }

    return LISP_CAR(lst);
}

static LispObject *builtin_reverse(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;

    if (args == NULL || args == NIL) {
        return lisp_raise_typed(L, sym_program_error, "reverse: expected 1 argument");
    }

    LispObject *lst = lisp_car(args);

    /* Handle empty list */
    if (lst == NIL || lst == NULL) {
        return NIL;
    }

    /* Validate it's a list */
    if (LISP_TYPE(lst) != LISP_CONS) {
        return lisp_raise_typed(L, sym_type_error, "reverse: argument must be a list");
    }

    /* Build reversed list iteratively */
    LispObject *result = NIL;
    while (lst != NIL && lst != NULL && LISP_TYPE(lst) == LISP_CONS) {
        result = lisp_make_cons(lisp_car(lst), result);
        lst = lisp_cdr(lst);
    }

    return result;
}

static LispObject *builtin_append(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;

    /* No arguments: return empty list */
    if (args == NIL) {
        return NIL;
    }

    /* Build result by concatenating all argument lists */
    LispObject *result = NIL;
    LispObject *result_tail = NIL;

    /* Iterate through each argument */
    LispObject *current_arg = args;
    while (current_arg != NIL) {
        LispObject *list = lisp_car(current_arg);

        /* Each argument must be a list (or NIL) */
        if (list != NIL && LISP_TYPE(list) != LISP_CONS) {
            return lisp_raise_typed(L, sym_type_error, "append requires list arguments");
        }

        /* Copy elements from this list */
        LispObject *elem = list;
        while (elem != NIL && LISP_TYPE(elem) == LISP_CONS) {
            LIST_APPEND(result, result_tail, lisp_car(elem));
            elem = lisp_cdr(elem);
        }

        current_arg = lisp_cdr(current_arg);
    }

    return result;
}

/* Helper function to check deep structural equality (used by assoc, equal?, etc.) */
int objects_equal_recursive(LispObject *a, LispObject *b)
{
    /* Fast path: pointer equality */
    if (a == b)
        return 1;

    /* NIL checks */
    if (a == NIL || b == NIL)
        return 0;

    /* Type mismatch */
    if (LISP_TYPE(a) != LISP_TYPE(b))
        return 0;

    switch (LISP_TYPE(a)) {
    case LISP_NUMBER:
        return LISP_NUM_VAL(a) == LISP_NUM_VAL(b);

    case LISP_INTEGER:
        return LISP_INT_VAL(a) == LISP_INT_VAL(b);

    case LISP_CHAR:
        return LISP_CHAR_VAL(a) == LISP_CHAR_VAL(b);

    case LISP_STRING:
        return strcmp(LISP_STR_VAL(a), LISP_STR_VAL(b)) == 0;

    case LISP_SYMBOL:
        /* Symbols are interned (gensyms are not); compare original identities
         * so macro-hygiene aliases match plain symbols. */
        return lisp_symbols_same(a, b);

    case LISP_BOOLEAN:
        return LISP_BOOL_VAL(a) == LISP_BOOL_VAL(b);

    case LISP_CONS:
        /* Recursive list comparison */
        return objects_equal_recursive(LISP_CAR(a), LISP_CAR(b)) &&
               objects_equal_recursive(LISP_CDR(a), LISP_CDR(b));

    case LISP_VECTOR:
        /* Compare vector lengths */
        if (LISP_VECTOR_SIZE(a) != LISP_VECTOR_SIZE(b)) {
            return 0;
        }
        /* Compare each element */
        for (size_t i = 0; i < LISP_VECTOR_SIZE(a); i++) {
            if (!objects_equal_recursive(LISP_VECTOR_ITEMS(a)[i], LISP_VECTOR_ITEMS(b)[i])) {
                return 0;
            }
        }
        return 1;

    case LISP_BYTEVECTOR:
        if (LISP_BYTEVECTOR_LEN(a) != LISP_BYTEVECTOR_LEN(b))
            return 0;
        return LISP_BYTEVECTOR_LEN(a) == 0 ||
               memcmp(LISP_BYTEVECTOR_DATA(a), LISP_BYTEVECTOR_DATA(b),
                      LISP_BYTEVECTOR_LEN(a)) == 0;

    case LISP_HASH_TABLE:
    {
        /* Compare hash table sizes */
        if (LISP_HT_ENTRY_COUNT(a) != LISP_HT_ENTRY_COUNT(b)) {
            return 0;
        }
        /* Compare each key-value pair */
        /* Iterate through all buckets in hash table a */
        struct HashEntry **a_buckets = (struct HashEntry **)LISP_HT_BUCKETS(a);
        for (size_t i = 0; i < LISP_HT_BUCKET_COUNT(a); i++) {
            struct HashEntry *entry = a_buckets[i];
            while (entry != NULL) {
                /* Look up the key in hash table b */
                struct HashEntry *b_entry = hash_table_get_entry(b, entry->key);
                if (b_entry == NULL) {
                    return 0; /* Key doesn't exist in b */
                }
                /* Compare values */
                if (!objects_equal_recursive(entry->value, b_entry->value)) {
                    return 0;
                }
                entry = entry->next;
            }
        }
        return 1;
    }

    default:
        /* For other types (lambdas, builtins, etc.), use pointer equality */
        return 0;
    }
}

/* Identity equality where symbols (including aliases) match their originals. */
static int eq_symbol_or_pointer(LispObject *a, LispObject *b)
{
    if (a == b)
        return 1;
    if (LISP_TYPE(a) == LISP_SYMBOL && LISP_TYPE(b) == LISP_SYMBOL)
        return lisp_symbols_same(a, b);
    return 0;
}

static LispObject *alist_find(Lisp *L, LispObject *key, LispObject *alist,
                              int (*eq)(LispObject *, LispObject *),
                              const char *name)
{
    while (alist != NIL && alist != NULL) {
        if (LISP_TYPE(alist) != LISP_CONS) {
            char buf[128];
            snprintf(buf, sizeof(buf), "%s requires an association list", name);
            return lisp_raise_typed(L, sym_type_error, buf);
        }
        LispObject *pair = lisp_car(alist);
        if (pair != NIL && LISP_TYPE(pair) == LISP_CONS) {
            if (eq(key, lisp_car(pair)))
                return pair;
        }
        alist = lisp_cdr(alist);
    }
    return NIL;
}

static LispObject *builtin_assoc(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_2("assoc");
    return alist_find(L, lisp_car(args), lisp_car(lisp_cdr(args)),
                      objects_equal_recursive, "assoc");
}

static LispObject *builtin_assq(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_2("assq");
    return alist_find(L, lisp_car(args), lisp_car(lisp_cdr(args)),
                      eq_symbol_or_pointer, "assq");
}

static LispObject *builtin_assv(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_2("assv");
    return alist_find(L, lisp_car(args), lisp_car(lisp_cdr(args)),
                      objects_equal_recursive, "assv");
}

static LispObject *builtin_alist_get(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    if (args == NIL || lisp_cdr(args) == NIL) {
        return lisp_raise_typed(L, sym_program_error, "alist-get requires at least 2 arguments");
    }

    LispObject *key = lisp_car(args);
    LispObject *alist = lisp_car(lisp_cdr(args));
    LispObject *default_val = NIL;

    /* Optional third argument is default value */
    if (lisp_cdr(lisp_cdr(args)) != NIL) {
        default_val = lisp_car(lisp_cdr(lisp_cdr(args)));
    }

    /* Iterate through association list */
    while (alist != NIL && alist != NULL) {
        if (LISP_TYPE(alist) != LISP_CONS) {
            return lisp_raise_typed(L, sym_type_error, "alist-get requires an association list");
        }

        LispObject *pair = lisp_car(alist);
        if (pair != NIL && LISP_TYPE(pair) == LISP_CONS) {
            LispObject *pair_key = lisp_car(pair);
            if (objects_equal_recursive(key, pair_key)) {
                return lisp_cdr(pair);
            }
        }

        alist = lisp_cdr(alist);
    }

    return default_val;
}

/* List membership */

static LispObject *builtin_member(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_2("member");

    LispObject *item = lisp_car(args);
    LispObject *list = lisp_car(lisp_cdr(args));

    /* Iterate through list using structural equality */
    while (list != NIL && list != NULL) {
        if (LISP_TYPE(list) != LISP_CONS) {
            return lisp_raise_typed(L, sym_type_error, "member requires a proper list");
        }

        LispObject *elem = lisp_car(list);
        if (objects_equal_recursive(item, elem)) {
            return list;
        }

        list = lisp_cdr(list);
    }

    return NIL;
}

static LispObject *builtin_memq(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_2("memq");

    LispObject *item = lisp_car(args);
    LispObject *list = lisp_car(lisp_cdr(args));

    /* Iterate through list using pointer equality */
    while (list != NIL && list != NULL) {
        if (LISP_TYPE(list) != LISP_CONS) {
            return lisp_raise_typed(L, sym_type_error, "memq requires a proper list");
        }

        LispObject *elem = lisp_car(list);
        if (item == elem ||
            (LISP_TYPE(item) == LISP_SYMBOL && LISP_TYPE(elem) == LISP_SYMBOL &&
             lisp_symbols_same(item, elem))) {
            return list;
        }

        list = lisp_cdr(list);
    }

    return NIL;
}

/* Mapping operations */

/* Apply a unary function (builtin or lambda) to a single item */
static LispObject *apply_unary(Lisp *L, LispObject *func, LispObject *item,
                               Environment *env, const char *name)
{
    (void)name;
    return lisp_call_1(L, func, item, env);
}

void lisp_check_apply_args(Lisp *L, LispObject *args, LispObject **func_out, LispObject **arglist_out)
{
    if (args == NIL || lisp_cdr(args) == NIL)
        lisp_raise_typed(L, sym_program_error, "apply requires 2 arguments");

    LispObject *func = lisp_car(args);
    LispObject *func_args = lisp_car(lisp_cdr(args));

    if (LISP_TYPE(func) != LISP_BUILTIN && LISP_TYPE(func) != LISP_LAMBDA)
        lisp_raise_typed(L, sym_type_error, "apply requires a function as first argument");

    if (func_args != NIL && LISP_TYPE(func_args) != LISP_CONS)
        lisp_raise_typed(L, sym_type_error, "apply requires a list as second argument");

    *func_out = func;
    *arglist_out = func_args;
}

void lisp_check_iter_args(Lisp *L, const char *who, LispObject *args, LispObject **func_out, LispObject **list_out)
{
    if (args == NIL || lisp_cdr(args) == NIL) {
        char message[128];
        snprintf(message, sizeof(message), "%s requires 2 arguments", who);
        lisp_raise_typed(L, sym_program_error, message);
    }

    LispObject *func = lisp_car(args);
    if (LISP_TYPE(func) != LISP_BUILTIN && LISP_TYPE(func) != LISP_LAMBDA) {
        char message[160];
        snprintf(message, sizeof(message), "%s requires a function as first argument", who);
        lisp_raise_typed(L, sym_type_error, message);
    }

    *func_out = func;
    *list_out = lisp_car(lisp_cdr(args));
}

static LispObject *builtin_map(Lisp *L, LispObject *args, Environment *env)
{
    LispObject *func = NULL;
    LispObject *list = NIL;
    lisp_check_iter_args(L, "map", args, &func, &list);

    LispObject *result = NIL;
    LispObject *tail = NULL;

    while (list != NIL && list != NULL) {
        if (LISP_TYPE(list) != LISP_CONS)
            return lisp_raise_typed(L, sym_type_error, "map requires a list");

        /* A raising callback abandons the walk; a returned error object is
         * an ordinary element, not a failure. */
        LispObject *mapped = apply_unary(L, func, lisp_car(list), env, "map");
        LIST_APPEND(result, tail, mapped);
        list = lisp_cdr(list);
    }
    return result;
}

static LispObject *builtin_mapcar(Lisp *L, LispObject *args, Environment *env)
{
    return builtin_map(L, args, env);
}

static LispObject *builtin_for_each(Lisp *L, LispObject *args, Environment *env)
{
    LispObject *func = NULL;
    LispObject *list = NIL;
    lisp_check_iter_args(L, "for-each", args, &func, &list);

    while (list != NIL && list != NULL) {
        if (LISP_TYPE(list) != LISP_CONS)
            return lisp_raise_typed(L, sym_type_error, "for-each requires a list");
        apply_unary(L, func, lisp_car(list), env, "for-each");
        list = lisp_cdr(list);
    }
    return NIL;
}

static LispObject *builtin_filter(Lisp *L, LispObject *args, Environment *env)
{
    LispObject *func = NULL;
    LispObject *list = NIL;
    lisp_check_iter_args(L, "filter", args, &func, &list);

    LispObject *result = NIL;
    LispObject *tail = NULL;

    while (list != NIL && list != NULL) {
        if (LISP_TYPE(list) != LISP_CONS)
            return lisp_raise_typed(L, sym_type_error, "filter requires a list");

        LispObject *item = lisp_car(list);
        LispObject *pred = apply_unary(L, func, item, env, "filter");

        if (pred != NIL &&
            !(LISP_TYPE(pred) == LISP_BOOLEAN && LISP_BOOL_VAL(pred) == 0))
            LIST_APPEND(result, tail, item);

        list = lisp_cdr(list);
    }
    return result;
}

static LispObject *builtin_apply(Lisp *L, LispObject *args, Environment *env)
{
    LispObject *func = NULL;
    LispObject *func_args = NIL;
    lisp_check_apply_args(L, args, &func, &func_args);
    return lisp_apply(L, func, func_args, env);
}

void register_lists_builtins(Lisp *L, Environment *env)
{
    REGISTER("car", builtin_car);
    REGISTER("cdr", builtin_cdr);
    REGISTER("caar", builtin_caar);
    REGISTER("cadr", builtin_cadr);
    REGISTER("cdar", builtin_cdar);
    REGISTER("cddr", builtin_cddr);
    REGISTER("caddr", builtin_caddr);
    REGISTER("cadddr", builtin_cadddr);
    REGISTER("cdddr", builtin_cdddr);
    REGISTER("first", builtin_first);
    REGISTER("second", builtin_second);
    REGISTER("third", builtin_third);
    REGISTER("fourth", builtin_fourth);
    REGISTER("rest", builtin_rest);
    REGISTER("set-car!", builtin_set_car_bang);
    REGISTER("set-cdr!", builtin_set_cdr_bang);
    REGISTER("cons", builtin_cons);
    REGISTER("list", builtin_list);
    REGISTER("length", builtin_length);
    REGISTER("list-ref", builtin_list_ref);
    REGISTER("reverse", builtin_reverse);
    REGISTER("append", builtin_append);
    REGISTER("assoc", builtin_assoc);
    REGISTER("assq", builtin_assq);
    REGISTER("assv", builtin_assv);
    REGISTER("alist-get", builtin_alist_get);
    REGISTER("member", builtin_member);
    REGISTER("memq", builtin_memq);
    REGISTER_NATIVE("map", builtin_map, LISP_NATIVE_MAP);
    REGISTER_NATIVE("mapcar", builtin_mapcar, LISP_NATIVE_MAPCAR);
    REGISTER_NATIVE("for-each", builtin_for_each, LISP_NATIVE_FOREACH);
    REGISTER_NATIVE("filter", builtin_filter, LISP_NATIVE_FILTER);
    REGISTER_NATIVE("apply", builtin_apply, LISP_NATIVE_APPLY);
}
