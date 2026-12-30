#include "builtins_internal.h"
#include "condition_internal.h"
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

/* Helper function to create a file stream object. EOL state starts as
 * LF ("\n"); read-mode opens subsequently run detect_eol_from_file to
 * upgrade to "\r\n" if the source is CRLF. */
LispObject *lisp_make_file_stream(Lisp *L, FILE *file)
{
    LispObject *obj = GC_malloc(sizeof(LispObject));
    obj->type = LISP_FILE_STREAM;
    obj->value.file.fp = file;
    obj->value.file.eol[0] = '\n';
    obj->value.file.eol[1] = '\0';
    lisp_handle_register(L, obj);
    return obj;
}

static LispObject *builtin_close(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("close");

    LispObject *stream_obj = lisp_car(args);
    if (LISP_TYPE(stream_obj) != LISP_FILE_STREAM) {
        return lisp_raise_typed(L, sym_type_error, "close requires a file stream");
    }

    if (LISP_FILE_FP(stream_obj) != NULL) {
        fclose(LISP_FILE_FP(stream_obj));
        LISP_FILE_FP(stream_obj) = NULL;
    }
    lisp_handle_unregister(L, stream_obj);

    return NIL;
}

static LispObject *builtin_read_line(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("read-line");

    LispObject *stream_obj = lisp_car(args);
    if (LISP_TYPE(stream_obj) != LISP_FILE_STREAM) {
        return lisp_raise_typed(L, sym_type_error, "read-line requires a file stream");
    }

    FILE *file = LISP_FILE_FP(stream_obj);
    if (file == NULL) {
        return lisp_raise_typed(L, sym_stream_error, "read-line: file is closed");
    }

    /* Read line with dynamic buffer */
    size_t size = 256;
    char *buffer = GC_malloc(size);
    size_t pos = 0;

    int c;
    while ((c = fgetc(file)) != EOF) {
        if (c == '\n') {
            /* Unix line ending */
            break;
        } else if (c == '\r') {
            /* Check for Windows (\r\n) or old Mac (\r) line ending */
            int next_c = fgetc(file);
            if (next_c == '\n') {
                /* Windows line ending \r\n */
                break;
            } else if (next_c != EOF) {
                /* Old Mac line ending \r, put back the character */
                ungetc(next_c, file);
            }
            /* We got \r, now break */
            break;
        }

        if (pos >= size - 1) {
            size *= 2;
            char *new_buffer = GC_malloc(size);
            strncpy(new_buffer, buffer, pos);
            buffer = new_buffer;
        }

        buffer[pos++] = c;
    }

    /* Check for EOF without newline */
    if (pos == 0 && c == EOF) {
        return NIL; /* End of file */
    }

    buffer[pos] = '\0';
    return lisp_make_string(buffer);
}

/* Helper: write BYTES of LEN to FP, translating each '\n' byte into the
 * stream's configured EOL sequence. Used by write-line and write-string
 * so that any \n found in user-supplied text comes out as \r\n on a
 * CRLF-mode stream, Emacs-Lisp-style. */
static void write_with_eol_translation(FILE *fp, const char *bytes, size_t len,
                                       const char *eol)
{
    size_t eol_len = strlen(eol);
    /* Fast path: if EOL is just "\n", write bytes verbatim. */
    if (eol_len == 1 && eol[0] == '\n') {
        fwrite(bytes, 1, len, fp);
        return;
    }
    for (size_t i = 0; i < len; i++) {
        if (bytes[i] == '\n') {
            fwrite(eol, 1, eol_len, fp);
        } else {
            fputc((unsigned char)bytes[i], fp);
        }
    }
}

static LispObject *builtin_write_line(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    if (args == NIL) {
        return lisp_raise_typed(L, sym_program_error, "write-line requires at least 1 argument");
    }

    LispObject *stream_obj = lisp_car(args);
    if (LISP_TYPE(stream_obj) != LISP_FILE_STREAM) {
        return lisp_raise_typed(L, sym_type_error, "write-line requires a file stream");
    }

    FILE *file = LISP_FILE_FP(stream_obj);
    if (file == NULL) {
        return lisp_raise_typed(L, sym_stream_error, "write-line: file is closed");
    }

    LispObject *rest = lisp_cdr(args);
    if (rest == NIL) {
        return lisp_raise_typed(L, sym_type_error, "write-line requires a string to write");
    }

    LispObject *text_obj = lisp_car(rest);
    if (LISP_TYPE(text_obj) != LISP_STRING) {
        return lisp_raise_typed(L, sym_type_error, "write-line requires a string");
    }

    const char *text = LISP_STR_VAL(text_obj);
    const char *eol = LISP_FILE_EOL(stream_obj);
    /* Write the body (translating any embedded \n), then the EOL. */
    write_with_eol_translation(file, text, strlen(text), eol);
    fwrite(eol, 1, strlen(eol), file);
    fflush(file);

    return text_obj;
}

static LispObject *builtin_write_string(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    if (args == NIL) {
        return lisp_raise_typed(L, sym_program_error, "write-string requires at least 1 argument");
    }

    LispObject *stream_obj = lisp_car(args);
    if (LISP_TYPE(stream_obj) != LISP_FILE_STREAM) {
        return lisp_raise_typed(L, sym_type_error, "write-string requires a file stream");
    }

    FILE *file = LISP_FILE_FP(stream_obj);
    if (file == NULL) {
        return lisp_raise_typed(L, sym_stream_error, "write-string: file is closed");
    }

    LispObject *rest = lisp_cdr(args);
    if (rest == NIL) {
        return lisp_raise_typed(L, sym_type_error, "write-string requires a string to write");
    }

    LispObject *text_obj = lisp_car(rest);
    if (LISP_TYPE(text_obj) != LISP_STRING) {
        return lisp_raise_typed(L, sym_type_error, "write-string requires a string");
    }

    const char *text = LISP_STR_VAL(text_obj);
    const char *eol = LISP_FILE_EOL(stream_obj);
    /* Translate any \n in the string to the stream's EOL. No trailing
     * terminator is added — this is the verbatim-with-EOL-translation
     * primitive that lets callers write arbitrary content without
     * worrying about double-newlines at EOF. */
    write_with_eol_translation(file, text, strlen(text), eol);
    fflush(file);

    return text_obj;
}

/* On Windows, switch a standard-I/O stream to binary mode so read-bytes and
 * write-bytes never get CRLF or Ctrl-Z translation. */
static void stream_set_binary(FILE *file)
{
#ifdef _WIN32
    _setmode(_fileno(file), _O_BINARY);
#else
    (void)file;
#endif
}

static LispObject *builtin_read_bytes(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_2("read-bytes");

    LispObject *stream_obj = lisp_car(args);
    LispObject *count_obj = lisp_car(lisp_cdr(args));
    if (LISP_TYPE(stream_obj) != LISP_FILE_STREAM)
        return lisp_raise_typed(L, sym_type_error, "read-bytes requires a file stream");
    if (LISP_TYPE(count_obj) != LISP_INTEGER)
        return lisp_raise_typed(L, sym_type_error, "read-bytes: count must be an integer");

    long long count_ll = LISP_INT_VAL(count_obj);
    if (count_ll < 0)
        return lisp_raise_typed(L, sym_type_error, "read-bytes: count must be non-negative");
    if ((unsigned long long)count_ll > (unsigned long long)SIZE_MAX ||
        (long long)(size_t)count_ll != count_ll)
        return lisp_raise_typed(L, sym_type_error, "read-bytes: count too large");

    FILE *file = LISP_FILE_FP(stream_obj);
    if (file == NULL)
        return lisp_raise_typed(L, sym_stream_error, "read-bytes: file is closed");
    if (count_ll == 0)
        return lisp_make_bytevector(0);

    size_t count = (size_t)count_ll;
    stream_set_binary(file);
    LispObject *bv = lisp_make_bytevector(count);
    size_t got = fread(LISP_BYTEVECTOR_DATA(bv), 1, count, file);
    if (got == 0) {
        if (ferror(file))
            return lisp_raise_typed(L, sym_stream_error, "read-bytes: read failed");
        return NIL; /* EOF */
    }
    LISP_BYTEVECTOR_LEN(bv) = got;
    return bv;
}

static LispObject *builtin_write_bytes(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_2("write-bytes");

    LispObject *stream_obj = lisp_car(args);
    LispObject *bv = lisp_car(lisp_cdr(args));
    if (LISP_TYPE(stream_obj) != LISP_FILE_STREAM)
        return lisp_raise_typed(L, sym_type_error, "write-bytes requires a file stream");
    if (LISP_TYPE(bv) != LISP_BYTEVECTOR)
        return lisp_raise_typed(L, sym_type_error, "write-bytes requires a bytevector");

    FILE *file = LISP_FILE_FP(stream_obj);
    if (file == NULL)
        return lisp_raise_typed(L, sym_stream_error, "write-bytes: file is closed");

    size_t len = LISP_BYTEVECTOR_LEN(bv);
    if (len > 0) {
        stream_set_binary(file);
        size_t written = fwrite(LISP_BYTEVECTOR_DATA(bv), 1, len, file);
        if (written != len)
            return lisp_raise_typed(L, sym_stream_error, "write-bytes: write failed");
        fflush(file);
    }
    return bv;
}

static LispObject *builtin_stream_eol(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("stream-eol");

    LispObject *stream_obj = lisp_car(args);
    if (LISP_TYPE(stream_obj) != LISP_FILE_STREAM) {
        return lisp_raise_typed(L, sym_type_error, "stream-eol requires a file stream");
    }

    return lisp_make_string(LISP_FILE_EOL(stream_obj));
}

/* Read the first S-expression from a string, as data (unevaluated).
 * Parse failures raise with the reader's typed error, like read-sexp. */
static LispObject *builtin_read_from_string(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("read-from-string");

    LispObject *arg = lisp_car(args);
    if (LISP_TYPE(arg) != LISP_STRING)
        return lisp_raise_typed(L, sym_type_error, "read-from-string requires a string");

    const char *input = LISP_STR_VAL(arg);
    LispObject *expr = lisp_read(L, &input);
    if (expr == NULL)
        return NIL; /* empty or whitespace/comment-only input */
    if (LISP_TYPE(expr) == LISP_ERROR)
        return lisp_raise(L, expr);
    return expr;
}

/* Read S-expressions from file */
static LispObject *builtin_read_sexp(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("read-sexp");

    LispObject *arg = lisp_car(args);
    FILE *file = NULL;
    char *buffer = NULL;

    /* A stream you already hold is core; obtaining one is fs:open. */
    if (LISP_TYPE(arg) == LISP_FILE_STREAM) {
        file = LISP_FILE_FP(arg);
        if (file == NULL) {
            return lisp_raise_typed(L, sym_stream_error, "read-sexp: file is closed");
        }
    } else if (LISP_TYPE(arg) == LISP_STRING_PORT) {
        if (LISP_STRING_PORT_IS_OUTPUT(arg)) {
            return lisp_raise_typed(L, sym_type_error,
                                    "read-sexp requires an input string port");
        }
        size_t pos = LISP_STRING_PORT_BYTE_POS(arg);
        size_t total = LISP_STRING_PORT_BYTE_LEN(arg);
        if (pos > total) {
            pos = total;
        }
        size_t len = total - pos;
        buffer = GC_malloc(len + 1);
        if (len > 0) {
            memcpy(buffer, LISP_STRING_PORT_BUFFER(arg) + pos, len);
        }
        buffer[len] = '\0';
        /* Reading consumes the remaining source, like a stream read. */
        LISP_STRING_PORT_BYTE_POS(arg) = total;
        LISP_STRING_PORT_CHAR_POS(arg) = LISP_STRING_PORT_CHAR_LEN(arg);
    } else {
        return lisp_raise_typed(L, sym_type_error,
                                "read-sexp requires a file stream or input string port");
    }

    if (file != NULL) {
        /* Read entire file */
        fseek(file, 0, SEEK_END);
        long size = ftell(file);
        fseek(file, 0, SEEK_SET);

        if (size < 0) {
            return lisp_raise_typed(L, sym_file_error, "read-sexp: cannot determine file size");
        }

        buffer = GC_malloc(size + 1);
        size_t read_size = fread(buffer, 1, size, file);
        buffer[read_size] = '\0';
    }

    /* Parse all expressions */
    const char *input = buffer;
    LispObject *result = NIL;
    LispObject *last = NIL;

    while (*input) {
        /* Skip whitespace and comments */
        while (*input == ' ' || *input == '\t' || *input == '\n' || *input == '\r' || *input == ';') {
            if (*input == ';') {
                while (*input && *input != '\n') {
                    input++;
                }
            } else {
                input++;
            }
        }

        if (*input == '\0') {
            break;
        }

        /* Parse expression */
        LispObject *expr = lisp_read(L, &input);
        if (expr == NULL) {
            break;
        }

        if (LISP_TYPE(expr) == LISP_ERROR)
            lisp_raise(L, expr);

        LIST_APPEND(result, last, expr);
    }

    /* Return single expression if only one, otherwise return list */
    if (result != NIL && lisp_cdr(result) == NIL) {
        return lisp_car(result);
    }

    return result;
}

/* ---- JSON reader ----
 *
 * A recursive-descent parser for the whole grammar (RFC 8259): objects become
 * hash tables with string keys, arrays become lists, strings decode escapes
 * (including \uXXXX with surrogate pairs), numbers keep integers as integers,
 * true is #t and false/null are nil. Trailing non-whitespace is an error. */
typedef struct
{
    Lisp *L;
    const char *p; /* NUL-terminated input; strings may not contain NUL */
    unsigned depth;
    uint16_t pending_high; /* unpaired \uD800-\uDBFF half awaiting its pair */
} JsonParser;

#define JSON_MAX_DEPTH 256

static void json_skip_ws(JsonParser *j)
{
    while (*j->p == ' ' || *j->p == '\t' || *j->p == '\n' || *j->p == '\r')
        j->p++;
}

static _Noreturn void json_error_at(JsonParser *j, const char *what)
{
    char msg[256];
    snprintf(msg, sizeof(msg), "read-json: %s (near \"%.24s\")", what, j->p);
    lisp_raise_typed(j->L, sym_reader_error, msg);
}

static LispObject *json_parse_value(JsonParser *j);

static LispObject *json_parse_string(JsonParser *j)
{
    if (*j->p != '"')
        json_error_at(j, "expected a string");
    j->p++;

    size_t cap = 64;
    char *out = GC_malloc(cap);
    size_t len = 0;
#define JSON_PUT(bytes, n)                 \
    do {                                   \
        size_t _n = (n);                   \
        if (len + _n + 1 > cap) {          \
            while (len + _n + 1 > cap)     \
                cap *= 2;                  \
            char *_grown = GC_malloc(cap); \
            memcpy(_grown, out, len);      \
            out = _grown;                  \
        }                                  \
        memcpy(out + len, (bytes), _n);    \
        len += _n;                         \
    } while (0)

    for (;;) {
        unsigned char c = (unsigned char)*j->p;
        if (c == '\0')
            json_error_at(j, "unterminated string");
        if (c == '"') {
            j->p++;
            break;
        }
        if (c < 0x20)
            json_error_at(j, "unescaped control character in string");
        if (c != '\\') {
            if (j->pending_high != 0) {
                /* A raw character after an unpaired high surrogate flushes
                 * the replacement before itself, preserving source order. */
                j->pending_high = 0;
                JSON_PUT("\xEF\xBF\xBD", 3);
            }
            JSON_PUT(j->p, 1);
            j->p++;
            continue;
        }
        j->p++; /* backslash */
        if (*j->p == '\0')
            json_error_at(j, "unterminated escape sequence");
        char esc = *j->p++;
        char decoded;
        if (esc != 'u' && j->pending_high != 0) {
            /* An ordinary escape also follows an unpaired high surrogate. */
            j->pending_high = 0;
            JSON_PUT("\xEF\xBF\xBD", 3);
        }
        switch (esc) {
        case '"':
            decoded = '"';
            break;
        case '\\':
            decoded = '\\';
            break;
        case '/':
            decoded = '/';
            break;
        case 'b':
            decoded = '\b';
            break;
        case 'f':
            decoded = '\f';
            break;
        case 'n':
            decoded = '\n';
            break;
        case 'r':
            decoded = '\r';
            break;
        case 't':
            decoded = '\t';
            break;
        case 'u':
        {
            unsigned value = 0;
            for (int k = 0; k < 4; k++) {
                char h = *j->p;
                if (h == '\0')
                    json_error_at(j, "truncated \\u escape");
                j->p++;
                unsigned digit;
                if (h >= '0' && h <= '9')
                    digit = (unsigned)(h - '0');
                else if (h >= 'a' && h <= 'f')
                    digit = (unsigned)(h - 'a') + 10;
                else if (h >= 'A' && h <= 'F')
                    digit = (unsigned)(h - 'A') + 10;
                else
                    json_error_at(j, "invalid \\u escape");
                value = value * 16 + digit;
            }
            if (value == 0) {
                /* Ditty strings are NUL-terminated: escaped NUL becomes
                 * U+FFFD instead of silently truncating the string. */
                if (j->pending_high != 0) {
                    j->pending_high = 0;
                    JSON_PUT("\xEF\xBF\xBD", 3);
                }
                JSON_PUT("\xEF\xBF\xBD", 3);
                continue;
            }
            /* Surrogate halves are joined by the UTF-16 encoder; an unpaired
             * half becomes U+FFFD rather than an invalid string. The pending
             * half lives on the parser, never in static state. */
            char unit_buf[8];
            int written = utf8_encode_utf16_unit((uint16_t)value, &j->pending_high,
                                                 unit_buf);
            if (written > 0)
                JSON_PUT(unit_buf, (size_t)written);
            continue;
        }
        default:
            json_error_at(j, "invalid escape sequence");
        }
        JSON_PUT(&decoded, 1);
    }
    if (j->pending_high != 0) {
        /* A trailing unpaired high surrogate at the closing quote becomes
         * U+FFFD, like the halves flushed inside the string. */
        j->pending_high = 0;
        JSON_PUT("\xEF\xBF\xBD", 3);
    }
    out[len] = '\0';
#undef JSON_PUT
    return lisp_make_string(out);
}

static LispObject *json_parse_number(JsonParser *j)
{
    const char *start = j->p;
    if (*j->p == '-')
        j->p++;
    if (*j->p == '0') {
        j->p++;
    } else if (isdigit((unsigned char)*j->p)) {
        while (isdigit((unsigned char)*j->p))
            j->p++;
    } else {
        json_error_at(j, "invalid number");
    }
    int is_integer = 1;
    if (*j->p == '.') {
        is_integer = 0;
        j->p++;
        if (!isdigit((unsigned char)*j->p))
            json_error_at(j, "fraction needs a digit");
        while (isdigit((unsigned char)*j->p))
            j->p++;
    }
    if (*j->p == 'e' || *j->p == 'E') {
        is_integer = 0;
        j->p++;
        if (*j->p == '+' || *j->p == '-')
            j->p++;
        if (!isdigit((unsigned char)*j->p))
            json_error_at(j, "exponent needs a digit");
        while (isdigit((unsigned char)*j->p))
            j->p++;
    }

    size_t len = (size_t)(j->p - start);
    char *text = GC_malloc(len + 1);
    memcpy(text, start, len);
    text[len] = '\0';
    if (!is_integer)
        return lisp_make_number(strtod(text, NULL));
    errno = 0;
    char *end = NULL;
    long long value = strtoll(text, &end, 10);
    if (errno == ERANGE || end != text + len)
        return lisp_make_number(strtod(text, NULL)); /* out of fixnum range */
    return lisp_make_integer(value);
}

static LispObject *json_parse_array(JsonParser *j)
{
    j->p++; /* '[' */
    LispObject *result = NIL;
    LispObject *tail = NULL;
    json_skip_ws(j);
    if (*j->p == ']') {
        j->p++;
        return NIL;
    }
    for (;;) {
        LispObject *item = json_parse_value(j);
        LIST_APPEND(result, tail, item);
        json_skip_ws(j);
        if (*j->p == ',') {
            j->p++;
            continue;
        }
        if (*j->p == ']') {
            j->p++;
            return result;
        }
        json_error_at(j, "expected ',' or ']'");
    }
}

static LispObject *json_parse_object(JsonParser *j)
{
    j->p++; /* '{' */
    LispObject *table = lisp_make_hash_table();
    json_skip_ws(j);
    if (*j->p == '}') {
        j->p++;
        return table;
    }
    for (;;) {
        json_skip_ws(j);
        if (*j->p != '"')
            json_error_at(j, "object key must be a string");
        LispObject *key = json_parse_string(j);
        json_skip_ws(j);
        if (*j->p != ':')
            json_error_at(j, "expected ':' after key");
        j->p++;
        LispObject *value = json_parse_value(j);
        hash_table_set_entry(table, key, value);
        json_skip_ws(j);
        if (*j->p == ',') {
            j->p++;
            continue;
        }
        if (*j->p == '}') {
            j->p++;
            return table;
        }
        json_error_at(j, "expected ',' or '}'");
    }
}

static LispObject *json_parse_value(JsonParser *j)
{
    if (++j->depth > JSON_MAX_DEPTH)
        json_error_at(j, "nesting too deep");
    json_skip_ws(j);
    char c = *j->p;
    LispObject *value;
    if (c == '{')
        value = json_parse_object(j);
    else if (c == '[')
        value = json_parse_array(j);
    else if (c == '"')
        value = json_parse_string(j);
    else if (c == 't' && strncmp(j->p, "true", 4) == 0) {
        j->p += 4;
        value = LISP_TRUE;
    } else if (c == 'f' && strncmp(j->p, "false", 5) == 0) {
        j->p += 5;
        value = NIL;
    } else if (c == 'n' && strncmp(j->p, "null", 4) == 0) {
        j->p += 4;
        value = NIL;
    } else if (c == '-' || isdigit((unsigned char)c)) {
        value = json_parse_number(j);
    } else {
        json_error_at(j, "unexpected character");
    }
    j->depth--;
    return value;
}

static LispObject *builtin_read_json(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("read-json");

    LispObject *arg = lisp_car(args);
    char *buffer = NULL;

    /* A stream you already hold is core; obtaining one is fs:open. */
    if (LISP_TYPE(arg) == LISP_STRING_PORT) {
        if (LISP_STRING_PORT_IS_OUTPUT(arg)) {
            return lisp_raise_typed(L, sym_type_error,
                                    "read-json requires an input string port");
        }
        size_t pos = LISP_STRING_PORT_BYTE_POS(arg);
        size_t total = LISP_STRING_PORT_BYTE_LEN(arg);
        if (pos > total) {
            pos = total;
        }
        size_t len = total - pos;
        buffer = GC_malloc(len + 1);
        if (len > 0) {
            memcpy(buffer, LISP_STRING_PORT_BUFFER(arg) + pos, len);
        }
        buffer[len] = '\0';
        /* Reading consumes the remaining source, like a stream read. */
        LISP_STRING_PORT_BYTE_POS(arg) = total;
        LISP_STRING_PORT_CHAR_POS(arg) = LISP_STRING_PORT_CHAR_LEN(arg);
    } else if (LISP_TYPE(arg) == LISP_FILE_STREAM) {
        FILE *file = LISP_FILE_FP(arg);
        if (file == NULL) {
            return lisp_raise_typed(L, sym_stream_error, "read-json: file is closed");
        }
        fseek(file, 0, SEEK_END);
        long size = ftell(file);
        fseek(file, 0, SEEK_SET);
        if (size < 0) {
            return lisp_raise_typed(L, sym_file_error, "read-json: cannot determine file size");
        }
        buffer = GC_malloc(size + 1);
        size_t read_size = fread(buffer, 1, size, file);
        buffer[read_size] = '\0';
    } else {
        return lisp_raise_typed(L, sym_type_error,
                                "read-json requires a file stream or input string port");
    }

    JsonParser j = { L, buffer, 0, 0 };
    json_skip_ws(&j);
    if (*j.p == '\0')
        return NIL; /* empty or whitespace-only input */
    LispObject *result = json_parse_value(&j);
    json_skip_ws(&j);
    if (*j.p != '\0')
        json_error_at(&j, "trailing content after the JSON value");
    return result;
}

void register_file_io_builtins(Lisp *L, Environment *env)
{
    REGISTER("close", builtin_close);
    REGISTER("read-line", builtin_read_line);
    REGISTER("write-line", builtin_write_line);
    REGISTER("write-string", builtin_write_string);
    REGISTER("read-bytes", builtin_read_bytes);
    REGISTER("write-bytes", builtin_write_bytes);
    REGISTER("stream-eol", builtin_stream_eol);
    REGISTER("read-sexp", builtin_read_sexp);
    REGISTER("read-from-string", builtin_read_from_string);
    REGISTER("read-json", builtin_read_json);
}
