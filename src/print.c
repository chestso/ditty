#include "../include/lisp.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void print_list(LispObject *obj, char **buffer, size_t *size, size_t *pos);
static void print_object(LispObject *obj, char **buffer, size_t *size, size_t *pos);
static void append_str(char **buffer, size_t *size, size_t *pos, const char *str);

static void append_str(char **buffer, size_t *size, size_t *pos, const char *str)
{
    size_t len = strlen(str);
    while (*pos + len + 1 > *size) {
        *size *= 2;
        char *new_buffer = GC_malloc(*size);
        memcpy(new_buffer, *buffer, *pos);
        *buffer = new_buffer;
    }
    strcpy(*buffer + *pos, str);
    *pos += len;
}

static void append_char(char **buffer, size_t *size, size_t *pos, char c)
{
    while (*pos + 2 > *size) {
        *size *= 2;
        char *new_buffer = GC_malloc(*size);
        memcpy(new_buffer, *buffer, *pos);
        *buffer = new_buffer;
    }
    (*buffer)[(*pos)++] = c;
    (*buffer)[*pos] = '\0';
}

/* Append string with proper escaping for Lisp output */
static void append_escaped_str(char **buffer, size_t *size, size_t *pos, const char *str)
{
    for (const char *p = str; *p; p++) {
        switch (*p) {
        case '\\':
            append_char(buffer, size, pos, '\\');
            append_char(buffer, size, pos, '\\');
            break;
        case '"':
            append_char(buffer, size, pos, '\\');
            append_char(buffer, size, pos, '"');
            break;
        case '\n':
            append_char(buffer, size, pos, '\\');
            append_char(buffer, size, pos, 'n');
            break;
        case '\t':
            append_char(buffer, size, pos, '\\');
            append_char(buffer, size, pos, 't');
            break;
        case '\r':
            append_char(buffer, size, pos, '\\');
            append_char(buffer, size, pos, 'r');
            break;
        default:
            append_char(buffer, size, pos, *p);
            break;
        }
    }
}

/* An error object printed as data: #<error TYPE "MESSAGE">. The multi-line
 * diagnostic is lisp_error_report(); only the CLI uses that, and only for a
 * signaled error. Keeping the two apart is what lets a captured error value
 * print as a value. */
static void print_error_data(LispObject *obj, char **buffer, size_t *size, size_t *pos)
{
    append_str(buffer, size, pos, "#<error ");

    if (LISP_ERROR_TYPE(obj) != NULL && LISP_TYPE(LISP_ERROR_TYPE(obj)) == LISP_SYMBOL) {
        append_str(buffer, size, pos, LISP_SYM_VAL(LISP_ERROR_TYPE(obj))->name);
    } else {
        append_str(buffer, size, pos, "error");
    }

    append_str(buffer, size, pos, " \"");
    append_escaped_str(buffer, size, pos, LISP_ERROR_MESSAGE(obj));
    append_str(buffer, size, pos, "\"");

    if (LISP_ERROR_DATA(obj) != NIL && LISP_ERROR_DATA(obj) != NULL) {
        append_str(buffer, size, pos, " ");
        print_object(LISP_ERROR_DATA(obj), buffer, size, pos);
    }

    append_str(buffer, size, pos, ">");
}

static void print_object(LispObject *obj, char **buffer, size_t *size, size_t *pos)
{
    char temp[256];

    if (obj == NULL || obj == NIL) {
        append_str(buffer, size, pos, "nil");
        return;
    }

    switch (LISP_TYPE(obj)) {
    case LISP_NIL:
        append_str(buffer, size, pos, "nil");
        break;

    case LISP_NUMBER:
        snprintf(temp, sizeof(temp), "%.15g", LISP_NUM_VAL(obj));
        append_str(buffer, size, pos, temp);
        break;

    case LISP_STRING:
        append_str(buffer, size, pos, "\"");
        append_escaped_str(buffer, size, pos, LISP_STR_VAL(obj));
        append_str(buffer, size, pos, "\"");
        break;

    case LISP_SYMBOL:
        if (LISP_SYM_VAL(obj)->namespace != NULL) {
            append_str(buffer, size, pos, LISP_SYM_VAL(obj)->namespace);
            append_str(buffer, size, pos, LISP_SYM_VAL(obj)->namespace_private ? "::" : ":");
        }
        append_str(buffer, size, pos, LISP_SYM_VAL(obj)->name);
        break;

    case LISP_KEYWORD:
        append_str(buffer, size, pos, LISP_SYM_VAL(obj)->name);
        break;

    case LISP_CONS:
        print_list(obj, buffer, size, pos);
        break;

    case LISP_BUILTIN:
        snprintf(temp, sizeof(temp), "#<builtin:%s>", LISP_BUILTIN_NAME(obj));
        append_str(buffer, size, pos, temp);
        break;

    case LISP_LAMBDA:
        append_str(buffer, size, pos, "#<lambda ");
        if (LISP_LAMBDA_NAME(obj) != NULL) {
            append_str(buffer, size, pos, LISP_LAMBDA_NAME(obj));
            append_str(buffer, size, pos, " ");
        }
        /* Print full parameter list (shows &optional and &rest markers) */
        print_object(LISP_LAMBDA_PARAMS(obj), buffer, size, pos);
        append_str(buffer, size, pos, ">");
        break;

    case LISP_MACRO:
        if (LISP_MACRO_NAME(obj) != NULL) {
            append_str(buffer, size, pos, "#<macro:");
            append_str(buffer, size, pos, LISP_MACRO_NAME(obj));
            append_str(buffer, size, pos, ">");
        } else {
            append_str(buffer, size, pos, "#<macro>");
        }
        break;

    case LISP_ERROR:
        print_error_data(obj, buffer, size, pos);
        break;

    case LISP_INTEGER:
        snprintf(temp, sizeof(temp), "%lld", LISP_INT_VAL(obj));
        append_str(buffer, size, pos, temp);
        break;

    case LISP_CHAR:
    {
        unsigned int cp = LISP_CHAR_VAL(obj);
        append_str(buffer, size, pos, "#\\");
        /* Named characters */
        if (cp == ' ')
            append_str(buffer, size, pos, "space");
        else if (cp == '\n')
            append_str(buffer, size, pos, "newline");
        else if (cp == '\t')
            append_str(buffer, size, pos, "tab");
        else if (cp == '\r')
            append_str(buffer, size, pos, "return");
        else if (cp == 0x1b)
            append_str(buffer, size, pos, "escape");
        else if (cp == 0)
            append_str(buffer, size, pos, "null");
        else if (cp == '\b')
            append_str(buffer, size, pos, "backspace");
        else if (cp == 0x7f)
            append_str(buffer, size, pos, "delete");
        else if (cp == '\a')
            append_str(buffer, size, pos, "alarm");
        else if (cp >= 0x21 && cp <= 0x7e) {
            /* Printable ASCII */
            char cbuf[2] = { (char)cp, '\0' };
            append_str(buffer, size, pos, cbuf);
        } else if (cp > 0x7f && cp <= 0xffff) {
            /* Unicode - use #\uXXXX format for BMP */
            snprintf(temp, sizeof(temp), "u%04x", cp);
            append_str(buffer, size, pos, temp);
        } else if (cp > 0xffff) {
            /* Unicode beyond BMP - use #\UXXXXXXXX format */
            snprintf(temp, sizeof(temp), "U%08x", cp);
            append_str(buffer, size, pos, temp);
        } else {
            /* Non-printable control chars - use #\xXX format */
            snprintf(temp, sizeof(temp), "x%02x", cp);
            append_str(buffer, size, pos, temp);
        }
        break;
    }

    case LISP_BOOLEAN:
        append_str(buffer, size, pos, LISP_BOOL_VAL(obj) ? "#t" : "#f");
        break;

    case LISP_VECTOR:
        append_str(buffer, size, pos, "#(");
        for (size_t i = 0; i < LISP_VECTOR_SIZE(obj); i++) {
            if (i > 0) {
                append_str(buffer, size, pos, " ");
            }
            print_object(LISP_VECTOR_ITEMS(obj)[i], buffer, size, pos);
        }
        append_str(buffer, size, pos, ")");
        break;

    case LISP_BYTEVECTOR:
        append_str(buffer, size, pos, "#u8(");
        for (size_t i = 0; i < LISP_BYTEVECTOR_LEN(obj); i++) {
            if (i > 0) {
                append_str(buffer, size, pos, " ");
            }
            snprintf(temp, sizeof(temp), "%u", (unsigned)LISP_BYTEVECTOR_DATA(obj)[i]);
            append_str(buffer, size, pos, temp);
        }
        append_str(buffer, size, pos, ")");
        break;

    case LISP_HASH_TABLE:
        append_str(buffer, size, pos, "#<hash-table>");
        break;

    case LISP_FILE_STREAM:
        append_str(buffer, size, pos, "#<file-stream>");
        break;

    case LISP_HANDLE:
        append_str(buffer, size, pos, "#<handle ");
        append_str(buffer, size, pos, LISP_HANDLE_TYPE(obj) ? LISP_HANDLE_TYPE(obj) : "?");
        if (LISP_HANDLE_CLOSED(obj))
            append_str(buffer, size, pos, " (closed)");
        append_str(buffer, size, pos, ">");
        break;

    case LISP_STRING_PORT:
        snprintf(temp, sizeof(temp), "#<string-port %zu/%zu>", LISP_STRING_PORT_CHAR_POS(obj),
                 LISP_STRING_PORT_CHAR_LEN(obj));
        append_str(buffer, size, pos, temp);
        break;

    case LISP_REGEX:
        append_str(buffer, size, pos, "#<regex>");
        break;

    case LISP_FIBER:
    {
        switch (LISP_FIBER_STATE(obj)) {
        case FIBER_NEW:
            append_str(buffer, size, pos, "#<fiber new>");
            break;
        case FIBER_RUNNING:
            append_str(buffer, size, pos, "#<fiber running>");
            break;
        case FIBER_SUSPENDED:
            append_str(buffer, size, pos, "#<fiber suspended>");
            break;
        case FIBER_FULFILLED:
            append_str(buffer, size, pos, "#<fiber fulfilled>");
            break;
        case FIBER_REJECTED:
            append_str(buffer, size, pos, "#<fiber rejected>");
            break;
        case FIBER_ABORTED:
            append_str(buffer, size, pos, "#<fiber aborted>");
            break;
        default:
            append_str(buffer, size, pos, "#<fiber>");
            break;
        }
        break;
    }
    }
}

static void print_list(LispObject *obj, char **buffer, size_t *size, size_t *pos)
{
    append_str(buffer, size, pos, "(");

    while (obj != NULL && obj != NIL && LISP_TYPE(obj) == LISP_CONS) {
        print_object(LISP_CAR(obj), buffer, size, pos);
        obj = LISP_CDR(obj);

        if (obj != NULL && obj != NIL) {
            if (LISP_TYPE(obj) == LISP_CONS) {
                append_str(buffer, size, pos, " ");
            } else {
                append_str(buffer, size, pos, " . ");
                print_object(obj, buffer, size, pos);
                break;
            }
        }
    }

    append_str(buffer, size, pos, ")");
}

char *lisp_print(LispObject *obj)
{
    size_t size = 256;
    size_t pos = 0;
    char *buffer = GC_malloc(size);
    buffer[0] = '\0';

    print_object(obj, &buffer, &size, &pos);

    return buffer;
}

/* The diagnostic for a signaled error: type, message, optional data and the
 * stack captured at the signal point. The CLI prints this (to stderr) when a
 * lisp_try_* call returns LISP_SIGNALED; a caught error value goes through
 * lisp_print() instead. */
char *lisp_error_report(LispObject *error)
{
    size_t size = 256;
    size_t pos = 0;
    char *buffer = GC_malloc(size);
    buffer[0] = '\0';

    if (error == NULL || LISP_TYPE(error) != LISP_ERROR) {
        append_str(&buffer, &size, &pos, "ERROR: ");
        print_object(error, &buffer, &size, &pos);
        return buffer;
    }

    append_str(&buffer, &size, &pos, "ERROR: [");
    if (LISP_ERROR_TYPE(error) != NULL && LISP_TYPE(LISP_ERROR_TYPE(error)) == LISP_SYMBOL) {
        append_str(&buffer, &size, &pos, LISP_SYM_VAL(LISP_ERROR_TYPE(error))->name);
    } else {
        append_str(&buffer, &size, &pos, "simple-error");
    }
    append_str(&buffer, &size, &pos, "] ");
    append_str(&buffer, &size, &pos, LISP_ERROR_MESSAGE(error));

    if (LISP_ERROR_DATA(error) != NIL && LISP_ERROR_DATA(error) != NULL) {
        append_str(&buffer, &size, &pos, " (data: ");
        print_object(LISP_ERROR_DATA(error), &buffer, &size, &pos);
        append_str(&buffer, &size, &pos, ")");
    }

    if (LISP_ERROR_STACK_TRACE(error) != NIL && LISP_ERROR_STACK_TRACE(error) != NULL) {
        LispObject *stack = LISP_ERROR_STACK_TRACE(error);
        append_str(&buffer, &size, &pos, "\nCall stack:");
        int frame_num = 0;
        while (stack != NIL && LISP_TYPE(stack) == LISP_CONS && frame_num < 20) {
            append_str(&buffer, &size, &pos, "\n  at ");
            print_object(lisp_car(stack), &buffer, &size, &pos);
            stack = lisp_cdr(stack);
            frame_num++;
        }
    }

    return buffer;
}

/* princ rendering (strings and characters without quotes) into a buffer,
 * mirroring print_object above. The printing builtins send the result to
 * the interpreter's output sink; lisp_princ() is the stdout convenience. */
static void princ_list(LispObject *obj, char **buffer, size_t *size, size_t *pos);
static void princ_object(LispObject *obj, char **buffer, size_t *size, size_t *pos);

/* printf into the growing princ buffer. Long strings (princ of a big
 * string value) get a right-sized scratch buffer, never a truncated one. */
static void princ_printf(char **buffer, size_t *size, size_t *pos, const char *fmt, ...)
{
    va_list ap;
    char tmp[256];
    va_start(ap, fmt);
    int need = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (need < 0)
        return;
    if ((size_t)need < sizeof(tmp)) {
        append_str(buffer, size, pos, tmp);
        return;
    }
    char *big = GC_malloc((size_t)need + 1);
    va_start(ap, fmt);
    vsnprintf(big, (size_t)need + 1, fmt, ap);
    va_end(ap);
    append_str(buffer, size, pos, big);
}

static void princ_object(LispObject *obj, char **buffer, size_t *size, size_t *pos)
{
    if (obj == NULL || obj == NIL) {
        append_str(buffer, size, pos, "nil");
        return;
    }

    switch (LISP_TYPE(obj)) {
    case LISP_NIL:
        princ_printf(buffer, size, pos, "nil");
        break;

    case LISP_NUMBER:
        princ_printf(buffer, size, pos, "%.15g", LISP_NUM_VAL(obj));
        break;

    case LISP_STRING:
        /* Display strings without quotes (unlike lisp_print) */
        princ_printf(buffer, size, pos, "%s", LISP_STR_VAL(obj));
        break;

    case LISP_SYMBOL:
        if (LISP_SYM_VAL(obj)->namespace != NULL) {
            princ_printf(buffer, size, pos, "%s%s", LISP_SYM_VAL(obj)->namespace,
                         LISP_SYM_VAL(obj)->namespace_private ? "::" : ":");
        }
        princ_printf(buffer, size, pos, "%s", LISP_SYM_VAL(obj)->name);
        break;

    case LISP_KEYWORD:
        princ_printf(buffer, size, pos, "%s", LISP_SYM_VAL(obj)->name);
        break;

    case LISP_CONS:
        princ_list(obj, buffer, size, pos);
        break;

    case LISP_BUILTIN:
        princ_printf(buffer, size, pos, "#<builtin:%s>", LISP_BUILTIN_NAME(obj));
        break;

    case LISP_LAMBDA:
        princ_printf(buffer, size, pos, "#<lambda ");
        if (LISP_LAMBDA_NAME(obj) != NULL) {
            princ_printf(buffer, size, pos, "%s ", LISP_LAMBDA_NAME(obj));
        }
        /* Print full parameter list (shows &optional and &rest markers) */
        princ_object(LISP_LAMBDA_PARAMS(obj), buffer, size, pos);
        princ_printf(buffer, size, pos, ">");
        break;

    case LISP_MACRO:
        if (LISP_MACRO_NAME(obj) != NULL) {
            princ_printf(buffer, size, pos, "#<macro:%s>", LISP_MACRO_NAME(obj));
        } else {
            princ_printf(buffer, size, pos, "#<macro>");
        }
        break;

    case LISP_ERROR:
        princ_printf(buffer, size, pos, "%s", lisp_print(obj));
        break;

    case LISP_INTEGER:
        princ_printf(buffer, size, pos, "%lld", LISP_INT_VAL(obj));
        break;

    case LISP_CHAR:
    {
        /* princ prints the actual character, not the reader syntax */
        unsigned int cp = LISP_CHAR_VAL(obj);
        char utf8_buf[5];
        utf8_put_codepoint(cp, utf8_buf);
        princ_printf(buffer, size, pos, "%s", utf8_buf);
        break;
    }

    case LISP_BOOLEAN:
        princ_printf(buffer, size, pos, "%s", LISP_BOOL_VAL(obj) ? "#t" : "#f");
        break;

    case LISP_VECTOR:
        princ_printf(buffer, size, pos, "#(");
        for (size_t i = 0; i < LISP_VECTOR_SIZE(obj); i++) {
            if (i > 0) {
                princ_printf(buffer, size, pos, " ");
            }
            princ_object(LISP_VECTOR_ITEMS(obj)[i], buffer, size, pos);
        }
        princ_printf(buffer, size, pos, ")");
        break;

    case LISP_BYTEVECTOR:
        princ_printf(buffer, size, pos, "#u8(");
        for (size_t i = 0; i < LISP_BYTEVECTOR_LEN(obj); i++) {
            if (i > 0) {
                princ_printf(buffer, size, pos, " ");
            }
            princ_printf(buffer, size, pos, "%u", (unsigned)LISP_BYTEVECTOR_DATA(obj)[i]);
        }
        princ_printf(buffer, size, pos, ")");
        break;

    case LISP_HASH_TABLE:
        princ_printf(buffer, size, pos, "#<hash-table>");
        break;

    case LISP_FILE_STREAM:
        princ_printf(buffer, size, pos, "#<file-stream>");
        break;

    case LISP_HANDLE:
        princ_printf(buffer, size, pos, "#<handle %s%s>", LISP_HANDLE_TYPE(obj) ? LISP_HANDLE_TYPE(obj) : "?",
                     LISP_HANDLE_CLOSED(obj) ? " (closed)" : "");
        break;

    case LISP_STRING_PORT:
        princ_printf(buffer, size, pos, "#<string-port %zu/%zu>", LISP_STRING_PORT_CHAR_POS(obj), LISP_STRING_PORT_CHAR_LEN(obj));
        break;

    case LISP_REGEX:
        princ_printf(buffer, size, pos, "#<regex>");
        break;

    case LISP_FIBER:
    {
        const char *state = "?";
        switch (LISP_FIBER_STATE(obj)) {
        case FIBER_NEW:
            state = "new";
            break;
        case FIBER_RUNNING:
            state = "running";
            break;
        case FIBER_SUSPENDED:
            state = "suspended";
            break;
        case FIBER_FULFILLED:
            state = "fulfilled";
            break;
        case FIBER_REJECTED:
            state = "rejected";
            break;
        case FIBER_ABORTED:
            state = "aborted";
            break;
        }
        princ_printf(buffer, size, pos, "#<fiber %s>", state);
        break;
    }
    }
}

static void princ_list(LispObject *obj, char **buffer, size_t *size, size_t *pos)
{
    princ_printf(buffer, size, pos, "(");

    while (obj != NULL && obj != NIL && LISP_TYPE(obj) == LISP_CONS) {
        princ_object(LISP_CAR(obj), buffer, size, pos);
        obj = LISP_CDR(obj);

        if (obj != NULL && obj != NIL) {
            if (LISP_TYPE(obj) == LISP_CONS) {
                princ_printf(buffer, size, pos, " ");
            } else {
                princ_printf(buffer, size, pos, " . ");
                princ_object(obj, buffer, size, pos);
                break;
            }
        }
    }

    princ_printf(buffer, size, pos, ")");
}

char *lisp_princ_string(LispObject *obj)
{
    size_t size = 256;
    size_t pos = 0;
    char *buffer = GC_malloc(size);
    buffer[0] = '\0';
    princ_object(obj, &buffer, &size, &pos);
    return buffer;
}

/* ---- Output sink ---- */

void lisp_set_output(Lisp *L, LispOutputFn fn, void *data)
{
    if (!L)
        return;
    L->output_fn = fn;
    L->output_data = data;
}

void lisp_output_write(Lisp *L, const char *text)
{
    if (L && L->output_fn) {
        L->output_fn(L->output_data, text);
        return;
    }
    fputs(text, stdout);
    fflush(stdout);
}

void lisp_set_output_flush(Lisp *L, LispFlushFn fn, void *data)
{
    if (!L)
        return;
    L->flush_fn = fn;
    L->flush_data = data;
}

void lisp_flush_output(Lisp *L)
{
    if (L && L->flush_fn) {
        L->flush_fn(L->flush_data);
        return;
    }
    if (!L || !L->output_fn)
        fflush(stdout);
}

/* Stdout conveniences for C hosts. The Lisp printing builtins go through
 * lisp_output_write() so the host can redirect them. */
void lisp_princ(LispObject *obj)
{
    fputs(lisp_princ_string(obj), stdout);
    fflush(stdout);
}

void lisp_prin1(LispObject *obj)
{
    fputs(lisp_print(obj), stdout);
    fflush(stdout);
}

void lisp_print_cl(LispObject *obj)
{
    fputc('\n', stdout); /* Newline BEFORE */
    fputs(lisp_print(obj), stdout);
    fputc(' ', stdout); /* Space AFTER (Common Lisp spec) */
    fflush(stdout);
}
