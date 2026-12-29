#include "../include/lisp.h"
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

    case LISP_TAIL_CALL:
        append_str(buffer, size, pos, "#<tail-call>");
        break;

    case LISP_STRING_PORT:
        snprintf(temp, sizeof(temp), "#<string-port %zu/%zu>", LISP_STRING_PORT_CHAR_POS(obj),
                 LISP_STRING_PORT_CHAR_LEN(obj));
        append_str(buffer, size, pos, temp);
        break;

    case LISP_REGEX:
        append_str(buffer, size, pos, "#<regex>");
        break;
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

/* Helper functions for princ (prints directly to stdout, strings without quotes) */
static void princ_list(LispObject *obj);
static void princ_object(LispObject *obj);

static void princ_object(LispObject *obj)
{
    if (obj == NULL || obj == NIL) {
        printf("nil");
        return;
    }

    switch (LISP_TYPE(obj)) {
    case LISP_NIL:
        printf("nil");
        break;

    case LISP_NUMBER:
        printf("%.15g", LISP_NUM_VAL(obj));
        break;

    case LISP_STRING:
        /* Display strings without quotes (unlike lisp_print) */
        printf("%s", LISP_STR_VAL(obj));
        break;

    case LISP_SYMBOL:
        if (LISP_SYM_VAL(obj)->namespace != NULL) {
            printf("%s%s", LISP_SYM_VAL(obj)->namespace,
                   LISP_SYM_VAL(obj)->namespace_private ? "::" : ":");
        }
        printf("%s", LISP_SYM_VAL(obj)->name);
        break;

    case LISP_KEYWORD:
        printf("%s", LISP_SYM_VAL(obj)->name);
        break;

    case LISP_CONS:
        princ_list(obj);
        break;

    case LISP_BUILTIN:
        printf("#<builtin:%s>", LISP_BUILTIN_NAME(obj));
        break;

    case LISP_LAMBDA:
        printf("#<lambda ");
        if (LISP_LAMBDA_NAME(obj) != NULL) {
            printf("%s ", LISP_LAMBDA_NAME(obj));
        }
        /* Print full parameter list (shows &optional and &rest markers) */
        princ_object(LISP_LAMBDA_PARAMS(obj));
        printf(">");
        break;

    case LISP_MACRO:
        if (LISP_MACRO_NAME(obj) != NULL) {
            printf("#<macro:%s>", LISP_MACRO_NAME(obj));
        } else {
            printf("#<macro>");
        }
        break;

    case LISP_ERROR:
        printf("%s", lisp_print(obj));
        break;

    case LISP_INTEGER:
        printf("%lld", LISP_INT_VAL(obj));
        break;

    case LISP_CHAR:
    {
        /* princ prints the actual character, not the reader syntax */
        unsigned int cp = LISP_CHAR_VAL(obj);
        char utf8_buf[5];
        utf8_put_codepoint(cp, utf8_buf);
        printf("%s", utf8_buf);
        break;
    }

    case LISP_BOOLEAN:
        printf("%s", LISP_BOOL_VAL(obj) ? "#t" : "#f");
        break;

    case LISP_VECTOR:
        printf("#(");
        for (size_t i = 0; i < LISP_VECTOR_SIZE(obj); i++) {
            if (i > 0) {
                printf(" ");
            }
            princ_object(LISP_VECTOR_ITEMS(obj)[i]);
        }
        printf(")");
        break;

    case LISP_BYTEVECTOR:
        printf("#u8(");
        for (size_t i = 0; i < LISP_BYTEVECTOR_LEN(obj); i++) {
            if (i > 0) {
                printf(" ");
            }
            printf("%u", (unsigned)LISP_BYTEVECTOR_DATA(obj)[i]);
        }
        printf(")");
        break;

    case LISP_HASH_TABLE:
        printf("#<hash-table>");
        break;

    case LISP_FILE_STREAM:
        printf("#<file-stream>");
        break;

    case LISP_HANDLE:
        printf("#<handle %s%s>", LISP_HANDLE_TYPE(obj) ? LISP_HANDLE_TYPE(obj) : "?",
               LISP_HANDLE_CLOSED(obj) ? " (closed)" : "");
        break;

    case LISP_TAIL_CALL:
        printf("#<tail-call>");
        break;

    case LISP_STRING_PORT:
        printf("#<string-port %zu/%zu>", LISP_STRING_PORT_CHAR_POS(obj), LISP_STRING_PORT_CHAR_LEN(obj));
        break;

    case LISP_REGEX:
        printf("#<regex>");
        break;
    }
}

static void princ_list(LispObject *obj)
{
    printf("(");

    while (obj != NULL && obj != NIL && LISP_TYPE(obj) == LISP_CONS) {
        princ_object(LISP_CAR(obj));
        obj = LISP_CDR(obj);

        if (obj != NULL && obj != NIL) {
            if (LISP_TYPE(obj) == LISP_CONS) {
                printf(" ");
            } else {
                printf(" . ");
                princ_object(obj);
                break;
            }
        }
    }

    printf(")");
}

/* Common Lisp style printing functions */
void lisp_princ(LispObject *obj)
{
    princ_object(obj);
    fflush(stdout);
}

void lisp_prin1(LispObject *obj)
{
    char *str = lisp_print(obj);
    printf("%s", str);
    fflush(stdout);
}

void lisp_print_cl(LispObject *obj)
{
    printf("\n"); /* Newline BEFORE */
    lisp_prin1(obj);
    printf(" "); /* Space AFTER (Common Lisp spec) */
    fflush(stdout);
}
