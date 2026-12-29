#include "builtins_internal.h"

/* Helper for wildcard matching */
static int match_char_class(const char **pattern, char c)
{
    const char *p = *pattern + 1; /* Skip '[' */
    int negate = 0;
    int match = 0;

    if (*p == '!') {
        negate = 1;
        p++;
    }

    while (*p && *p != ']') {
        if (*(p + 1) == '-' && *(p + 2) != ']' && *(p + 2) != '\0') {
            /* Range */
            if (c >= *p && c <= *(p + 2)) {
                match = 1;
            }
            p += 3;
        } else {
            /* Single character */
            if (c == *p) {
                match = 1;
            }
            p++;
        }
    }

    if (*p == ']') {
        *pattern = p + 1;
    }

    return negate ? !match : match;
}

static int wildcard_match(const char *pattern, const char *str)
{
    while (*pattern && *str) {
        if (*pattern == '*') {
            pattern++;
            if (*pattern == '\0')
                return 1;
            while (*str) {
                if (wildcard_match(pattern, str))
                    return 1;
                str++;
            }
            return 0;
        } else if (*pattern == '?') {
            pattern++;
            str++;
        } else if (*pattern == '[') {
            if (match_char_class(&pattern, *str)) {
                str++;
            } else {
                return 0;
            }
        } else if (*pattern == *str) {
            pattern++;
            str++;
        } else {
            return 0;
        }
    }

    while (*pattern == '*')
        pattern++;
    return (*pattern == '\0' && *str == '\0');
}

static LispObject *builtin_concat(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    size_t total_len = 0;

    /* Calculate total length */
    LispObject *curr = args;
    while (curr != NIL && curr != NULL) {
        LispObject *arg = lisp_car(curr);
        if (LISP_TYPE(arg) != LISP_STRING) {
            return lisp_raise_typed(L, sym_type_error, "concat requires strings");
        }
        total_len += strlen(LISP_STR_VAL(arg));
        curr = lisp_cdr(curr);
    }

    /* Concatenate */
    char *result = GC_malloc(total_len + 1);
    result[0] = '\0';

    curr = args;
    while (curr != NIL && curr != NULL) {
        LispObject *arg = lisp_car(curr);
        strcat(result, LISP_STR_VAL(arg));
        curr = lisp_cdr(curr);
    }

    LispObject *obj = lisp_make_string(result);
    return obj;
}

static LispObject *builtin_number_to_string(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    if (args == NULL || args == NIL) {
        return lisp_raise_typed(L, sym_program_error, "number->string: expected at least 1 argument");
    }

    /* Parse arguments: number (required), radix (optional) */
    LispObject *num = lisp_car(args);
    LispObject *radix_obj = (lisp_cdr(args) != NIL) ? lisp_car(lisp_cdr(args)) : NIL;

    if (num == NULL || num == NIL) {
        return lisp_raise_typed(L, sym_type_error, "number->string: first argument cannot be nil");
    }

    /* Validate number argument */
    if (LISP_TYPE(num) != LISP_INTEGER && LISP_TYPE(num) != LISP_NUMBER) {
        return lisp_raise_typed(L, sym_type_error, "number->string: first argument must be a number");
    }

    int radix = 10; /* default base */

    /* Parse optional radix */
    if (radix_obj != NIL) {
        if (LISP_TYPE(radix_obj) != LISP_INTEGER) {
            return lisp_raise_typed(L, sym_type_error, "number->string: radix must be an integer");
        }
        radix = (int)LISP_INT_VAL(radix_obj);
        if (radix < 2 || radix > 36) {
            return lisp_raise_typed(L, sym_type_error, "number->string: radix must be between 2 and 36");
        }
    }

    /* Float formatting (only base 10) */
    if (LISP_TYPE(num) == LISP_NUMBER) {
        if (radix != 10) {
            return lisp_raise_typed(L, sym_type_error, "number->string: floats only supported in base 10");
        }
        char buffer[64];
        double val = LISP_NUM_VAL(num);
        /* Format with enough precision, then trim trailing zeros but keep ".0" */
        snprintf(buffer, sizeof(buffer), "%.15f", val);
        /* Find decimal point and trim trailing zeros */
        char *dot = strchr(buffer, '.');
        if (dot) {
            char *end = buffer + strlen(buffer) - 1;
            while (end > dot + 1 && *end == '0') {
                *end-- = '\0';
            }
        }
        return lisp_make_string(buffer);
    }

    /* Integer formatting with arbitrary radix */
    long long value = LISP_INT_VAL(num);

    /* Special case: zero */
    if (value == 0) {
        return lisp_make_string("0");
    }

    char buffer[128];
    int pos = 0;
    int negative = (value < 0);

    /* Use unsigned for conversion to handle INT64_MIN correctly
     * (negating INT64_MIN overflows, but unsigned conversion works) */
    unsigned long long uvalue;
    if (negative) {
        /* Cast to unsigned first to avoid undefined behavior with -INT64_MIN */
        uvalue = (unsigned long long)(-(value + 1)) + 1;
    } else {
        uvalue = (unsigned long long)value;
    }

    /* Convert to given radix */
    const char *digits = "0123456789abcdefghijklmnopqrstuvwxyz";
    char temp[128];
    int temp_pos = 0;

    while (uvalue > 0) {
        temp[temp_pos++] = digits[uvalue % radix];
        uvalue /= radix;
    }

    /* Add sign */
    if (negative) {
        buffer[pos++] = '-';
    }

    /* Reverse digits */
    while (temp_pos > 0) {
        buffer[pos++] = temp[--temp_pos];
    }

    buffer[pos] = '\0';
    return lisp_make_string(buffer);
}

static LispObject *builtin_string_to_number(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;

    if (args == NULL || args == NIL) {
        return lisp_raise_typed(L, sym_program_error, "string->number: expected at least 1 argument");
    }

    /* Parse arguments: string (required), radix (optional) */
    LispObject *str_obj = lisp_car(args);
    LispObject *radix_obj = (lisp_cdr(args) != NIL) ? lisp_car(lisp_cdr(args)) : NIL;

    /* Validate string argument */
    if (str_obj == NULL || str_obj == NIL) {
        return lisp_raise_typed(L, sym_type_error, "string->number: first argument cannot be nil");
    }
    if (LISP_TYPE(str_obj) != LISP_STRING) {
        return lisp_raise_typed(L, sym_type_error, "string->number: first argument must be a string");
    }

    const char *str = LISP_STR_VAL(str_obj);
    int radix = 10; /* default base */

    /* Parse optional radix */
    if (radix_obj != NIL) {
        if (LISP_TYPE(radix_obj) != LISP_INTEGER) {
            return lisp_raise_typed(L, sym_type_error, "string->number: radix must be an integer");
        }
        radix = (int)LISP_INT_VAL(radix_obj);
        if (radix < 2 || radix > 36) {
            return lisp_raise_typed(L, sym_type_error, "string->number: radix must be between 2 and 36");
        }
    }

    /* Skip leading whitespace */
    while (*str && isspace((unsigned char)*str)) {
        str++;
    }

    /* Empty string returns #f */
    if (*str == '\0') {
        return NIL;
    }

    /* Handle radix prefix (only if radix not explicitly specified) */
    if (radix == 10 && str[0] == '#' && str[1]) {
        char prefix = str[1];
        if (prefix == 'b' || prefix == 'B') {
            radix = 2;
            str += 2;
        } else if (prefix == 'o' || prefix == 'O') {
            radix = 8;
            str += 2;
        } else if (prefix == 'd' || prefix == 'D') {
            radix = 10;
            str += 2;
        } else if (prefix == 'x' || prefix == 'X') {
            radix = 16;
            str += 2;
        }
    }

    /* Try parsing as float (only for base 10) */
    if (radix == 10 && (strchr(str, '.') != NULL || strchr(str, 'e') != NULL || strchr(str, 'E') != NULL)) {
        char *endptr;
        errno = 0;
        double value = strtod(str, &endptr);

        /* Skip trailing whitespace */
        while (*endptr && isspace((unsigned char)*endptr)) {
            endptr++;
        }

        /* Return float if parse succeeded, else #f */
        if (*endptr == '\0' && errno != ERANGE) {
            return lisp_make_number(value);
        }
        return NIL;
    }

    /* Try parsing as integer */
    char *endptr;
    errno = 0;
    long long value = strtoll(str, &endptr, radix);

    /* Skip trailing whitespace */
    while (*endptr && isspace((unsigned char)*endptr)) {
        endptr++;
    }

    /* Return integer if parse succeeded, else #f */
    if (*endptr != '\0' || errno == ERANGE) {
        return NIL;
    }

    return lisp_make_integer(value);
}

static LispObject *builtin_split(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_2("split");

    LispObject *str_obj = lisp_car(args);
    LispObject *pattern_obj = lisp_car(lisp_cdr(args));

    if (LISP_TYPE(str_obj) != LISP_STRING || LISP_TYPE(pattern_obj) != LISP_STRING) {
        return lisp_raise_typed(L, sym_type_error, "split requires strings");
    }

    const char *str = LISP_STR_VAL(str_obj);
    const char *pattern = LISP_STR_VAL(pattern_obj);
    size_t pattern_len = strlen(pattern);

    /* Handle empty pattern */
    if (pattern_len == 0) {
        return lisp_make_cons(lisp_make_string(str), NIL);
    }

    LispObject *result = NIL;
    LispObject *tail = NULL;

    const char *start = str;
    const char *p = str;

    /* Check if pattern contains wildcards */
    int has_wildcards = (strchr(pattern, '*') != NULL || strchr(pattern, '?') != NULL);

    while (*p) {
        int match = 0;

        if (has_wildcards) {
            match = wildcard_match(pattern, p);
        } else {
            /* Literal string match */
            match = (strncmp(p, pattern, pattern_len) == 0);
        }

        if (match) {
            /* Found match */
            size_t len = p - start;
            char *token = GC_malloc(len + 1);
            strncpy(token, start, len);
            token[len] = '\0';

            LIST_APPEND(result, tail, lisp_make_string(token));

            /* Skip pattern */
            p += pattern_len;
            start = p;
        } else {
            p++;
        }
    }

    /* Add remaining */
    if (*start || result != NIL)
        LIST_APPEND(result, tail, lisp_make_string(start));

    return result;
}

static LispObject *builtin_join(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_2("join");

    LispObject *list_obj = lisp_car(args);
    LispObject *sep_obj = lisp_car(lisp_cdr(args));

    if (LISP_TYPE(sep_obj) != LISP_STRING) {
        return lisp_raise_typed(L, sym_type_error, "join: separator must be a string");
    }

    const char *sep = LISP_STR_VAL(sep_obj);
    size_t sep_len = strlen(sep);

    /* Handle empty list */
    if (list_obj == NIL) {
        return lisp_make_string("");
    }

    /* Calculate total length */
    size_t total_len = 0;
    size_t count = 0;
    LispObject *curr = list_obj;
    while (curr != NIL && curr != NULL && LISP_TYPE(curr) == LISP_CONS) {
        LispObject *elem = lisp_car(curr);
        if (LISP_TYPE(elem) != LISP_STRING) {
            return lisp_raise_typed(L, sym_type_error, "join: all list elements must be strings");
        }
        total_len += strlen(LISP_STR_VAL(elem));
        count++;
        curr = lisp_cdr(curr);
    }

    /* Add separator lengths (count - 1 separators) */
    if (count > 1) {
        total_len += sep_len * (count - 1);
    }

    /* Build result string */
    char *result = GC_malloc(total_len + 1);
    result[0] = '\0';

    curr = list_obj;
    int first = 1;
    while (curr != NIL && curr != NULL && LISP_TYPE(curr) == LISP_CONS) {
        if (!first) {
            strcat(result, sep);
        }
        first = 0;
        LispObject *elem = lisp_car(curr);
        strcat(result, LISP_STR_VAL(elem));
        curr = lisp_cdr(curr);
    }

    return lisp_make_string(result);
}

#define DEFINE_STR_CMP(cname, opname, op)                                           \
    static LispObject *cname(Lisp *L, LispObject *args, Environment *env)           \
    {                                                                               \
        (void)env;                                                                  \
        CHECK_ARGS_2(opname);                                                       \
        LispObject *a = lisp_car(args), *b = lisp_car(lisp_cdr(args));              \
        if (LISP_TYPE(a) != LISP_STRING || LISP_TYPE(b) != LISP_STRING)             \
            return lisp_raise_typed(L, sym_type_error, opname " requires strings"); \
        return (strcmp(LISP_STR_VAL(a), LISP_STR_VAL(b)) op 0)                      \
                   ? LISP_TRUE                                                      \
                   : NIL;                                                           \
    }
DEFINE_STR_CMP(builtin_string_lt, "string<?", <)
DEFINE_STR_CMP(builtin_string_gt, "string>?", >)
DEFINE_STR_CMP(builtin_string_lte, "string<=?", <=)
DEFINE_STR_CMP(builtin_string_gte, "string>=?", >=)
#undef DEFINE_STR_CMP

static LispObject *builtin_string_contains_question(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_2("string-contains?");

    LispObject *haystack = lisp_car(args);
    LispObject *needle = lisp_car(lisp_cdr(args));

    if (LISP_TYPE(haystack) != LISP_STRING || LISP_TYPE(needle) != LISP_STRING) {
        return lisp_raise_typed(L, sym_type_error, "string-contains? requires strings");
    }

    return (strstr(LISP_STR_VAL(haystack), LISP_STR_VAL(needle)) != NULL) ? LISP_TRUE : NIL;
}

static LispObject *builtin_string_index(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_2("string-index");

    LispObject *haystack = lisp_car(args);
    LispObject *needle = lisp_car(lisp_cdr(args));

    if (LISP_TYPE(haystack) != LISP_STRING || LISP_TYPE(needle) != LISP_STRING) {
        return lisp_raise_typed(L, sym_type_error, "string-index requires strings");
    }

    /* Find byte offset where needle occurs in haystack */
    char *found = strstr(LISP_STR_VAL(haystack), LISP_STR_VAL(needle));
    if (found == NULL) {
        return NIL;
    }

    /* Count UTF-8 characters from start to found position */
    int char_index = 0;
    const char *ptr = LISP_STR_VAL(haystack);
    while (ptr < found) {
        ptr = utf8_next_char(ptr);
        if (ptr == NULL) {
            break;
        }
        char_index++;
    }

    return lisp_make_integer(char_index);
}

static LispObject *builtin_string_match_question(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_2("string-match?");

    LispObject *str = lisp_car(args);
    LispObject *pattern = lisp_car(lisp_cdr(args));

    if (LISP_TYPE(str) != LISP_STRING || LISP_TYPE(pattern) != LISP_STRING) {
        return lisp_raise_typed(L, sym_type_error, "string-match? requires strings");
    }

    return wildcard_match(LISP_STR_VAL(pattern), LISP_STR_VAL(str)) ? LISP_TRUE : NIL;
}

static LispObject *builtin_string_prefix_question(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_2("string-prefix?");

    LispObject *prefix = lisp_car(args);
    LispObject *str = lisp_car(lisp_cdr(args));

    if (LISP_TYPE(prefix) != LISP_STRING || LISP_TYPE(str) != LISP_STRING) {
        return lisp_raise_typed(L, sym_type_error, "string-prefix? requires strings");
    }

    size_t prefix_len = strlen(LISP_STR_VAL(prefix));
    size_t str_len = strlen(LISP_STR_VAL(str));

    /* If prefix is longer than string, it can't be a prefix */
    if (prefix_len > str_len) {
        return NIL;
    }

    /* Use strncmp to check if prefix matches the beginning of str */
    return (strncmp(LISP_STR_VAL(prefix), LISP_STR_VAL(str), prefix_len) == 0) ? LISP_TRUE : NIL;
}

/* UTF-8 String operations */
static LispObject *builtin_substring(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    if (args == NIL || lisp_cdr(args) == NIL) {
        return lisp_raise_typed(L, sym_program_error, "substring requires at least 2 arguments");
    }

    LispObject *str_obj = lisp_car(args);
    LispObject *start_obj = lisp_car(lisp_cdr(args));
    LispObject *end_obj = lisp_cdr(lisp_cdr(args)) != NIL ? lisp_car(lisp_cdr(lisp_cdr(args))) : NIL;

    if (LISP_TYPE(str_obj) != LISP_STRING) {
        return lisp_raise_typed(L, sym_type_error, "substring requires a string");
    }
    if (LISP_TYPE(start_obj) != LISP_INTEGER) {
        return lisp_raise_typed(L, sym_type_error, "substring requires integer start index");
    }

    long long start = LISP_INT_VAL(start_obj);
    long long end;

    if (end_obj == NIL || end_obj == NULL) {
        /* No end specified, use string length (codepoint count) */
        end = utf8_strlen(LISP_STR_VAL(str_obj));
    } else {
        if (LISP_TYPE(end_obj) != LISP_INTEGER) {
            return lisp_raise_typed(L, sym_type_error, "substring requires integer end index");
        }
        end = LISP_INT_VAL(end_obj);
    }

    if (start < 0 || end < 0 || start > end) {
        return lisp_raise_typed(L, sym_type_error, "substring: invalid start/end indices");
    }

    /* Use codepoint-based indexing for consistency with length and string-ref */
    size_t start_offset = utf8_byte_offset(LISP_STR_VAL(str_obj), start);
    size_t end_offset = utf8_byte_offset(LISP_STR_VAL(str_obj), end);

    size_t result_len = end_offset - start_offset;
    char *result = GC_malloc(result_len + 1);
    memcpy(result, LISP_STR_VAL(str_obj) + start_offset, result_len);
    result[result_len] = '\0';

    return lisp_make_string(result);
}

static LispObject *builtin_string_ref(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_2("string-ref");

    LispObject *str_obj = lisp_car(args);
    LispObject *index_obj = lisp_car(lisp_cdr(args));

    if (LISP_TYPE(str_obj) != LISP_STRING) {
        return lisp_raise_typed(L, sym_type_error, "string-ref requires a string");
    }
    if (LISP_TYPE(index_obj) != LISP_INTEGER) {
        return lisp_raise_typed(L, sym_type_error, "string-ref requires an integer index");
    }

    long long index = LISP_INT_VAL(index_obj);
    if (index < 0) {
        return lisp_raise_typed(L, sym_type_error, "string-ref: negative index");
    }

    size_t char_count = utf8_strlen(LISP_STR_VAL(str_obj));
    if (index >= (long long)char_count) {
        return lisp_raise_typed(L, sym_type_error, "string-ref: index out of bounds");
    }

    const char *char_ptr = utf8_char_at(LISP_STR_VAL(str_obj), index);
    if (char_ptr == NULL) {
        return lisp_raise_typed(L, sym_type_error, "string-ref: invalid character at index");
    }

    unsigned int codepoint = utf8_get_codepoint(char_ptr);
    return lisp_make_char(codepoint);
}

/* String replace */
static LispObject *builtin_string_replace(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_3("string-replace");

    LispObject *str_obj = lisp_car(args);
    LispObject *old_obj = lisp_car(lisp_cdr(args));
    LispObject *new_obj = lisp_car(lisp_cdr(lisp_cdr(args)));

    if (LISP_TYPE(old_obj) != LISP_STRING || LISP_TYPE(new_obj) != LISP_STRING || LISP_TYPE(str_obj) != LISP_STRING) {
        return lisp_raise_typed(L, sym_type_error, "string-replace requires strings");
    }

    const char *old_str = LISP_STR_VAL(old_obj);
    const char *new_str = LISP_STR_VAL(new_obj);
    const char *str = LISP_STR_VAL(str_obj);

    /* If old string is empty, return original string */
    if (old_str[0] == '\0') {
        return lisp_make_string(GC_strdup(str));
    }

    /* Count occurrences to estimate result size */
    size_t old_len = strlen(old_str);
    size_t new_len = strlen(new_str);
    size_t str_len = strlen(str);
    size_t count = 0;
    const char *pos = str;
    while ((pos = strstr(pos, old_str)) != NULL) {
        count++;
        pos += old_len;
    }

    /* Calculate result size */
    size_t result_len = str_len + (new_len - old_len) * count;
    char *result = GC_malloc(result_len + 1);
    char *result_ptr = result;
    const char *str_ptr = str;

    /* Replace all occurrences */
    while ((pos = strstr(str_ptr, old_str)) != NULL) {
        /* Copy part before match */
        size_t before_len = pos - str_ptr;
        memcpy(result_ptr, str_ptr, before_len);
        result_ptr += before_len;

        /* Copy new string */
        memcpy(result_ptr, new_str, new_len);
        result_ptr += new_len;

        /* Advance past old string */
        str_ptr = pos + old_len;
    }

    /* Copy remaining part */
    size_t remaining = strlen(str_ptr);
    memcpy(result_ptr, str_ptr, remaining);
    result_ptr += remaining;
    *result_ptr = '\0';

    return lisp_make_string(result);
}

static LispObject *string_case_convert(const char *str,
                                       int (*convert)(int))
{
    size_t len = strlen(str);
    char *result = GC_malloc(len + 1);
    const char *src = str;
    char *dst = result;

    while (*src) {
        int codepoint = utf8_get_codepoint(src);
        if (codepoint >= 0 && codepoint < 128) {
            *dst = convert((unsigned char)*src);
            src++;
            dst++;
        } else {
            int bytes = utf8_char_bytes(src);
            memcpy(dst, src, bytes);
            src += bytes;
            dst += bytes;
        }
    }
    *dst = '\0';
    return lisp_make_string(result);
}

static LispObject *builtin_string_upcase(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("string-upcase");
    LispObject *str_obj = lisp_car(args);
    if (LISP_TYPE(str_obj) != LISP_STRING)
        return lisp_raise_typed(L, sym_type_error, "string-upcase requires a string");
    return string_case_convert(LISP_STR_VAL(str_obj), toupper);
}

static LispObject *builtin_string_downcase(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("string-downcase");
    LispObject *str_obj = lisp_car(args);
    if (LISP_TYPE(str_obj) != LISP_STRING)
        return lisp_raise_typed(L, sym_type_error, "string-downcase requires a string");
    return string_case_convert(LISP_STR_VAL(str_obj), tolower);
}

/* String trim - remove leading and trailing whitespace */
static LispObject *builtin_string_trim(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("string-trim");

    LispObject *str_obj = lisp_car(args);
    if (LISP_TYPE(str_obj) != LISP_STRING) {
        return lisp_raise_typed(L, sym_type_error, "string-trim requires a string");
    }

    const char *str = LISP_STR_VAL(str_obj);
    size_t len = strlen(str);

    /* Find start - skip leading whitespace */
    const char *start = str;
    while (*start && isspace((unsigned char)*start)) {
        start++;
    }

    /* If all whitespace, return empty string */
    if (*start == '\0') {
        return lisp_make_string("");
    }

    /* Find end - skip trailing whitespace */
    const char *end = str + len - 1;
    while (end > start && isspace((unsigned char)*end)) {
        end--;
    }

    /* Calculate result length and copy */
    size_t result_len = end - start + 1;
    char *result = GC_malloc(result_len + 1);
    memcpy(result, start, result_len);
    result[result_len] = '\0';

    return lisp_make_string(result);
}

static LispObject *builtin_make_string(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("make-string");

    LispObject *len_arg = lisp_car(args);
    if (LISP_TYPE(len_arg) != LISP_INTEGER) {
        return lisp_raise_typed(L, sym_type_error, "make-string: length must be an integer");
    }

    long long len = LISP_INT_VAL(len_arg);
    if (len < 0) {
        return lisp_raise_typed(L, sym_type_error, "make-string: length cannot be negative");
    }

    // Default fill character is space
    uint32_t fill = ' ';

    LispObject *cdr_args = lisp_cdr(args);
    if (cdr_args != NIL) {
        LispObject *char_arg = lisp_car(cdr_args);
        if (LISP_TYPE(char_arg) != LISP_CHAR) {
            return lisp_raise_typed(L, sym_type_error, "make-string: fill must be a character");
        }
        fill = LISP_CHAR_VAL(char_arg);
    }

    // Encode the fill character once
    char fill_bytes[4];
    int fill_len = 0;
    if (fill < 0x80) {
        fill_bytes[0] = (char)fill;
        fill_len = 1;
    } else if (fill < 0x800) {
        fill_bytes[0] = (char)(0xC0 | (fill >> 6));
        fill_bytes[1] = (char)(0x80 | (fill & 0x3F));
        fill_len = 2;
    } else if (fill < 0x10000) {
        fill_bytes[0] = (char)(0xE0 | (fill >> 12));
        fill_bytes[1] = (char)(0x80 | ((fill >> 6) & 0x3F));
        fill_bytes[2] = (char)(0x80 | (fill & 0x3F));
        fill_len = 3;
    } else {
        fill_bytes[0] = (char)(0xF0 | (fill >> 18));
        fill_bytes[1] = (char)(0x80 | ((fill >> 12) & 0x3F));
        fill_bytes[2] = (char)(0x80 | ((fill >> 6) & 0x3F));
        fill_bytes[3] = (char)(0x80 | (fill & 0x3F));
        fill_len = 4;
    }

    // Allocate output buffer: len characters, each of fill_len bytes
    char *str = GC_malloc(len * fill_len + 1);
    for (long long i = 0; i < len; i++) {
        memcpy(str + i * fill_len, fill_bytes, fill_len);
    }
    str[len * fill_len] = '\0';

    return lisp_make_string(str);
}

static LispObject *builtin_utf8_display_width(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("utf8-display-width");

    LispObject *arg = lisp_car(args);
    if (LISP_TYPE(arg) != LISP_STRING) {
        return lisp_raise_typed(L, sym_type_error, "utf8-display-width: argument must be a string");
    }

    int width = utf8_display_width(LISP_STR_VAL(arg));
    return lisp_make_integer(width);
}

/* base64-encode: encode bytes from a list, vector, or string as base64. */
static LispObject *builtin_base64_encode(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("base64-encode");

    static const char alphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

    LispObject *input = lisp_car(args);
    LispType type = LISP_TYPE(input);

    const unsigned char *data = NULL;
    size_t length = 0;

    if (type == LISP_STRING) {
        data = (const unsigned char *)LISP_STR_VAL(input);
        length = strlen((const char *)data);
    } else if (type == LISP_VECTOR) {
        size_t count = (size_t)LISP_VECTOR_SIZE(input);
        unsigned char *bytes = GC_malloc(count == 0 ? 1 : count);
        LispObject **items = LISP_VECTOR_ITEMS(input);
        for (size_t i = 0; i < count; i++) {
            LispObject *item = items[i];
            if (LISP_TYPE(item) != LISP_INTEGER)
                return lisp_raise_typed(L, sym_type_error, "base64-encode: elements must be integers");
            long long value = LISP_INT_VAL(item);
            if (value < 0 || value > 255)
                return lisp_raise_typed(L, sym_type_error, "base64-encode: elements must be between 0 and 255");
            bytes[i] = (unsigned char)value;
        }

        data = bytes;
        length = count;
    } else if (type == LISP_BYTEVECTOR) {
        data = LISP_BYTEVECTOR_DATA(input);
        length = LISP_BYTEVECTOR_LEN(input);
    } else if (type == LISP_CONS || input == NIL) {
        size_t count = 0;
        LispObject *rest = input;
        while (rest != NIL && rest != NULL) {
            count++;
            rest = lisp_cdr(rest);
        }

        unsigned char *bytes = GC_malloc(count == 0 ? 1 : count);
        size_t index = 0;
        rest = input;
        while (rest != NIL && rest != NULL) {
            LispObject *item = lisp_car(rest);
            if (LISP_TYPE(item) != LISP_INTEGER)
                return lisp_raise_typed(L, sym_type_error, "base64-encode: elements must be integers");
            long long value = LISP_INT_VAL(item);
            if (value < 0 || value > 255)
                return lisp_raise_typed(L, sym_type_error, "base64-encode: elements must be between 0 and 255");
            bytes[index++] = (unsigned char)value;
            rest = lisp_cdr(rest);
        }

        data = bytes;
        length = count;
    } else {
        return lisp_raise_typed(L, sym_type_error,
                                "base64-encode requires a string, list, vector, or bytevector");
    }

    size_t out_length = 4 * ((length + 2) / 3);
    char *out = malloc(out_length + 1);
    if (out == NULL)
        return lisp_raise_error(L, "base64-encode: out of memory");

    size_t pos = 0;
    for (size_t i = 0; i < length; i += 3) {
        size_t remaining = length - i;
        uint32_t a = data[i];
        uint32_t b = remaining > 1 ? data[i + 1] : 0;
        uint32_t c = remaining > 2 ? data[i + 2] : 0;

        out[pos++] = alphabet[a >> 2];
        out[pos++] = alphabet[((a & 0x03) << 4) | (b >> 4)];
        out[pos++] = remaining > 1 ? alphabet[((b & 0x0f) << 2) | (c >> 6)] : '=';
        out[pos++] = remaining > 2 ? alphabet[c & 0x3f] : '=';
    }
    out[pos] = '\0';

    LispObject *result = lisp_make_string(out);
    free(out);
    return result;
}

static int base64_value(unsigned char c)
{
    if (c >= 'A' && c <= 'Z')
        return c - 'A';
    if (c >= 'a' && c <= 'z')
        return c - 'a' + 26;
    if (c >= '0' && c <= '9')
        return c - '0' + 52;
    if (c == '+')
        return 62;
    if (c == '/')
        return 63;
    return -1;
}

/* base64-decode: decode a standard base64 string to a byte vector. */
static LispObject *builtin_base64_decode(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("base64-decode");

    LispObject *input = lisp_car(args);
    if (LISP_TYPE(input) != LISP_STRING)
        return lisp_raise_typed(L, sym_type_error, "base64-decode requires a string");

    const char *src = LISP_STR_VAL(input);
    size_t src_len = strlen(src);
    char *clean = GC_malloc_atomic(src_len + 1);
    size_t clean_len = 0;
    for (size_t i = 0; i < src_len; i++) {
        unsigned char c = (unsigned char)src[i];
        if (isspace(c))
            continue;
        clean[clean_len++] = (char)c;
    }

    if (clean_len == 0)
        return lisp_make_bytevector(0);
    if (clean_len % 4 != 0)
        return lisp_raise_typed(L, sym_type_error, "base64-decode: invalid base64 length");

    size_t groups = clean_len / 4;
    LispObject *result = lisp_make_bytevector(groups * 3);
    size_t out_len = 0;

    for (size_t g = 0; g < groups; g++) {
        const char *quad = clean + g * 4;
        int last = (g + 1 == groups);
        int pad = 0;

        if (quad[0] == '=' || quad[1] == '=')
            return lisp_raise_typed(L, sym_type_error, "base64-decode: misplaced padding");
        int a = base64_value((unsigned char)quad[0]);
        int b = base64_value((unsigned char)quad[1]);
        if (a < 0 || b < 0)
            return lisp_raise_typed(L, sym_type_error, "base64-decode: invalid character");

        int c, d;
        if (quad[2] == '=') {
            if (!last || quad[3] != '=')
                return lisp_raise_typed(L, sym_type_error, "base64-decode: misplaced padding");
            c = 0;
            d = 0;
            pad = 2;
        } else {
            c = base64_value((unsigned char)quad[2]);
            if (c < 0)
                return lisp_raise_typed(L, sym_type_error, "base64-decode: invalid character");
            if (quad[3] == '=') {
                if (!last)
                    return lisp_raise_typed(L, sym_type_error, "base64-decode: misplaced padding");
                d = 0;
                pad = 1;
            } else {
                d = base64_value((unsigned char)quad[3]);
                if (d < 0)
                    return lisp_raise_typed(L, sym_type_error, "base64-decode: invalid character");
            }
        }

        unsigned char *out = LISP_BYTEVECTOR_DATA(result);
        out[out_len++] = (unsigned char)((a << 2) | (b >> 4));
        if (pad < 2)
            out[out_len++] = (unsigned char)(((b & 0x0F) << 4) | (c >> 2));
        if (pad < 1)
            out[out_len++] = (unsigned char)(((c & 0x03) << 6) | d);
    }

    LISP_BYTEVECTOR_LEN(result) = out_len;
    return result;
}

void register_strings_builtins(Lisp *L, Environment *env)
{
    REGISTER("concat", builtin_concat);
    /* Note: string-append is defined as an alias via defalias in stdlib */
    REGISTER("number->string", builtin_number_to_string);
    REGISTER("string->number", builtin_string_to_number);
    REGISTER("split", builtin_split);
    REGISTER("join", builtin_join);
    REGISTER("string<?", builtin_string_lt);
    REGISTER("string>?", builtin_string_gt);
    REGISTER("string<=?", builtin_string_lte);
    REGISTER("string>=?", builtin_string_gte);
    REGISTER("string-contains?", builtin_string_contains_question);
    REGISTER("string-index", builtin_string_index);
    REGISTER("string-match?", builtin_string_match_question);
    REGISTER("substring", builtin_substring);
    REGISTER("string-ref", builtin_string_ref);
    REGISTER("string-prefix?", builtin_string_prefix_question);
    REGISTER("string-replace", builtin_string_replace);
    REGISTER("string-upcase", builtin_string_upcase);
    REGISTER("string-downcase", builtin_string_downcase);
    REGISTER("string-trim", builtin_string_trim);
    REGISTER("make-string", builtin_make_string);
    REGISTER("utf8-display-width", builtin_utf8_display_width);
    REGISTER("base64-encode", builtin_base64_encode);
    REGISTER("base64-decode", builtin_base64_decode);
}
