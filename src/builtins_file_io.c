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

/* Peek up to 4 KB of the file looking for a \r\n pair. If found, set
 * the stream's eol to "\r\n"; otherwise leave it as "\n". Restores
 * the file position so the probe is invisible to subsequent reads. */
static void detect_eol_from_file(LispObject *stream_obj)
{
    FILE *fp = LISP_FILE_FP(stream_obj);
    if (fp == NULL) {
        return;
    }
    long saved_pos = ftell(fp);
    if (saved_pos < 0) {
        return; /* non-seekable stream — keep default */
    }
    char probe[4096];
    size_t n = fread(probe, 1, sizeof(probe), fp);
    /* Restore position regardless of what we found. */
    fseek(fp, saved_pos, SEEK_SET);
    for (size_t i = 0; i + 1 < n; i++) {
        if (probe[i] == '\r' && probe[i + 1] == '\n') {
            LISP_FILE_EOL(stream_obj)
            [0] = '\r';
            LISP_FILE_EOL(stream_obj)
            [1] = '\n';
            LISP_FILE_EOL(stream_obj)
            [2] = '\0';
            return;
        }
    }
}

static LispObject *builtin_open(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    if (args == NIL) {
        return lisp_raise_typed(L, sym_program_error, "open requires at least 1 argument");
    }

    LispObject *filename_obj = lisp_car(args);
    if (LISP_TYPE(filename_obj) != LISP_STRING) {
        return lisp_raise_typed(L, sym_type_error, "open requires a string filename");
    }

    /* Default mode is "r" (read) */
    const char *mode = "r";
    LispObject *rest = lisp_cdr(args);
    if (rest != NIL && rest != NULL) {
        LispObject *mode_obj = lisp_car(rest);
        if (LISP_TYPE(mode_obj) != LISP_STRING) {
            return lisp_raise_typed(L, sym_type_error, "open mode must be a string");
        }
        mode = LISP_STR_VAL(mode_obj);
        rest = lisp_cdr(rest);
    }

    FILE *file = file_open(LISP_STR_VAL(filename_obj), mode);
    if (file == NULL) {
        char error[512];
        snprintf(error, sizeof(error), "open: cannot open file '%s'", LISP_STR_VAL(filename_obj));
        return lisp_raise_typed_data(L, sym_file_error, error, filename_obj);
    }

    LispObject *stream = lisp_make_file_stream(L, file);

    /* Optional third argument: explicit EOL style ("\n" or "\r\n"). */
    if (rest != NIL && rest != NULL) {
        LispObject *eol_obj = lisp_car(rest);
        if (eol_obj != NIL && eol_obj != NULL) {
            if (LISP_TYPE(eol_obj) != LISP_STRING) {
                fclose(file);
                LISP_FILE_FP(stream) = NULL;
                lisp_handle_unregister(L, stream);
                return lisp_raise_typed(L, sym_type_error, "open: eol argument must be a string or nil");
            }
            const char *e = LISP_STR_VAL(eol_obj);
            if (strcmp(e, "\n") == 0) {
                LISP_FILE_EOL(stream)
                [0] = '\n';
                LISP_FILE_EOL(stream)
                [1] = '\0';
            } else if (strcmp(e, "\r\n") == 0) {
                LISP_FILE_EOL(stream)
                [0] = '\r';
                LISP_FILE_EOL(stream)
                [1] = '\n';
                LISP_FILE_EOL(stream)
                [2] = '\0';
            } else {
                fclose(file);
                LISP_FILE_FP(stream) = NULL;
                lisp_handle_unregister(L, stream);
                return lisp_raise_typed(L, sym_type_error, "open: eol must be \"\\n\" or \"\\r\\n\"");
            }
            return stream;
        }
    }

    /* No explicit EOL: for read mode, auto-detect from the file bytes. */
    if (mode[0] == 'r') {
        detect_eol_from_file(stream);
    }

    return stream;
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
    int should_close = 0;

    /* Check if argument is file stream or filename */
    if (LISP_TYPE(arg) == LISP_FILE_STREAM) {
        file = LISP_FILE_FP(arg);
        if (file == NULL) {
            return lisp_raise_typed(L, sym_stream_error, "read-sexp: file is closed");
        }
    } else if (LISP_TYPE(arg) == LISP_STRING) {
        /* Open file */
        file = file_open(LISP_STR_VAL(arg), "r");
        if (file == NULL) {
            char error[512];
            snprintf(error, sizeof(error), "read-sexp: cannot open file '%s'", LISP_STR_VAL(arg));
            return lisp_raise_typed_data(L, sym_file_error, error, arg);
        }
        should_close = 1;
    } else {
        return lisp_raise_typed(L, sym_type_error, "read-sexp requires a filename (string) or file stream");
    }

    /* Read entire file */
    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    fseek(file, 0, SEEK_SET);

    if (size < 0) {
        if (should_close) {
            fclose(file);
        }
        return lisp_raise_typed(L, sym_file_error, "read-sexp: cannot determine file size");
    }

    char *buffer = GC_malloc(size + 1);
    size_t read_size = fread(buffer, 1, size, file);
    buffer[read_size] = '\0';

    if (should_close) {
        fclose(file);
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

/* Read JSON from file - basic JSON parser */
static LispObject *builtin_read_json(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("read-json");

    LispObject *arg = lisp_car(args);
    FILE *file = NULL;
    int should_close = 0;
    char *buffer = NULL;

    /* Check if argument is file stream, input string port or filename */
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
    } else {
        if (LISP_TYPE(arg) == LISP_FILE_STREAM) {
            file = LISP_FILE_FP(arg);
            if (file == NULL) {
                return lisp_raise_typed(L, sym_stream_error, "read-json: file is closed");
            }
        } else if (LISP_TYPE(arg) == LISP_STRING) {
            /* Open file */
            file = file_open(LISP_STR_VAL(arg), "r");
            if (file == NULL) {
                char error[512];
                snprintf(error, sizeof(error), "read-json: cannot open file '%s'", LISP_STR_VAL(arg));
                return lisp_raise_typed_data(L, sym_file_error, error, arg);
            }
            should_close = 1;
        } else {
            return lisp_raise_typed(L, sym_type_error,
                                    "read-json requires a filename (string), file stream or input string port");
        }

        /* Read entire file */
        fseek(file, 0, SEEK_END);
        long size = ftell(file);
        fseek(file, 0, SEEK_SET);

        if (size < 0) {
            if (should_close) {
                fclose(file);
            }
            return lisp_raise_typed(L, sym_file_error, "read-json: cannot determine file size");
        }

        buffer = GC_malloc(size + 1);
        size_t read_size = fread(buffer, 1, size, file);
        buffer[read_size] = '\0';

        if (should_close) {
            fclose(file);
        }
    }

    /* Simple JSON parser - this is a basic implementation */
    /* Skip whitespace */
    const char *p = buffer;
    while (*p && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) {
        p++;
    }

    if (*p == '\0') {
        return NIL;
    }

    /* Parse JSON value */
    LispObject *result = NULL;
    if (*p == '{') {
        /* JSON object -> hash table */
        result = lisp_make_hash_table();
        p++; /* Skip '{' */
        while (*p && *p != '}') {
            /* Skip whitespace */
            while (*p && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) {
                p++;
            }
            if (*p == '}') {
                break;
            }

            /* Parse key (must be string) */
            if (*p != '"') {
                return lisp_raise_typed(L, sym_reader_error, "read-json: object key must be a string");
            }
            p++; /* Skip '"' */
            const char *key_start = p;
            while (*p && *p != '"') {
                if (*p == '\\' && *(p + 1)) {
                    p += 2; /* Skip escape sequence */
                } else {
                    p++;
                }
            }
            if (*p != '"') {
                return lisp_raise_typed(L, sym_reader_error, "read-json: unterminated string");
            }
            size_t key_len = p - key_start;
            char *key = GC_malloc(key_len + 1);
            memcpy(key, key_start, key_len);
            key[key_len] = '\0';
            p++; /* Skip '"' */

            /* Skip whitespace */
            while (*p && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) {
                p++;
            }
            if (*p != ':') {
                return lisp_raise_typed(L, sym_reader_error, "read-json: expected ':' after key");
            }
            p++; /* Skip ':' */

            /* Skip whitespace */
            while (*p && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) {
                p++;
            }

            /* Parse value (recursive) */
            LispObject *json_value = NULL;
            if (*p == '"') {
                /* String */
                p++;
                const char *val_start = p;
                while (*p && *p != '"') {
                    if (*p == '\\' && *(p + 1)) {
                        p += 2;
                    } else {
                        p++;
                    }
                }
                if (*p != '"') {
                    return lisp_raise_typed(L, sym_reader_error, "read-json: unterminated string");
                }
                size_t val_len = p - val_start;
                char *val_str = GC_malloc(val_len + 1);
                memcpy(val_str, val_start, val_len);
                val_str[val_len] = '\0';
                json_value = lisp_make_string(val_str);
                p++; /* Skip '"' */
            } else if (*p == '{') {
                /* Nested object - simplified: return error for now */
                return lisp_raise_error(L, "read-json: nested objects not yet supported");
            } else if (*p == '[') {
                /* Array - simplified: return error for now */
                return lisp_raise_error(L, "read-json: arrays not yet supported");
            } else if (strncmp(p, "true", 4) == 0) {
                json_value = lisp_make_boolean(1);
                p += 4;
            } else if (strncmp(p, "false", 5) == 0) {
                json_value = NIL;
                p += 5;
            } else if (strncmp(p, "null", 4) == 0) {
                json_value = NIL;
                p += 4;
            } else if (isdigit(*p) || *p == '-') {
                /* Number - simplified parsing */
                const char *num_start = p;
                while (*p && (isdigit(*p) || *p == '.' || *p == '-' || *p == '+' || *p == 'e' || *p == 'E')) {
                    p++;
                }
                size_t num_len = p - num_start;
                char *num_str = GC_malloc(num_len + 1);
                memcpy(num_str, num_start, num_len);
                num_str[num_len] = '\0';
                if (strchr(num_str, '.') != NULL) {
                    json_value = lisp_make_number(atof(num_str));
                } else {
                    json_value = lisp_make_integer(atoll(num_str));
                }
            } else {
                return lisp_raise_typed(L, sym_reader_error, "read-json: unexpected character");
            }

            /* Store in hash table */
            hash_table_set_entry(result, lisp_make_string(key), json_value);

            /* Skip whitespace */
            while (*p && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) {
                p++;
            }
            if (*p == ',') {
                p++; /* Skip ',' */
            } else if (*p != '}') {
                return lisp_raise_typed(L, sym_reader_error, "read-json: expected ',' or '}'");
            }
        }
        if (*p == '}') {
            p++;
        }
    } else if (*p == '"') {
        /* JSON string */
        p++;
        const char *str_start = p;
        while (*p && *p != '"') {
            if (*p == '\\' && *(p + 1)) {
                p += 2;
            } else {
                p++;
            }
        }
        if (*p != '"') {
            return lisp_raise_typed(L, sym_reader_error, "read-json: unterminated string");
        }
        size_t str_len = p - str_start;
        char *str = GC_malloc(str_len + 1);
        memcpy(str, str_start, str_len);
        str[str_len] = '\0';
        result = lisp_make_string(str);
        p++;
    } else if (strncmp(p, "true", 4) == 0) {
        result = lisp_make_boolean(1);
    } else if (strncmp(p, "false", 5) == 0) {
        result = NIL;
    } else if (strncmp(p, "null", 4) == 0) {
        result = NIL;
    } else if (isdigit(*p) || *p == '-') {
        /* Number */
        const char *num_start = p;
        while (*p && (isdigit(*p) || *p == '.' || *p == '-' || *p == '+' || *p == 'e' || *p == 'E')) {
            p++;
        }
        size_t num_len = p - num_start;
        char *num_str = GC_malloc(num_len + 1);
        memcpy(num_str, num_start, num_len);
        num_str[num_len] = '\0';
        if (strchr(num_str, '.') != NULL) {
            result = lisp_make_number(atof(num_str));
        } else {
            result = lisp_make_integer(atoll(num_str));
        }
    } else {
        return lisp_raise_typed(L, sym_reader_error, "read-json: unsupported JSON value type");
    }

    return result;
}

/* Delete a file (not a directory — use delete-directory for directories). */
static LispObject *builtin_delete_file(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("delete-file");

    LispObject *filename_obj = lisp_car(args);
    if (LISP_TYPE(filename_obj) != LISP_STRING) {
        return lisp_raise_typed(L, sym_type_error, "delete-file requires a string filename");
    }

    if (file_is_directory(LISP_STR_VAL(filename_obj))) {
        char errbuf[512];
        snprintf(errbuf, sizeof(errbuf),
                 "delete-file: '%s' is a directory; use delete-directory instead",
                 LISP_STR_VAL(filename_obj));
        return lisp_raise_typed_data(L, sym_file_error, errbuf, filename_obj);
    }

    /* Attempt to delete the file */
    if (file_remove(LISP_STR_VAL(filename_obj)) == 0) {
        /* Success */
        return NIL;
    } else {
        /* Failure - return error with errno message */
        char error[512];
        snprintf(error, sizeof(error), "delete-file: failed to delete '%s': %s", LISP_STR_VAL(filename_obj),
                 strerror(errno));
        return lisp_raise_typed_data(L, sym_file_error, error, filename_obj);
    }
}

/* Load and evaluate a Lisp file */
static LispObject *builtin_load(Lisp *L, LispObject *args, Environment *env)
{
    CHECK_ARGS_1("load");

    LispObject *filename_obj = lisp_car(args);
    if (LISP_TYPE(filename_obj) != LISP_STRING) {
        return lisp_raise_typed(L, sym_type_error, "load requires a string filename");
    }

    /* Save current *package* and restore it on the normal path and on any
     * signal that unwinds out of the loaded file. */
    LispObject *volatile saved_pkg = env_lookup(env, LISP_SYM_VAL(sym_star_package_star));

    LispObject *result;
    LISP_UNWIND_PROTECT(L, result, lisp_load_file(L, LISP_STR_VAL(filename_obj), env), {
        if (saved_pkg)
            env_set(env, LISP_SYM_VAL(sym_star_package_star), saved_pkg);
    });

    /* Return the last evaluated expression, or nil if the file was empty */
    return result ? result : NIL;
}

static LispObject *builtin_read_file_raw(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("read-file-raw");

    LispObject *filename_obj = lisp_car(args);
    if (LISP_TYPE(filename_obj) != LISP_STRING) {
        return lisp_raise_typed(L, sym_type_error, "read-file-raw requires a string filename");
    }

    FILE *file = file_open(LISP_STR_VAL(filename_obj), "rb");
    if (file == NULL) {
        char error[512];
        snprintf(error, sizeof(error), "read-file-raw: cannot open file '%s'",
                 LISP_STR_VAL(filename_obj));
        return lisp_raise_typed_data(L, sym_file_error, error, filename_obj);
    }

    /* Determine file size */
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return lisp_raise_typed(L, sym_file_error, "read-file-raw: fseek failed");
    }
    long size = ftell(file);
    if (size < 0) {
        fclose(file);
        return lisp_raise_typed(L, sym_file_error, "read-file-raw: ftell failed");
    }
    rewind(file);

    /* Read all bytes verbatim */
    char *buffer = GC_malloc((size_t)size + 1);
    if (buffer == NULL) {
        fclose(file);
        return lisp_raise_error(L, "read-file-raw: allocation failed");
    }
    size_t read = fread(buffer, 1, (size_t)size, file);
    fclose(file);
    if (read != (size_t)size) {
        return lisp_raise_typed(L, sym_file_error, "read-file-raw: short read");
    }
    buffer[size] = '\0';

    return lisp_make_string(buffer);
}

void register_file_io_builtins(Lisp *L, Environment *env)
{
    REGISTER("open", builtin_open);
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
    REGISTER("read-file-raw", builtin_read_file_raw);
    REGISTER("delete-file", builtin_delete_file);
    REGISTER("load", builtin_load);
}
