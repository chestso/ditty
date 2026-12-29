#include "builtins_internal.h"

/* ---- Bytevector helpers ---- */

static LispObject *require_bytevector(Lisp *L, LispObject *obj, const char *message)
{
    if (obj == NULL || LISP_TYPE(obj) != LISP_BYTEVECTOR)
        lisp_raise_typed(L, sym_type_error, message);
    return obj;
}

static long long require_index(Lisp *L, LispObject *obj, const char *who, const char *what)
{
    if (LISP_TYPE(obj) != LISP_INTEGER) {
        char msg[128];
        snprintf(msg, sizeof(msg), "%s: %s must be an integer", who, what);
        lisp_raise_typed(L, sym_type_error, msg);
    }
    return LISP_INT_VAL(obj);
}

static unsigned char require_byte(Lisp *L, LispObject *obj, const char *message)
{
    if (LISP_TYPE(obj) != LISP_INTEGER)
        lisp_raise_typed(L, sym_type_error, message);
    long long value = LISP_INT_VAL(obj);
    if (value < 0 || value > 255)
        lisp_raise_typed(L, sym_type_error, message);
    return (unsigned char)value;
}

/* Parse optional START/END from REST against LEN. Signals on invalid or
 * out-of-range indices. */
static void parse_range(Lisp *L, LispObject *rest, size_t len, const char *who,
                        size_t *start_out, size_t *end_out)
{
    long long start = 0;
    long long end = (long long)len;

    if (rest != NIL && rest != NULL) {
        start = require_index(L, lisp_car(rest), who, "start index");
        rest = lisp_cdr(rest);
        if (rest != NIL && rest != NULL)
            end = require_index(L, lisp_car(rest), who, "end index");
    }

    if (start < 0 || end < 0 || start > end ||
        (unsigned long long)end > (unsigned long long)len) {
        char msg[128];
        snprintf(msg, sizeof(msg), "%s: index out of bounds", who);
        lisp_raise_typed(L, sym_type_error, msg);
    }

    *start_out = (size_t)start;
    *end_out = (size_t)end;
}

/* Decode one strict UTF-8 sequence from P (at most REM bytes).
 * Returns 1 on success (setting *CP and *CONSUMED == sequence length), or 0
 * on an invalid/truncated sequence, setting *CONSUMED to the maximal invalid
 * prefix length (at least 1). NUL is decoded as codepoint 0; callers decide
 * whether that is acceptable. */
static int utf8_decode_one(const unsigned char *p, size_t rem,
                           unsigned int *cp, size_t *consumed)
{
    unsigned char b0 = p[0];
    if (b0 < 0x80) {
        *cp = b0;
        *consumed = 1;
        return 1;
    }

    int need;
    unsigned char lo = 0x80;
    unsigned char hi = 0xBF;

    if (b0 >= 0xC2 && b0 <= 0xDF) {
        need = 2;
    } else if (b0 == 0xE0) {
        need = 3;
        lo = 0xA0;
    } else if (b0 >= 0xE1 && b0 <= 0xEC) {
        need = 3;
    } else if (b0 == 0xED) {
        need = 3;
        hi = 0x9F;
    } else if (b0 >= 0xEE && b0 <= 0xEF) {
        need = 3;
    } else if (b0 == 0xF0) {
        need = 4;
        lo = 0x90;
    } else if (b0 >= 0xF1 && b0 <= 0xF3) {
        need = 4;
    } else if (b0 == 0xF4) {
        need = 4;
        hi = 0x8F;
    } else {
        *consumed = 1;
        return 0;
    }

    if (rem < 2) {
        *consumed = 1;
        return 0;
    }
    unsigned char b1 = p[1];
    if (b1 < lo || b1 > hi) {
        *consumed = 1;
        return 0;
    }
    if (need == 2) {
        *cp = ((unsigned int)(b0 & 0x1F) << 6) | (unsigned int)(b1 & 0x3F);
        *consumed = 2;
        return 1;
    }

    if (rem < 3) {
        *consumed = 2;
        return 0;
    }
    if ((p[2] & 0xC0) != 0x80) {
        *consumed = 2;
        return 0;
    }
    if (need == 3) {
        *cp = ((unsigned int)(b0 & 0x0F) << 12) |
              ((unsigned int)(b1 & 0x3F) << 6) |
              (unsigned int)(p[2] & 0x3F);
        *consumed = 3;
        return 1;
    }

    if (rem < 4) {
        *consumed = 3;
        return 0;
    }
    if ((p[3] & 0xC0) != 0x80) {
        *consumed = 3;
        return 0;
    }
    *cp = ((unsigned int)(b0 & 0x07) << 18) |
          ((unsigned int)(b1 & 0x3F) << 12) |
          ((unsigned int)(p[2] & 0x3F) << 6) |
          (unsigned int)(p[3] & 0x3F);
    *consumed = 4;
    return 1;
}

/* ---- Bytevector builtins ---- */

static LispObject *builtin_make_bytevector(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    if (args == NIL)
        return lisp_raise_typed(L, sym_program_error, "make-bytevector requires at least 1 argument");

    LispObject *length_obj = lisp_car(args);
    if (LISP_TYPE(length_obj) != LISP_INTEGER)
        return lisp_raise_typed(L, sym_type_error, "make-bytevector: length must be an integer");
    long long length = LISP_INT_VAL(length_obj);
    if (length < 0)
        return lisp_raise_typed(L, sym_type_error, "make-bytevector: length must be non-negative");
    if ((unsigned long long)length > (unsigned long long)SIZE_MAX)
        return lisp_raise_typed(L, sym_type_error, "make-bytevector: length too large");

    unsigned char fill = 0;
    LispObject *rest = lisp_cdr(args);
    if (rest != NIL && rest != NULL)
        fill = require_byte(L, lisp_car(rest), "make-bytevector: fill must be an integer between 0 and 255");

    LispObject *bv = lisp_make_bytevector((size_t)length);
    if (fill != 0 && length > 0)
        memset(LISP_BYTEVECTOR_DATA(bv), fill, (size_t)length);
    return bv;
}

static LispObject *builtin_bytevector(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;

    size_t count = 0;
    for (LispObject *cur = args; cur != NIL && cur != NULL; cur = lisp_cdr(cur)) {
        require_byte(L, lisp_car(cur), "bytevector: elements must be integers between 0 and 255");
        count++;
    }

    LispObject *bv = lisp_make_bytevector(count);
    size_t i = 0;
    for (LispObject *cur = args; cur != NIL && cur != NULL; cur = lisp_cdr(cur))
        LISP_BYTEVECTOR_DATA(bv)
        [i++] = (unsigned char)LISP_INT_VAL(lisp_car(cur));
    return bv;
}

static LispObject *builtin_bytevector_question(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("bytevector?");
    LispObject *arg = lisp_car(args);
    return (LISP_TYPE(arg) == LISP_BYTEVECTOR) ? LISP_TRUE : NIL;
}

static LispObject *builtin_bytevector_length(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("bytevector-length");
    LispObject *bv = require_bytevector(L, lisp_car(args), "bytevector-length requires a bytevector");
    return lisp_make_integer((long long)LISP_BYTEVECTOR_LEN(bv));
}

static LispObject *builtin_bytevector_u8_ref(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_2("bytevector-u8-ref");
    LispObject *bv = require_bytevector(L, lisp_car(args), "bytevector-u8-ref requires a bytevector");
    LispObject *index_obj = lisp_car(lisp_cdr(args));
    long long index = require_index(L, index_obj, "bytevector-u8-ref", "index");
    if (index < 0 || (unsigned long long)index >= (unsigned long long)LISP_BYTEVECTOR_LEN(bv))
        return lisp_raise_typed(L, sym_type_error, "bytevector-u8-ref: index out of bounds");
    return lisp_make_integer(LISP_BYTEVECTOR_DATA(bv)[index]);
}

static LispObject *builtin_bytevector_u8_set_bang(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_3("bytevector-u8-set!");
    LispObject *bv = require_bytevector(L, lisp_car(args), "bytevector-u8-set! requires a bytevector");
    LispObject *index_obj = lisp_car(lisp_cdr(args));
    LispObject *byte_obj = lisp_car(lisp_cdr(lisp_cdr(args)));
    long long index = require_index(L, index_obj, "bytevector-u8-set!", "index");
    if (index < 0 || (unsigned long long)index >= (unsigned long long)LISP_BYTEVECTOR_LEN(bv))
        return lisp_raise_typed(L, sym_type_error, "bytevector-u8-set!: index out of bounds");
    unsigned char value = require_byte(L, byte_obj,
                                       "bytevector-u8-set!: byte must be an integer between 0 and 255");
    LISP_BYTEVECTOR_DATA(bv)
    [index] = value;
    return lisp_make_integer(value);
}

static LispObject *builtin_bytevector_copy(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    if (args == NIL)
        return lisp_raise_typed(L, sym_program_error, "bytevector-copy requires at least 1 argument");

    LispObject *bv = require_bytevector(L, lisp_car(args), "bytevector-copy requires a bytevector");
    size_t start, end;
    parse_range(L, lisp_cdr(args), LISP_BYTEVECTOR_LEN(bv), "bytevector-copy", &start, &end);

    size_t len = end - start;
    LispObject *copy = lisp_make_bytevector(len);
    if (len > 0)
        memcpy(LISP_BYTEVECTOR_DATA(copy), LISP_BYTEVECTOR_DATA(bv) + start, len);
    return copy;
}

static LispObject *builtin_bytevector_copy_bang(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_3("bytevector-copy!");
    LispObject *to = require_bytevector(L, lisp_car(args), "bytevector-copy!: destination must be a bytevector");
    LispObject *at_obj = lisp_car(lisp_cdr(args));
    LispObject *from = require_bytevector(L, lisp_car(lisp_cdr(lisp_cdr(args))),
                                          "bytevector-copy!: source must be a bytevector");
    long long at = require_index(L, at_obj, "bytevector-copy!", "destination index");
    if (at < 0 || (unsigned long long)at > (unsigned long long)LISP_BYTEVECTOR_LEN(to))
        return lisp_raise_typed(L, sym_type_error, "bytevector-copy!: destination index out of bounds");

    size_t start, end;
    parse_range(L, lisp_cdr(lisp_cdr(lisp_cdr(args))), LISP_BYTEVECTOR_LEN(from),
                "bytevector-copy!", &start, &end);
    size_t count = end - start;
    if ((unsigned long long)count >
        (unsigned long long)(LISP_BYTEVECTOR_LEN(to) - (size_t)at))
        return lisp_raise_typed(L, sym_type_error, "bytevector-copy!: range exceeds destination");

    if (count > 0)
        memmove(LISP_BYTEVECTOR_DATA(to) + at, LISP_BYTEVECTOR_DATA(from) + start, count);
    return NIL;
}

static LispObject *builtin_bytevector_append(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;

    size_t total = 0;
    for (LispObject *cur = args; cur != NIL && cur != NULL; cur = lisp_cdr(cur)) {
        LispObject *bv = require_bytevector(L, lisp_car(cur), "bytevector-append requires bytevectors");
        size_t len = LISP_BYTEVECTOR_LEN(bv);
        if (total > SIZE_MAX - len)
            return lisp_raise_typed(L, sym_program_error, "bytevector-append: result too large");
        total += len;
    }

    LispObject *result = lisp_make_bytevector(total);
    size_t offset = 0;
    for (LispObject *cur = args; cur != NIL && cur != NULL; cur = lisp_cdr(cur)) {
        LispObject *bv = lisp_car(cur);
        size_t len = LISP_BYTEVECTOR_LEN(bv);
        if (len > 0) {
            memcpy(LISP_BYTEVECTOR_DATA(result) + offset, LISP_BYTEVECTOR_DATA(bv), len);
            offset += len;
        }
    }
    return result;
}

/* ---- UTF-8 conversions ---- */

static LispObject *builtin_string_to_utf8(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    if (args == NIL)
        return lisp_raise_typed(L, sym_program_error, "string->utf8 requires at least 1 argument");

    LispObject *str_obj = lisp_car(args);
    if (LISP_TYPE(str_obj) != LISP_STRING)
        return lisp_raise_typed(L, sym_type_error, "string->utf8 requires a string");

    const char *str = LISP_STR_VAL(str_obj);
    size_t char_len = utf8_strlen(str);
    size_t start, end;
    parse_range(L, lisp_cdr(args), char_len, "string->utf8", &start, &end);

    size_t start_offset = utf8_byte_offset(str, start);
    size_t end_offset = utf8_byte_offset(str, end);
    size_t len = end_offset - start_offset;

    LispObject *bv = lisp_make_bytevector(len);
    if (len > 0)
        memcpy(LISP_BYTEVECTOR_DATA(bv), str + start_offset, len);
    return bv;
}

static LispObject *builtin_utf8_to_string(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    if (args == NIL)
        return lisp_raise_typed(L, sym_program_error, "utf8->string requires at least 1 argument");

    LispObject *bv = require_bytevector(L, lisp_car(args), "utf8->string requires a bytevector");
    size_t start, end;
    parse_range(L, lisp_cdr(args), LISP_BYTEVECTOR_LEN(bv), "utf8->string", &start, &end);

    const unsigned char *data = LISP_BYTEVECTOR_DATA(bv) + start;
    size_t len = end - start;
    size_t i = 0;
    while (i < len) {
        unsigned int cp = 0;
        size_t consumed = 0;
        if (!utf8_decode_one(data + i, len - i, &cp, &consumed) || cp == 0)
            return lisp_raise_typed(L, sym_type_error,
                                    "utf8->string: invalid UTF-8 or NUL byte");
        i += consumed;
    }

    char *out = GC_malloc(len + 1);
    if (len > 0)
        memcpy(out, data, len);
    out[len] = '\0';
    return lisp_make_string(out);
}

static LispObject *builtin_utf8_to_string_lossy(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    if (args == NIL)
        return lisp_raise_typed(L, sym_program_error, "utf8->string-lossy requires 1 argument");

    LispObject *bv = require_bytevector(L, lisp_car(args), "utf8->string-lossy requires a bytevector");
    size_t len = LISP_BYTEVECTOR_LEN(bv);
    const unsigned char *data = LISP_BYTEVECTOR_DATA(bv);

    if (len > (SIZE_MAX - 1) / 3)
        return lisp_raise_typed(L, sym_program_error, "utf8->string-lossy: bytevector too large");

    char *out = GC_malloc(len * 3 + 1);
    size_t pos = 0;
    size_t i = 0;
    while (i < len) {
        unsigned int cp = 0;
        size_t consumed = 0;
        if (utf8_decode_one(data + i, len - i, &cp, &consumed) && cp != 0) {
            pos += (size_t)utf8_put_codepoint(cp, out + pos);
            i += consumed;
        } else {
            pos += (size_t)utf8_put_codepoint(0xFFFD, out + pos);
            i += consumed > 0 ? consumed : 1;
        }
    }
    out[pos] = '\0';
    return lisp_make_string(out);
}

void register_bytevectors_builtins(Lisp *L, Environment *env)
{
    REGISTER("make-bytevector", builtin_make_bytevector);
    REGISTER("bytevector", builtin_bytevector);
    REGISTER("bytevector?", builtin_bytevector_question);
    REGISTER("bytevector-length", builtin_bytevector_length);
    REGISTER("bytevector-u8-ref", builtin_bytevector_u8_ref);
    REGISTER("bytevector-u8-set!", builtin_bytevector_u8_set_bang);
    REGISTER("bytevector-copy", builtin_bytevector_copy);
    REGISTER("bytevector-copy!", builtin_bytevector_copy_bang);
    REGISTER("bytevector-append", builtin_bytevector_append);
    REGISTER("string->utf8", builtin_string_to_utf8);
    REGISTER("utf8->string", builtin_utf8_to_string);
    REGISTER("utf8->string-lossy", builtin_utf8_to_string_lossy);
}
