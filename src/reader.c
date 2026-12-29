#include "../include/lisp.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

/* The reader is a parser: it returns parse results, including failures, as
 * values. Nothing here signals. These two helpers keep it that way — the
 * pure constructor builds an error object that a caller (lisp_load_file,
 * read-sexp, lisp_try_eval_string) may choose to raise. */
static LispObject *reader_error(const char *message)
{
    return lisp_make_typed_error(sym_reader_error, message, NIL);
}

static LispObject *reader_unclosed(const char *message)
{
    return lisp_make_typed_error(sym_unclosed_input, message, NIL);
}

static void skip_whitespace(const char **input);
static LispObject *read_atom(Lisp *L, const char **input);
static LispObject *read_string(const char **input);
static LispObject *read_list(Lisp *L, const char **input);
static LispObject *read_quote(Lisp *L, const char **input);
static LispObject *read_backquote(Lisp *L, const char **input);
static LispObject *read_unquote(Lisp *L, const char **input);
static LispObject *read_unquote_splicing(Lisp *L, const char **input);
static LispObject *read_vector(Lisp *L, const char **input);
static LispObject *read_bytevector(Lisp *L, const char **input);
static LispObject *read_character(const char **input);

static void skip_whitespace(const char **input)
{
    while (**input && (isspace(**input) || **input == ';')) {
        if (**input == ';') {
            /* Skip comment until end of line */
            while (**input && **input != '\n') {
                (*input)++;
            }
        }
        if (**input)
            (*input)++;
    }
}

static int hex_digit_value(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F')
        return 10 + (c - 'A');
    return -1;
}

/* Fixed-width hex escape scan: exactly `digits` hex digits. End-of-input
 * mid-escape means the form is incomplete (the REPL continues the line);
 * a non-hex digit where one is required means the form is malformed. */
typedef enum
{
    HEX_OK,
    HEX_BAD,
    HEX_EOF
} HexScanResult;

static HexScanResult read_hex_escape(const char **input, int digits, unsigned int *out)
{
    unsigned int value = 0;
    for (int i = 0; i < digits; i++) {
        if (**input == '\0')
            return HEX_EOF;
        int digit = hex_digit_value(**input);
        if (digit < 0)
            return HEX_BAD;
        value = value * 16 + (unsigned int)digit;
        (*input)++;
    }
    *out = value;
    return HEX_OK;
}

/* String escapes are strict: an unknown escape is a reader error, never
 * silent text. All numeric escapes (\NNN octal, \xHH, \uXXXX, \UXXXXXXXX)
 * denote Unicode codepoints and are encoded as UTF-8, so a string built
 * by the reader is always valid UTF-8. Hex escapes are fixed-width —
 * unlike the greedy #\x character literals — because inside a string
 * there is no delimiter: "\x41bc" must read as "Abc", not U+41BC. */
static LispObject *read_string(const char **input)
{
    (*input)++; /* Skip opening quote */

    size_t capacity = 64;
    size_t length = 0;
    char *buffer = GC_malloc_atomic(capacity);

    while (**input && **input != '"') {
        /* Headroom for the largest single expansion: 4 UTF-8 bytes plus
         * the NUL that utf8_put_codepoint writes after them. */
        if (length + 5 >= capacity) {
            capacity *= 2;
            char *new_buffer = GC_malloc_atomic(capacity);
            memcpy(new_buffer, buffer, length);
            buffer = new_buffer;
        }

        if (**input != '\\') {
            buffer[length++] = **input;
            (*input)++;
            continue;
        }

        (*input)++; /* Skip backslash */
        if (**input == '\0')
            return reader_unclosed("Unclosed string: trailing backslash");

        unsigned int codepoint = 0;
        switch (**input) {
        case 'a':
            codepoint = '\a';
            (*input)++;
            break;
        case 'b':
            codepoint = '\b';
            (*input)++;
            break;
        case 't':
            codepoint = '\t';
            (*input)++;
            break;
        case 'n':
            codepoint = '\n';
            (*input)++;
            break;
        case 'v':
            codepoint = '\v';
            (*input)++;
            break;
        case 'f':
            codepoint = '\f';
            (*input)++;
            break;
        case 'r':
            codepoint = '\r';
            (*input)++;
            break;
        case 'e':
            codepoint = 0x1b;
            (*input)++;
            break;
        case '\\':
            codepoint = '\\';
            (*input)++;
            break;
        case '"':
            codepoint = '"';
            (*input)++;
            break;
        case '0':
        case '1':
        case '2':
        case '3':
        case '4':
        case '5':
        case '6':
        case '7':
        {
            /* Octal escape sequence: \0, \00, \000 (1-3 digits, max \377) */
            int digit_count = 0;
            while (**input >= '0' && **input <= '7' && digit_count < 3) {
                codepoint = codepoint * 8 + (unsigned int)(**input - '0');
                (*input)++;
                digit_count++;
            }
            break;
        }
        case 'x':
        case 'u':
        case 'U':
        {
            char esc = **input;
            int digits = (esc == 'x') ? 2 : (esc == 'u') ? 4
                                                         : 8;
            (*input)++;
            HexScanResult scan = read_hex_escape(input, digits, &codepoint);
            if (scan == HEX_EOF)
                return reader_unclosed("Unclosed string: incomplete hex escape");
            if (scan == HEX_BAD) {
                char errbuf[96];
                snprintf(errbuf, sizeof(errbuf), "Invalid \\%c escape: expected %d hex digits", esc, digits);
                return reader_error(errbuf);
            }
            break;
        }
        default:
        {
            unsigned char c = (unsigned char)**input;
            char errbuf[96];
            if (c >= 0x20 && c < 0x7f)
                snprintf(errbuf, sizeof(errbuf), "Unknown string escape: \\%c", c);
            else
                snprintf(errbuf, sizeof(errbuf), "Unknown string escape: backslash followed by byte 0x%02X", c);
            return reader_error(errbuf);
        }
        }

        /* Surrogates and out-of-range codepoints would encode to invalid
         * UTF-8; utf8_put_codepoint does not reject surrogates itself. */
        if ((codepoint >= 0xD800 && codepoint <= 0xDFFF) || codepoint > 0x10FFFF) {
            char errbuf[96];
            snprintf(errbuf, sizeof(errbuf), "Invalid codepoint U+%04X in string escape", codepoint);
            return reader_error(errbuf);
        }
        length += (size_t)utf8_put_codepoint(codepoint, buffer + length);
    }

    if (**input == '"') {
        (*input)++;
    } else {
        /* Unclosed string - hit end of input without closing quote */
        return reader_unclosed("Unclosed string");
    }

    buffer[length] = '\0';
    LispObject *obj = lisp_make_string(buffer);
    return obj;
}

static LispObject *read_atom(Lisp *L, const char **input)
{
    const char *start = *input;

    /* Check for number */
    int is_number = 1;
    int has_dot = 0;
    const char *p = start;

    if (*p == '-' || *p == '+')
        p++;

    if (!isdigit(*p)) {
        is_number = 0;
    }

    while (*p && !isspace(*p) && *p != ')' && *p != '(' && *p != ';') {
        if (*p == '.') {
            if (has_dot) {
                is_number = 0;
                break;
            }
            has_dot = 1;
        } else if (!isdigit(*p)) {
            is_number = 0;
            break;
        }
        p++;
    }

    /* Read token */
    size_t length = 0;
    while (**input && !isspace(**input) && **input != ')' && **input != '(' && **input != ';') {
        length++;
        (*input)++;
    }

    char *token = GC_malloc(length + 1);
    strncpy(token, start, length);
    token[length] = '\0';

    LispObject *obj;
    if (is_number && length > 0) {
        /* Try to parse as integer first */
        if (!has_dot && strchr(token, '.') == NULL) {
            long long val = atoll(token);
            obj = lisp_make_integer(val);
        } else {
            obj = lisp_make_number(atof(token));
        }
    } else if (strcmp(token, "nil") == 0 || strcmp(token, "#f") == 0) {
        obj = NIL;
    } else if (strcmp(token, "#t") == 0) {
        obj = LISP_TRUE;
    } else if (token[0] == ':' && length > 1) {
        /* Keyword: starts with : and has at least one character after */
        obj = lisp_make_keyword(L, token);
    } else {
        /* Check for package-qualified symbol: pkg:name or pkg::name.
         * The reader is side-effect free wrt the environment: it merely
         * records the namespace/privacy on the Symbol so the evaluator can
         * resolve it later. This lets forward references work (the package
         * need not exist at read time, only at eval time). */
        char *colon = strchr(token, ':');
        if (colon && colon != token && colon[1] != '\0') {
            size_t pkg_len = colon - token;
            char *pkg_name = GC_malloc(pkg_len + 1);
            memcpy(pkg_name, token, pkg_len);
            pkg_name[pkg_len] = '\0';
            int is_private = 0;
            char *sym_name = colon + 1;
            if (*sym_name == ':') {
                is_private = 1;
                sym_name++;
            }
            if (*sym_name != '\0')
                obj = lisp_intern_qualified_ex(L, pkg_name, sym_name, is_private);
            else
                obj = lisp_make_symbol(L, token);
        } else {
            obj = lisp_make_symbol(L, token);
        }
    }

    return obj;
}

static LispObject *read_list(Lisp *L, const char **input)
{
    (*input)++; /* Skip opening paren */
    skip_whitespace(input);

    if (**input == ')') {
        (*input)++;
        return NIL;
    }

    LispObject *head = NULL;
    LispObject *tail = NULL;

    while (**input && **input != ')') {
        /* Check for dot notation */
        if (**input == '.' && isspace(*(*input + 1))) {
            (*input)++; /* Skip dot */
            skip_whitespace(input);

            /* Read the cdr */
            LispObject *cdr_elem = lisp_read(L, input);
            if (cdr_elem == NULL) {
                return reader_error("Syntax error after dot in list");
            }

            /* Set the cdr of the last cons cell */
            if (tail != NULL) {
                LISP_CDR(tail) = cdr_elem;
            } else {
                return reader_error("Dot cannot appear at start of list");
            }

            skip_whitespace(input);

            /* Should be closing paren now */
            if (**input != ')') {
                return reader_error("Expected ) after dotted pair");
            }
            break;
        }

        LispObject *elem = lisp_read(L, input);
        if (elem == NULL) {
            return reader_error("Syntax error in list");
        }
        if (LISP_TYPE(elem) == LISP_ERROR) {
            return elem;
        }

        LispObject *new_cons = lisp_make_cons(elem, NIL);

        if (head == NULL) {
            head = new_cons;
            tail = new_cons;
        } else {
            LISP_CDR(tail) = new_cons;
            tail = new_cons;
        }

        skip_whitespace(input);
    }

    if (**input == ')') {
        (*input)++;
    } else {
        return reader_unclosed("Unclosed list");
    }

    return head;
}

static LispObject *read_vector(Lisp *L, const char **input)
{
    (*input)++; /* Skip # */
    (*input)++; /* Skip ( */
    skip_whitespace(input);

    LispObject *vec = lisp_make_vector(8); /* Start with capacity 8 */

    if (**input == ')') {
        (*input)++;
        return vec;
    }

    while (**input && **input != ')') {
        LispObject *elem = lisp_read(L, input);
        if (elem == NULL) {
            return reader_error("Syntax error in vector");
        }
        if (LISP_TYPE(elem) == LISP_ERROR) {
            return elem;
        }

        /* Add element to vector */
        if (LISP_VECTOR_SIZE(vec) >= LISP_VECTOR_CAPACITY(vec)) {
            /* Expand capacity */
            size_t new_capacity = LISP_VECTOR_CAPACITY(vec) * 2;
            LispObject **new_items = GC_malloc(sizeof(LispObject *) * new_capacity);
            for (size_t i = 0; i < LISP_VECTOR_SIZE(vec); i++) {
                new_items[i] = LISP_VECTOR_ITEMS(vec)[i];
            }
            for (size_t i = LISP_VECTOR_SIZE(vec); i < new_capacity; i++) {
                new_items[i] = NIL;
            }
            LISP_VECTOR_ITEMS(vec) = new_items;
            LISP_VECTOR_CAPACITY(vec) = new_capacity;
        }

        LISP_VECTOR_ITEMS(vec)
        [LISP_VECTOR_SIZE(vec)++] = elem;

        skip_whitespace(input);
    }

    if (**input == ')') {
        (*input)++;
    } else {
        return reader_unclosed("Unclosed vector");
    }

    return vec;
}

static LispObject *read_bytevector(Lisp *L, const char **input)
{
    /* Caller matched "#u8(" */
    (*input) += 4;
    skip_whitespace(input);

    size_t capacity = 16;
    size_t count = 0;
    unsigned char *bytes = GC_malloc_atomic(capacity);

    while (**input && **input != ')') {
        LispObject *elem = lisp_read(L, input);
        if (elem == NULL)
            return reader_unclosed("Unclosed bytevector");
        if (LISP_TYPE(elem) == LISP_ERROR)
            return elem;
        if (LISP_TYPE(elem) != LISP_INTEGER)
            return reader_error("Bytevector element must be an integer");
        long long value = LISP_INT_VAL(elem);
        if (value < 0 || value > 255)
            return reader_error("Bytevector element must be between 0 and 255");

        if (count >= capacity) {
            size_t new_capacity = capacity * 2;
            unsigned char *grown = GC_malloc_atomic(new_capacity);
            memcpy(grown, bytes, count);
            bytes = grown;
            capacity = new_capacity;
        }
        bytes[count++] = (unsigned char)value;
        skip_whitespace(input);
    }

    if (**input != ')')
        return reader_unclosed("Unclosed bytevector");
    (*input)++;

    LispObject *bv = lisp_make_bytevector(count);
    if (count > 0)
        memcpy(LISP_BYTEVECTOR_DATA(bv), bytes, count);
    return bv;
}

static LispObject *read_character(const char **input)
{
    (*input) += 2; /* Skip #\ */

    if (**input == '\0') {
        return reader_error("Unexpected end of input after #\\");
    }

    /* Check for hex notation #\x followed by hex digits */
    if (**input == 'x' && hex_digit_value(*(*input + 1)) >= 0) {
        (*input)++; /* Skip 'x' */
        unsigned int codepoint = 0;
        while (hex_digit_value(**input) >= 0) {
            codepoint = codepoint * 16 + hex_digit_value(**input);
            (*input)++;
        }
        return lisp_make_char(codepoint);
    }

    /* Check for unicode notation #\u followed by hex digits */
    if (**input == 'u' && hex_digit_value(*(*input + 1)) >= 0) {
        (*input)++; /* Skip 'u' */
        unsigned int codepoint = 0;
        while (hex_digit_value(**input) >= 0) {
            codepoint = codepoint * 16 + hex_digit_value(**input);
            (*input)++;
        }
        return lisp_make_char(codepoint);
    }

    /* Check for non-alphanumeric single character (e.g., #\\, #\!, #\@)
     * Named characters like "space" always start with a letter,
     * so non-letter characters must be single-char literals */
    if (!isalpha(**input)) {
        /* Could be UTF-8, so get the codepoint properly */
        unsigned int codepoint = utf8_get_codepoint(*input);
        /* Advance past the character (handles multi-byte UTF-8) */
        size_t bytes = utf8_char_bytes(*input);
        (*input) += bytes;
        return lisp_make_char(codepoint);
    }

    /* Read character name (could be single char or named char like "space") */
    const char *start = *input;
    size_t length = 0;

    /* Character names end at whitespace, parens, or semicolons */
    while (**input && !isspace(**input) && **input != ')' && **input != '(' && **input != ';') {
        length++;
        (*input)++;
    }

    if (length == 0) {
        return reader_error("Empty character literal");
    }

    /* Single character */
    if (length == 1) {
        unsigned int codepoint = utf8_get_codepoint(start);
        return lisp_make_char(codepoint);
    }

    /* Named characters */
    char *name = GC_malloc(length + 1);
    strncpy(name, start, length);
    name[length] = '\0';

    /* Check named characters (case-insensitive) */
    if (strcasecmp(name, "space") == 0)
        return lisp_make_char(' ');
    if (strcasecmp(name, "newline") == 0)
        return lisp_make_char('\n');
    if (strcasecmp(name, "tab") == 0)
        return lisp_make_char('\t');
    if (strcasecmp(name, "return") == 0)
        return lisp_make_char('\r');
    if (strcasecmp(name, "escape") == 0)
        return lisp_make_char(0x1b);
    if (strcasecmp(name, "null") == 0)
        return lisp_make_char(0);
    if (strcasecmp(name, "backspace") == 0)
        return lisp_make_char('\b');
    if (strcasecmp(name, "delete") == 0)
        return lisp_make_char(0x7f);
    if (strcasecmp(name, "alarm") == 0)
        return lisp_make_char('\a');

    /* Unknown character name - return error */
    char errbuf[128];
    snprintf(errbuf, sizeof(errbuf), "Unknown character name: %s", name);
    return reader_error(errbuf);
}

static LispObject *read_number_with_base(const char **input, int base)
{
    /* Skip optional sign before digits (if any) */
    int negative = 0;
    if (**input == '-') {
        negative = 1;
        (*input)++;
    } else if (**input == '+') {
        (*input)++;
    }

    if (**input == '\0' || !isxdigit((unsigned char)**input)) {
        return reader_error("Expected digits after radix prefix");
    }

    long long value = 0;
    while (**input != '\0' && **input != ')' && **input != ' ' &&
           **input != '\t' && **input != '\n' && **input != '\r') {
        int digit = -1;
        char c = **input;
        if (c >= '0' && c <= '9')
            digit = c - '0';
        else if (c >= 'a' && c <= 'z')
            digit = c - 'a' + 10;
        else if (c >= 'A' && c <= 'Z')
            digit = c - 'A' + 10;
        else
            break;

        if (digit >= base) {
            char errbuf[64];
            snprintf(errbuf, sizeof(errbuf), "Invalid digit '%c' for base %d", c, base);
            return reader_error(errbuf);
        }

        value = value * base + digit;
        (*input)++;
    }

    if (negative)
        value = -value;

    return lisp_make_integer(value);
}

static LispObject *read_quote(Lisp *L, const char **input)
{
    (*input)++; /* Skip quote character */
    LispObject *quoted = lisp_read(L, input);
    if (quoted == NULL) {
        return reader_error("Nothing to quote");
    }
    if (LISP_TYPE(quoted) == LISP_ERROR) {
        return quoted; /* propagate parse errors (e.g. unclosed-input) */
    }

    /* Build (quote <quoted>) */
    LispObject *quoted_list = lisp_make_cons(quoted, NIL);
    return lisp_make_cons(sym_quote, quoted_list);
}

static LispObject *read_backquote(Lisp *L, const char **input)
{
    (*input)++; /* Skip backquote character */
    LispObject *expr = lisp_read(L, input);
    if (expr == NULL) {
        return reader_error("Nothing to backquote");
    }
    if (LISP_TYPE(expr) == LISP_ERROR) {
        return expr;
    }

    /* Build (quasiquote <expr>) */
    LispObject *expr_list = lisp_make_cons(expr, NIL);
    return lisp_make_cons(sym_quasiquote, expr_list);
}

static LispObject *read_unquote(Lisp *L, const char **input)
{
    (*input)++; /* Skip comma character */
    LispObject *expr = lisp_read(L, input);
    if (expr == NULL) {
        return reader_error("Nothing to unquote");
    }
    if (LISP_TYPE(expr) == LISP_ERROR) {
        return expr;
    }

    /* Build (unquote <expr>) */
    LispObject *expr_list = lisp_make_cons(expr, NIL);
    return lisp_make_cons(sym_unquote, expr_list);
}

static LispObject *read_unquote_splicing(Lisp *L, const char **input)
{
    (*input) += 2; /* Skip ,@ characters */
    LispObject *expr = lisp_read(L, input);
    if (expr == NULL) {
        return reader_error("Nothing to unquote-splice");
    }
    if (LISP_TYPE(expr) == LISP_ERROR) {
        return expr;
    }

    /* Build (unquote-splicing <expr>) */
    LispObject *expr_list = lisp_make_cons(expr, NIL);
    return lisp_make_cons(sym_unquote_splicing, expr_list);
}

LispObject *lisp_read(Lisp *L, const char **input)
{
    skip_whitespace(input);

    if (**input == '\0') {
        return NULL;
    }

    if (**input == '(') {
        return read_list(L, input);
    }

    if (**input == ')') {
        return reader_error("Unexpected ')'");
    }

    if (**input == '\'') {
        return read_quote(L, input);
    }

    if (**input == '`') {
        return read_backquote(L, input);
    }

    if (**input == ',') {
        /* Check for ,@ (unquote-splicing) */
        if (*(*input + 1) == '@') {
            return read_unquote_splicing(L, input);
        }
        return read_unquote(L, input);
    }

    if (**input == '"') {
        return read_string(input);
    }

    /* Handle #t, #f, #(...), #\char, and radix literals (#x, #o, #b, #d) */
    if (**input == '#') {
        const char *p = *input + 1;
        if (*p == 't') {
            (*input) += 2;
            return lisp_make_boolean(1);
        } else if (*p == 'f') {
            (*input) += 2;
            return NIL;
        } else if (*p == '(') {
            return read_vector(L, input);
        } else if ((p[0] == 'u' || p[0] == 'U') && p[1] == '8' && p[2] == '(') {
            return read_bytevector(L, input);
        } else if (*p == '\\') {
            return read_character(input);
        } else if (*p == 'x' || *p == 'X') {
            *input = p + 1;
            return read_number_with_base(input, 16);
        } else if (*p == 'o' || *p == 'O') {
            *input = p + 1;
            return read_number_with_base(input, 8);
        } else if (*p == 'b' || *p == 'B') {
            *input = p + 1;
            return read_number_with_base(input, 2);
        } else if (*p == 'd' || *p == 'D') {
            *input = p + 1;
            return read_number_with_base(input, 10);
        }
        /* Unknown # syntax - advance past # and next char to prevent silent exit */
        (*input) += (*p ? 2 : 1);
        return reader_error("Unknown # syntax");
    }

    return read_atom(L, input);
}
