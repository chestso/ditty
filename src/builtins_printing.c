#include "builtins_internal.h"

static LispObject *builtin_princ(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("princ");

    LispObject *obj = lisp_car(args);
    lisp_output_write(L, lisp_princ_string(obj));

    /* Return the object (Common Lisp convention) */
    return obj;
}

static LispObject *builtin_prin1(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("prin1");

    LispObject *obj = lisp_car(args);
    lisp_output_write(L, lisp_print(obj));

    /* Return the object (Common Lisp convention) */
    return obj;
}

static LispObject *builtin_print_cl(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("print");

    LispObject *obj = lisp_car(args);
    /* Common Lisp print: newline before, space after. */
    lisp_output_write(L, "\n");
    lisp_output_write(L, lisp_print(obj));
    lisp_output_write(L, " ");

    /* Return the object (Common Lisp convention) */
    return obj;
}

/* ---- format helpers ---- */

typedef struct
{
    char *data;
    size_t len;
    size_t cap;
} FmtBuf;

static void fmt_reserve(FmtBuf *b, size_t extra)
{
    size_t need = b->len + extra + 1;
    if (need <= b->cap)
        return;
    size_t ncap = b->cap ? b->cap : 64;
    while (ncap < need)
        ncap *= 2;
    char *nd = GC_malloc(ncap);
    if (b->len > 0)
        memcpy(nd, b->data, b->len);
    b->data = nd;
    b->cap = ncap;
}

static void fmt_append_n(FmtBuf *b, const char *s, size_t n)
{
    fmt_reserve(b, n);
    if (n > 0)
        memcpy(b->data + b->len, s, n);
    b->len += n;
}

static void fmt_append(FmtBuf *b, const char *s)
{
    fmt_append_n(b, s, strlen(s));
}

static void fmt_append_char(FmtBuf *b, char c)
{
    fmt_append_n(b, &c, 1);
}

/* Append S, right-aligned in a field of at least WIDTH columns (spaces on
 * the left). */
static void fmt_append_padded(FmtBuf *b, const char *s, int width)
{
    size_t n = strlen(s);
    size_t pad = (width > 0 && (size_t)width > n) ? (size_t)width - n : 0;
    for (size_t i = 0; i < pad; i++)
        fmt_append_char(b, ' ');
    fmt_append_n(b, s, n);
}

/* Consume the next format argument, or signal program-error when absent. */
static LispObject *fmt_take_arg(Lisp *L, LispObject **args)
{
    if (*args == NIL)
        return lisp_raise_typed(L, sym_program_error,
                                "format: not enough arguments for format directives");
    LispObject *arg = lisp_car(*args);
    *args = lisp_cdr(*args);
    return arg;
}

static char *fmt_hex_integer(long long v)
{
    unsigned long long mag;
    int neg = v < 0;
    if (neg)
        mag = (unsigned long long)(-(v + 1)) + 1ULL;
    else
        mag = (unsigned long long)v;
    char tmp[32];
    snprintf(tmp, sizeof(tmp), neg ? "-%llX" : "%llX", mag);
    return GC_strdup(tmp);
}

static char *fmt_fixed_double(double d, int precision)
{
    if (precision < 0)
        precision = 0;
    if (precision > 1000)
        precision = 1000;
    size_t cap = (size_t)precision + 512;
    char *buf = GC_malloc(cap);
    snprintf(buf, cap, "%.*f", precision, d);
    return buf;
}

static LispObject *builtin_format(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    if (args == NIL || lisp_cdr(args) == NIL) {
        return lisp_raise_typed(L, sym_program_error, "format requires at least 2 arguments");
    }

    LispObject *dest = lisp_car(args);
    LispObject *format_str_obj = lisp_car(lisp_cdr(args));

    if (LISP_TYPE(format_str_obj) != LISP_STRING) {
        return lisp_raise_typed(L, sym_type_error, "format requires a string as format argument");
    }

    const char *format_str = LISP_STR_VAL(format_str_obj);
    LispObject *current_arg = lisp_cdr(lisp_cdr(args));

    FmtBuf out = { NULL, 0, 0 };

    const char *p = format_str;
    while (*p) {
        if (*p != '~') {
            fmt_append_char(&out, *p++);
            continue;
        }

        const char *directive_start = p;
        p++; /* skip '~' */
        if (*p == '\0') {
            fmt_append_char(&out, '~');
            break;
        }

        /* Optional numeric parameters: ~MINCOL[,PRECISION]D */
        int params[2] = { 0, 0 };
        int nparams = 0;
        while (isdigit((unsigned char)*p) || *p == ',') {
            int val = 0;
            while (isdigit((unsigned char)*p)) {
                if (val < 100000)
                    val = val * 10 + (*p - '0');
                p++;
            }
            if (nparams < 2)
                params[nparams++] = val;
            if (*p == ',')
                p++;
            else
                break;
        }
        if (*p == '\0') {
            fmt_append_n(&out, directive_start, (size_t)(p - directive_start));
            break;
        }

        char directive = *p++;
        int mincol = nparams >= 1 ? params[0] : 0;
        int precision = nparams >= 2 ? params[1] : -1;

        if (directive == '%') {
            fmt_append_char(&out, '\n');
        } else if (directive == '~') {
            fmt_append_char(&out, '~');
        } else if (directive == 'A' || directive == 'a') {
            LispObject *arg = fmt_take_arg(L, &current_arg);
            const char *s = (LISP_TYPE(arg) == LISP_STRING)
                                ? LISP_STR_VAL(arg)
                                : lisp_print(arg);
            fmt_append_padded(&out, s, mincol);
        } else if (directive == 'S' || directive == 's') {
            LispObject *arg = fmt_take_arg(L, &current_arg);
            fmt_append_padded(&out, lisp_print(arg), mincol);
        } else if (directive == 'D' || directive == 'd') {
            LispObject *arg = fmt_take_arg(L, &current_arg);
            if (LISP_TYPE(arg) != LISP_INTEGER)
                return lisp_raise_typed(L, sym_type_error, "format: ~D requires an integer");
            fmt_append_padded(&out, lisp_print(arg), mincol);
        } else if (directive == 'X' || directive == 'x') {
            LispObject *arg = fmt_take_arg(L, &current_arg);
            if (LISP_TYPE(arg) != LISP_INTEGER)
                return lisp_raise_typed(L, sym_type_error, "format: ~X requires an integer");
            fmt_append_padded(&out, fmt_hex_integer(LISP_INT_VAL(arg)), mincol);
        } else if (directive == 'F' || directive == 'f') {
            LispObject *arg = fmt_take_arg(L, &current_arg);
            LispType t = LISP_TYPE(arg);
            if (t != LISP_INTEGER && t != LISP_NUMBER)
                return lisp_raise_typed(L, sym_type_error, "format: ~F requires a number");
            if (precision < 0) {
                fmt_append_padded(&out, lisp_print(arg), mincol);
            } else {
                double d = (t == LISP_INTEGER) ? (double)LISP_INT_VAL(arg)
                                               : LISP_NUM_VAL(arg);
                fmt_append_padded(&out, fmt_fixed_double(d, precision), mincol);
            }
        } else {
            /* Unknown directive: keep the literal text (with any params). */
            fmt_append_char(&out, '~');
            fmt_append_n(&out, directive_start + 1,
                         (size_t)(p - (directive_start + 1)));
        }
    }

    fmt_reserve(&out, 0);
    out.data[out.len] = '\0';

    /* Handle destination */
    if (dest == NIL) {
        /* Return as string */
        return lisp_make_string(out.data);
    } else if (LISP_TYPE(dest) == LISP_BOOLEAN && LISP_BOOL_VAL(dest)) {
        /* Output to the interpreter's sink (stdout unless redirected) */
        lisp_output_write(L, out.data);
        return NIL;
    } else {
        return lisp_raise_typed(L, sym_type_error, "format: invalid destination (use nil for string or #t for stdout)");
    }
}

static LispObject *builtin_terpri(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    (void)args;
    lisp_output_write(L, "\n");
    return NIL;
}

static LispObject *builtin_flush_output(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    if (args == NIL) {
        lisp_flush_output(L);
        return NIL;
    }
    if (lisp_cdr(args) != NIL)
        return lisp_raise_typed(L, sym_program_error, "flush-output takes at most 1 argument");

    LispObject *port = lisp_car(args);
    if (port == NIL) {
        lisp_flush_output(L);
        return NIL;
    }
    if (LISP_TYPE(port) == LISP_FILE_STREAM) {
        FILE *fp = LISP_FILE_FP(port);
        if (fp == NULL)
            return lisp_raise_typed(L, sym_stream_error, "flush-output: file is closed");
        if (fflush(fp) != 0)
            return lisp_raise_typed(L, sym_stream_error, "flush-output: flush failed");
        return NIL;
    }
    if (LISP_TYPE(port) == LISP_STRING_PORT)
        return NIL; /* Memory-backed: nothing buffered. */
    return lisp_raise_typed(L, sym_type_error, "flush-output: expected an output stream, string port, or nil");
}

void register_printing_builtins(Lisp *L, Environment *env)
{
    REGISTER("princ", builtin_princ);
    REGISTER("prin1", builtin_prin1);
    REGISTER("print", builtin_print_cl);
    REGISTER("format", builtin_format);
    REGISTER("terpri", builtin_terpri);
    REGISTER("flush-output", builtin_flush_output);
}
