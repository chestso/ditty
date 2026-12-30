#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include "file_utils.h"
#include "lisp.h"
#include <gc.h>
#include <locale.h>
#include <pcre2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <signal.h>
#include <termios.h>
#include <unistd.h>
#endif

#ifdef HAVE_NACRE
#include "colors.h"
#include "history.h"
#include "repl_app.h"
#include <nacre/ansi_sequences.h>
#include <nacre/cmd.h>
#include <nacre/msg.h>
#include <nacre/runtime.h>
#include <ditty/highlight.h>
#include <ditty/flare_source.h>
#include <ditty/flare_writer.h>
#include <ditty/flare_layout.h>

#endif

#include "ditty_version.h"
#ifndef DITTY_VERSION
#define DITTY_VERSION "unknown"
#endif

/* Boehm GC manages most allocations, and its finalizers (e.g. the one that frees
 * a compiled regex's pcre2_code) are not guaranteed to run at process exit.
 * LeakSanitizer also cannot see into the GC heap to know those blocks are still
 * referenced, so it reports false positives. Disable leak detection; ASan and
 * UBSan still catch real memory errors. */
#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define DITTY_ASAN 1
#endif
#endif
#if defined(__SANITIZE_ADDRESS__)
#define DITTY_ASAN 1
#endif

#ifdef DITTY_ASAN
const char *__asan_default_options(void)
{
    return "detect_leaks=0";
}
#endif

/* Interpreter and (for the TUI callbacks) its root environment. */
static Lisp *g_L = NULL;

#ifdef HAVE_NACRE

/* Global state */
static Environment *g_env = NULL;
static ReplAppModel *g_app = NULL;
static TuiRuntime *g_runtime = NULL;

static FlareStyle *g_style = NULL; /* Dracula style, created once */
static FlareLayout g_layout = { .width = 76, .terminal_rows = 24, .resized = 0 };

/* ANSI color buffers */
static char color_prompt[32];
static char color_error[32];
static char color_info[32];
static char color_nil[32];
static char color_number[32];
static char string_color[32];
static char color_symbol[32];
static char color_function[32];
static char color_result[32];

static void init_colors(void)
{
    ansi_format_fg_color_rgb(color_prompt, sizeof(color_prompt),
                             COLOR_PROMPT_R, COLOR_PROMPT_G, COLOR_PROMPT_B);
    ansi_format_fg_color_rgb(color_error, sizeof(color_error),
                             COLOR_ERROR_R, COLOR_ERROR_G, COLOR_ERROR_B);
    ansi_format_fg_color_rgb(color_info, sizeof(color_info),
                             COLOR_INFO_R, COLOR_INFO_G, COLOR_INFO_B);
    ansi_format_fg_color_rgb(color_nil, sizeof(color_nil),
                             COLOR_NIL_R, COLOR_NIL_G, COLOR_NIL_B);
    ansi_format_fg_color_rgb(color_number, sizeof(color_number),
                             COLOR_NUMBER_R, COLOR_NUMBER_G, COLOR_NUMBER_B);
    ansi_format_fg_color_rgb(string_color, sizeof(string_color),
                             COLOR_STRING_R, COLOR_STRING_G, COLOR_STRING_B);
    ansi_format_fg_color_rgb(color_symbol, sizeof(color_symbol),
                             COLOR_SYMBOL_R, COLOR_SYMBOL_G, COLOR_SYMBOL_B);
    ansi_format_fg_color_rgb(color_function, sizeof(color_function),
                             COLOR_FUNCTION_R, COLOR_FUNCTION_G, COLOR_FUNCTION_B);
    ansi_format_fg_color_rgb(color_result, sizeof(color_result),
                             COLOR_RESULT_R, COLOR_RESULT_G, COLOR_RESULT_B);
}

static const char *color_for_type(LispType type)
{
    switch (type) {
    case LISP_NIL:
        return color_nil;
    case LISP_NUMBER:
    case LISP_INTEGER:
    case LISP_CHAR:
        return color_number;
    case LISP_STRING:
        return string_color;
    case LISP_SYMBOL:
        return color_symbol;
    case LISP_LAMBDA:
    case LISP_MACRO:
    case LISP_BUILTIN:
        return color_function;
    default:
        return color_result;
    }
}

/* --- Flare highlight callback for textinput --- */

static char *highlight_lisp(const char *text, size_t len, void *userdata)
{
    /* The textinput widget calls us per-line, but we need the full buffer
     * to correctly highlight multiline constructs (strings, lists, etc.)
     * We use userdata to get the textinput and access the full text. */
    TuiTextInput *textinput = (TuiTextInput *)userdata;

    /* Empty input: return empty string */
    if (!text || len == 0) {
        char *empty = malloc(1);
        if (empty)
            empty[0] = '\0';
        return empty;
    }

    /* Get full buffer if we have textinput access */
    const char *full_text = text;
    size_t full_len = len;

    if (textinput) {
        const char *buffer = tui_textinput_text(textinput);
        if (buffer) {
            full_text = buffer;
            full_len = strlen(buffer);
        }
    }

    /* Find the offset of this line within the full buffer.
     * We do this by finding where 'text' appears in 'full_text'.
     * This works because the widget passes us a pointer into the buffer. */
    size_t line_offset = 0;
    if (full_text != text && full_len > 0) {
        /* text is a pointer into full_text - find its offset */
        if (text >= full_text && text < full_text + full_len) {
            line_offset = (size_t)(text - full_text);
        }
    }

    /* Highlight the full buffer */
    FlareSource *source = flare_source_string(full_text, full_len, 0);
    if (!source)
        goto fallback;

    FlareTokenSource *lexer = flare_lexer_ditty(source, g_L);
    if (!lexer)
        goto fallback;

    /* Collect tokens */
    size_t token_count = 0;
    size_t token_capacity = 64;
    FlareToken *tokens = malloc(token_capacity * sizeof(FlareToken));
    if (!tokens) {
        flare_token_source_free(lexer);
        goto fallback;
    }

    FlareToken tok;
    while (flare_token_source_pull(lexer, &tok) > 0) {
        if (token_count >= token_capacity) {
            token_capacity *= 2;
            FlareToken *tmp = realloc(tokens, token_capacity * sizeof(FlareToken));
            if (!tmp) {
                free(tokens);
                flare_token_source_free(lexer);
                goto fallback;
            }
            tokens = tmp;
        }
        tokens[token_count++] = tok;
    }
    flare_token_source_free(lexer);

    /* Format full buffer */
    char *full_ansi = flare_format_terminal(tokens, token_count, g_style, BFLARE_COLOR_TRUECOLOR, 0);
    free(tokens);

    if (!full_ansi)
        goto fallback;

    /* Extract the line from full_ansi.
     * The formatter now emits SGR codes after each newline, so we can find
     * our line by counting newlines in the source and matching in the output. */

    /* Count newlines before line_offset in source to get line number */
    size_t line_number = 0;
    for (size_t i = 0; i < line_offset && i < full_len; i++) {
        if (full_text[i] == '\n')
            line_number++;
    }

    /* Find the Nth newline in the ANSI output */
    size_t ansi_pos = 0;
    size_t current_line = 0;
    size_t ansi_len = strlen(full_ansi);

    while (current_line < line_number && ansi_pos < ansi_len) {
        if (full_ansi[ansi_pos] == '\n') {
            current_line++;
        }
        ansi_pos++;
    }

    /* Find end of this line (next newline or end of string) */
    size_t line_start = ansi_pos;
    size_t line_end = ansi_pos;
    while (line_end < ansi_len && full_ansi[line_end] != '\n') {
        line_end++;
    }

    /* Extract the line portion */
    size_t line_len = line_end - line_start;
    /* Strip trailing newline — nacre passes line content without the \n */
    while (line_len > 0 && full_ansi[line_start + line_len - 1] == '\n')
        line_len--;
    char *result = malloc(line_len + 1);
    if (result) {
        memcpy(result, full_ansi + line_start, line_len);
        result[line_len] = '\0';
    }

    free(full_ansi);

    if (result && result[0])
        return result;

    free(result);

fallback:
    {
        char *fallback = malloc(len + 1);
        if (fallback) {
            memcpy(fallback, text, len);
            fallback[len] = '\0';
        }
        return fallback;
    }
}

/* --- Completion --- */

static LispCompleteContext detect_context(const char *buffer, int cursor_pos)
{
    int i = cursor_pos - 1;

    while (i >= 0 && buffer[i] != ' ' && buffer[i] != '\t' && buffer[i] != '(' && buffer[i] != ')' &&
           buffer[i] != '\'' && buffer[i] != '`') {
        i--;
    }

    while (i >= 0 && (buffer[i] == ' ' || buffer[i] == '\t')) {
        i--;
    }

    if (i >= 0 && buffer[i] == '(') {
        return LISP_COMPLETE_CALLABLE;
    }

    int j = i;
    if (j >= 0) {
        int func_end = j + 1;
        while (j >= 0 && buffer[j] != ' ' && buffer[j] != '\t' && buffer[j] != '(') {
            j--;
        }
        int func_start = j + 1;
        int func_len = func_end - func_start;

        if (func_len == 4 && strncmp(buffer + func_start, "set!", 4) == 0) {
            while (j >= 0 && (buffer[j] == ' ' || buffer[j] == '\t')) {
                j--;
            }
            if (j >= 0 && buffer[j] == '(') {
                return LISP_COMPLETE_VARIABLE;
            }
        }
    }

    return LISP_COMPLETE_ALL;
}

/* Completion provider — bridges repl_app to the lisp completion API */
static char **repl_tab_complete(const char *prefix, int word_start,
                                const char *buffer, int cursor_pos)
{
    (void)word_start;
    LispCompleteContext ctx = detect_context(buffer, cursor_pos);
    return lisp_get_completions(g_env, prefix, ctx);
}

/* --- Completeness check for Enter interception --- */

static int is_form_complete(const char *text)
{
    const char *ptr = text;
    LispObject *expr = lisp_read(g_L, &ptr);
    if (expr == NULL)
        return 1;
    if (LISP_TYPE(expr) == LISP_ERROR &&
        LISP_ERROR_TYPE(expr) == sym_unclosed_input)
        return 0;
    return 1;
}

/* --- Auto-indentation helper --- */

static int count_unclosed_parens(const char *text)
{
    int depth = 0;
    int in_string = 0;
    int in_comment = 0;

    for (const char *p = text; *p; p++) {
        if (in_comment) {
            if (p[0] == '\n')
                in_comment = 0;
            continue;
        }
        if (in_string) {
            if (*p == '\\' && p[1])
                p++;
            else if (*p == '"')
                in_string = 0;
            continue;
        }
        if (*p == ';') {
            in_comment = 1;
            continue;
        }
        if (*p == '"') {
            in_string = 1;
            continue;
        }
        if (*p == '(')
            depth++;
        else if (*p == ')')
            depth--;
    }
    return depth < 0 ? 0 : depth;
}

static int compute_auto_indent(const char *text)
{
    return count_unclosed_parens(text) * 2;
}

/* Ctrl-C handler: abort current edit, start fresh prompt */
static void handle_break(void)
{
    tui_textinput_clear(g_app->textinput);
    tui_runtime_finish_inline(g_runtime);
}

#endif /* HAVE_NACRE */

/* --- Ctrl-C during evaluation ---
 *
 * The TUI runs in raw mode with ISIG off, and nacre owns SIGINT outside
 * evaluation. Around each evaluation we turn terminal signals back on and
 * install a handler that asks the interpreter to stop at its next eval
 * check. On Windows the equivalent is ENABLE_PROCESSED_INPUT plus a console
 * control handler (which runs on its own thread). */

typedef struct
{
#ifdef _WIN32
    DWORD input_mode;
    int have_mode;
#else
    struct sigaction old_sa;
    struct termios saved_termios;
    int have_termios;
#endif
} EvalSignalState;

#ifdef _WIN32
static BOOL WINAPI cli_ctrl_handler(DWORD type)
{
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT) {
        lisp_interrupt(g_L);
        return TRUE;
    }
    return FALSE;
}
#else
static void cli_sigint_handler(int sig)
{
    (void)sig;
    lisp_interrupt(g_L);
}
#endif

static void eval_signals_begin(EvalSignalState *st)
{
    memset(st, 0, sizeof(*st));
#ifdef _WIN32
    HANDLE h_in = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode;
    if (GetConsoleMode(h_in, &mode)) {
        st->input_mode = mode;
        st->have_mode = 1;
        SetConsoleMode(h_in, mode | ENABLE_PROCESSED_INPUT);
    }
    SetConsoleCtrlHandler(cli_ctrl_handler, TRUE);
#else
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = cli_sigint_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    sigaction(SIGINT, &sa, &st->old_sa);
    if (tcgetattr(STDIN_FILENO, &st->saved_termios) == 0) {
        st->have_termios = 1;
        struct termios eval_t = st->saved_termios;
        eval_t.c_lflag |= ISIG;
        tcsetattr(STDIN_FILENO, TCSANOW, &eval_t);
    }
#endif
}

static void eval_signals_end(EvalSignalState *st)
{
#ifdef _WIN32
    SetConsoleCtrlHandler(cli_ctrl_handler, FALSE);
    if (st->have_mode)
        SetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), st->input_mode);
#else
    if (st->have_termios)
        tcsetattr(STDIN_FILENO, TCSANOW, &st->saved_termios);
    sigaction(SIGINT, &st->old_sa, NULL);
#endif
    /* A Ctrl-C that arrived just as evaluation finished must not interrupt
     * the next one. */
    if (g_L)
        g_L->interrupted = 0;
}

static LispStatus cli_try_eval(LispObject *expr, Environment *env, LispObject **out)
{
    EvalSignalState sigs;
    eval_signals_begin(&sigs);
    LispStatus status = lisp_try_eval(g_L, expr, env, out);
    eval_signals_end(&sigs);
    return status;
}

static LispStatus cli_try_load_file(const char *filename, Environment *env, LispObject **out)
{
    EvalSignalState sigs;
    eval_signals_begin(&sigs);
    LispStatus status = lisp_try_load_file(g_L, filename, env, out);
    eval_signals_end(&sigs);
    return status;
}

/* --- Output helpers --- */

/* In raw mode (nacre TUI), the terminal does not translate \n to \r\n.
 * Multi-line output from lisp_print() contains bare \n which causes
 * a staircase effect. Write \r\n explicitly for correct display. */
static void print_raw_output(const char *color, const char *text, const char *reset)
{
    fputs(color, stdout);
    for (const char *p = text; *p; p++) {
        if (*p == '\n')
            fputs("\r\n", stdout);
        else
            fputc(*p, stdout);
    }
    fputs(reset, stdout);
    fputs("\r\n", stdout);
}

#ifdef HAVE_NACRE
/* --- /doc command --- */

static void print_doc(const char *name)
{
    /* Resolve the typed name through the reader so pkg:name / pkg::name
     * syntax works, then look up the binding documentation. */
    const char *input = name;
    LispObject *sym = lisp_read(g_L, &input);
    const char *md = NULL;
    if (sym != NULL && LISP_TYPE(sym) == LISP_SYMBOL)
        md = lisp_resolve_documentation(g_L, g_env, LISP_SYM_VAL(sym));

    if (md != NULL) {
        size_t md_len = strlen(md);

        FlareSource *source = flare_source_string(md, md_len, 0);
        FlareWriter *writer = flare_writer_buffer();
        char *ansi = NULL;
        if (source && writer) {
            FlareTokenSource *lexer = flare_lexer_commonmark(source, g_L);
            if (lexer) {
                /* Use terminal width for word wrap */
                g_layout.width = g_runtime ? tui_runtime_get_width(g_runtime) : 80;

                FlareFormatter *formatter = flare_formatter_terminal_ex(
                    BFLARE_COLOR_TRUECOLOR, writer, g_style, NULL, NULL, &g_layout);
                if (formatter) {
                    if (flare_formatter_format(formatter, lexer) == 0) {
                        size_t out_len = 0;
                        ansi = flare_writer_buffer_steal(writer, &out_len);
                        (void)out_len;
                    }
                    flare_formatter_free(formatter);
                }
                /* Formatter takes ownership of lexer when reflow is applied.
                 * If no reflow (width <= 0), we must free it. */
                if (g_layout.width <= 0) {
                    flare_token_source_free(lexer);
                }
            }
        }
        flare_writer_free(writer);

        if (ansi) {
            for (size_t i = 0; i < strlen(ansi); i++) {
                if (ansi[i] == '\n')
                    fputs("\r\n", stdout);
                else
                    fputc(ansi[i], stdout);
            }
            fputs("\r\n", stdout);
            free(ansi);
        } else {
            /* Fallback: print raw markdown if highlighting fails */
            print_raw_output(color_result, md, SGR_RESET);
        }
        return;
    }

    printf("%sNo documentation for '%s'%s\r\n", color_error, name, SGR_RESET);
}

#endif /* HAVE_NACRE */ /* --- Non-interactive helpers --- */

static LispObject *argv_to_list(int start, int end, char **argv)
{
    LispObject *result = NIL;
    for (int i = end - 1; i >= start; i--) {
        LispObject *str = lisp_make_string(argv[i]);
        result = lisp_make_cons(str, result);
    }
    return result;
}

static void print_library_versions(void)
{
    unsigned gc_v = GC_get_version();
    char gc_buf[32];
    snprintf(gc_buf, sizeof(gc_buf), "%u.%u.%u", gc_v >> 16, (gc_v >> 8) & 0xff,
             gc_v & 0xff);

    char pcre2_buf[64];
    pcre2_config(PCRE2_CONFIG_VERSION, pcre2_buf);
    char *sp = strchr(pcre2_buf, ' ');
    if (sp)
        *sp = '\0';

    printf("Libraries:\n");
    printf("  bdw-gc  %s\n", gc_buf);
    printf("  pcre2   %s\n", pcre2_buf);
#ifdef NACRE_VERSION
    printf("  nacre   %s\n", NACRE_VERSION);
#endif
}

static void print_version(void)
{
    printf("ditty %s\n", DITTY_VERSION);
    printf("Copyright (C) 2026 Thomas Christensen\n");
    printf("License MIT: <https://opensource.org/licenses/MIT>\n");
    printf("This is free software: you are free to change and redistribute it.\n");
    printf("There is NO WARRANTY, to the extent permitted by law.\n");
    printf("\n");
    print_library_versions();
    printf("\n");
    printf("Built with: %s\n", BUILD_CC);
}

static void print_help(void)
{
    printf("Ditty Lisp Interpreter v%s\n", DITTY_VERSION);
    printf("\n");
    printf("Usage:\n");
    printf("  ditty                          Start interactive REPL\n");
    printf("  ditty -e \"CODE\"                Execute CODE and exit\n");
    printf("  ditty FILE [FILE...]           Execute FILE(s) and exit\n");
    printf("  ditty FILE -- [ARG...]         Run FILE with script arguments\n");
    printf("  ditty -h, --help               Show this help message\n");
    printf("  ditty -V, --version            Show version information\n");
    printf("\n");
    printf("Examples:\n");
    printf("  ditty                            # Start REPL\n");
    printf("  ditty -e \"(+ 1 2 3)\"             # Execute code\n");
    printf("  ditty script.lisp                # Run file\n");
    printf("  ditty script.lisp -- -i foo.txt  # Run with args in *command-line-args*\n");
    printf("  ditty -e \"(define x 10) (* x 5)\" # Multiple expressions\n");
    printf("\n");
    printf("REPL Commands:\n");
    printf("  /quit             Exit the REPL\n");
    printf("  /load <filename>  Load and execute a Lisp file\n");
    printf("\n");
    printf("See LANGUAGE_GUIDE.md for concepts and BUILTIN_REFERENCE.md for function listings.\n");
}

#ifdef HAVE_NACRE

/* --- REPL command handler --- */

static int handle_command(const char *input, Environment *env)
{
    while (*input == ' ' || *input == '\t')
        input++;

    if (strncmp(input, "/quit", 5) == 0) {
        return 1;
    }

    if (strncmp(input, "/load", 5) == 0) {
        const char *filename = input + 5;
        while (*filename == ' ' || *filename == '\t')
            filename++;

        if (*filename == '\0') {
            printf("%sERROR: /load requires a filename%s\n",
                   color_error, SGR_RESET);
            return 0;
        }

        char *fname = GC_strdup(filename);
        LispObject *result = NULL;

        LispStatus status = cli_try_load_file(fname, env, &result);
        if (status == LISP_EXIT) {
            int code = (int)LISP_INT_VAL(result);
            lisp_free(g_L);
            g_L = NULL;
            exit(code); /* atexit(cleanup) saves history and frees the runtime */
        }
        if (status == LISP_SIGNALED) {
            print_raw_output(color_error, lisp_error_report(result), SGR_RESET);
        } else {
            char *output = lisp_print(result);
            const char *clr = color_for_type(LISP_TYPE(result));
            print_raw_output(clr, output, SGR_RESET);
        }

        return 0;
    }

    if (strncmp(input, "/doc ", 5) == 0) {
        const char *name = input + 5;
        while (*name == ' ' || *name == '\t')
            name++;
        if (*name == '\0') {
            printf("%sERROR: /doc requires a symbol name%s\r\n",
                   color_error, SGR_RESET);
            return 0;
        }
        print_doc(name);
        return 0;
    }

    return -1;
}

/* --- Runtime command handler --- */

static void handle_line_submit(char *line)
{
    /* The textinput's line_submit() already cleared the buffer and
     * passed us the submitted text. Enter only reaches submit when
     * the form is complete (repl_app_update intercepts incomplete). */
    const char *full_text = line ? line : "";

    /* Add to history before processing */
    tui_textinput_history_add(g_app->textinput, full_text);

    /* Handle /quit / /load */
    if (full_text[0] == '/') {
        tui_runtime_finish_inline(g_runtime);
        int cmd_result = handle_command(full_text, g_env);
        if (cmd_result == 1) {
            tui_runtime_schedule(g_runtime, tui_cmd_quit());
            return;
        } else if (cmd_result == 0) {
            tui_runtime_flush(g_runtime);
            return;
        }
    }

    /* Parse the submitted text */
    const char *input_ptr = full_text;
    LispObject *expr = lisp_read(g_L, &input_ptr);

    if (expr == NULL || LISP_TYPE(expr) == LISP_ERROR) {
        tui_runtime_flush(g_runtime);
        return;
    }

    /* Complete form — evaluate it.
     * Use tui_runtime_finish_inline to move cursor past all rendered
     * content (even if cursor was on an earlier line), then print
     * output directly. The event loop's next flush renders the fresh
     * prompt below the output. */
    tui_runtime_finish_inline(g_runtime);

    LispObject *eval_result = NULL;

    /* Display result: a signaled error is a diagnostic, a returned error
     * value is a value like any other. An exit unwound to here: leave with
     * its code after the interpreter's cleanups. */
    LispStatus status = cli_try_eval(expr, g_env, &eval_result);
    if (status == LISP_EXIT) {
        int code = (int)LISP_INT_VAL(eval_result);
        fflush(stdout);
        lisp_free(g_L);
        g_L = NULL;
        exit(code); /* atexit(cleanup) saves history and frees the runtime */
    }
    if (status == LISP_SIGNALED) {
        print_raw_output(color_error, lisp_error_report(eval_result), SGR_RESET);
    } else {
        char *output = lisp_print(eval_result);
        const char *clr = color_for_type(LISP_TYPE(eval_result));
        print_raw_output(clr, output, SGR_RESET);
    }
    fflush(stdout);
}

static void handle_tab_complete(TuiCmd *cmd)
{
    char *prefix = cmd->payload.tab_complete.prefix;
    int word_start = cmd->payload.tab_complete.word_start;

    const char *buffer = tui_textinput_text(g_app->textinput);
    int cursor_pos = (int)tui_textinput_cursor(g_app->textinput);

    char **completions = NULL;
    if (g_app->on_tab_complete)
        completions = g_app->on_tab_complete(prefix, word_start, buffer, cursor_pos);

    if (!completions || !completions[0]) {
        /* No completions — nothing to do */
        if (completions && g_app->free_completions)
            g_app->free_completions(completions);
        return;
    }

    int count = 0;
    while (completions[count])
        count++;

    /* Compute common prefix for multiple matches — only on initial Tab.
     * During live filtering (popup already visible), just update the list
     * without modifying the text. */
    if (count > 1 && !tui_list_popup_is_visible(g_app->popup)) {
        const char *first = completions[0];
        int common_len = (int)strlen(first);
        for (int c = 1; c < count; c++) {
            int j = 0;
            while (j < common_len && completions[c][j] == first[j])
                j++;
            common_len = j;
        }
        int prefix_len = (int)strlen(prefix);
        if (common_len > prefix_len) {
            /* Insert the common prefix, then show popup with all matches */
            char *common = malloc(common_len + 1);
            if (common) {
                memcpy(common, first, common_len);
                common[common_len] = '\0';
                tui_textinput_insert_completion(g_app->textinput, word_start, common);
                free(common);
            }
        }
    }

    /* Package completions into a message and post back to repl_app_update */
    ReplCompletionsData *data = malloc(sizeof(ReplCompletionsData));
    if (data) {
        data->texts = completions;
        data->count = count;
        data->word_start = word_start;
        data->prefix = strdup(prefix);
        TuiMsg reply = tui_msg_custom(REPL_MSG_COMPLETIONS_READY, data);
        tui_runtime_post(g_runtime, reply);
    } else {
        /* Allocation failed — fall back to freeing completions */
        if (g_app->free_completions)
            g_app->free_completions(completions);
    }
}

static void handle_app_cmd(TuiCmd *cmd, void *user_data)
{
    (void)user_data;

    if (cmd->type == TUI_CMD_LINE_SUBMIT) {
        handle_line_submit(cmd->payload.line);
    } else if (cmd->type == TUI_CMD_TAB_COMPLETE) {
        handle_tab_complete(cmd);
    }

    tui_cmd_free(cmd);
}

/* --- Cleanup --- */

static void cleanup(void)
{
    if (g_app && g_app->textinput) {
        history_save(g_app->textinput);
    }

    g_app = NULL;

    if (g_style) {
        flare_style_free(g_style);
        g_style = NULL;
    }

    if (g_runtime) {
        tui_runtime_free(g_runtime);
        g_runtime = NULL;
    }
}

/* --- Interactive REPL --- */

static void run_interactive_repl(Environment *env)
{
    init_colors();

    /* The library's Dracula style, reused across all highlight calls:
     * the REPL paints with the same palette it prints results in
     * (cli/colors.h). */
    g_style = flare_style_dracula();

    ReplAppConfig app_config = {
        .terminal_width = 80,
        .terminal_height = 24,
    };
    TuiRuntimeConfig runtime_config = {
        .raw_mode = 1,
        .output = stdout,
        .cmd_handler = handle_app_cmd,
        .cmd_handler_data = NULL,
    };
    g_runtime = tui_runtime_create((TuiComponent *)repl_app_component(), &app_config, &runtime_config);
    if (!g_runtime) {
        fprintf(stderr, "ERROR: Failed to create TUI runtime\n");
        return;
    }
    g_app = (ReplAppModel *)tui_runtime_model(g_runtime);

    /* Set prompt style */
    TuiStyle prompt_style = tui_style_foreground(
        tui_style_new(),
        tui_color_rgb(COLOR_PROMPT_R, COLOR_PROMPT_G, COLOR_PROMPT_B));
    tui_textinput_set_focused_prompt_style(g_app->textinput, prompt_style);
    tui_textinput_set_blurred_prompt_style(g_app->textinput, prompt_style);

    /* Wire flare syntax highlighting into the textinput.
     * Pass the textinput as userdata so the callback can access the full
     * buffer for multiline construct highlighting. */
    tui_textinput_set_text_renderer(g_app->textinput, highlight_lisp, g_app->textinput);

    /* Wire completion provider */
    g_app->on_tab_complete = repl_tab_complete;
    g_app->free_completions = lisp_free_completions;

    /* Wire completeness check for Enter interception */
    g_app->is_complete = is_form_complete;
    g_app->compute_indent = compute_auto_indent;
    g_app->on_break = handle_break;

    /* Load history from previous sessions */
    history_load(g_app->textinput);

    /* Give repl_app the runtime handle for posting messages */
    repl_app_set_runtime(g_runtime);

    atexit(cleanup);

    /* Welcome message — printed before entering inline mode */
    printf("%sDitty Lisp %s%s\n"
           "Copyright (C) 2026 Thomas Christensen\n"
           "License MIT: <https://opensource.org/licenses/MIT>\n"
           "This is free software: you are free to change and redistribute it.\n"
           "There is NO WARRANTY, to the extent permitted by law.\n"
           "\n"
           "%sType expressions to evaluate%s, %s/quit%s %sto exit%s, %s/load%s %s<file> to load a file%s, %s/doc%s %s<name> for docs%s\n"
           "%sTab for completion%s, %sUp/Down for history%s\n\n",
           color_function, DITTY_VERSION, SGR_RESET,
           color_info, SGR_RESET,
           color_prompt, SGR_RESET, color_info, SGR_RESET,
           color_prompt, SGR_RESET, color_info, SGR_RESET,
           color_prompt, SGR_RESET, color_info, SGR_RESET,
           color_info, SGR_RESET, color_info, SGR_RESET);

    tui_runtime_run(g_runtime);
}

#endif /* HAVE_NACRE */

/* --- Main --- */

int main(int argc, char **argv)
{
    setlocale(LC_ALL, "");

    /* Handle help flag */
    if (argc > 1 && (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-?") == 0)) {
        print_help();
        return 0;
    }

    /* Handle version flag */
    if (argc > 1 && (strcmp(argv[1], "-V") == 0 || strcmp(argv[1], "--version") == 0)) {
        print_version();
        return 0;
    }

    /* Initialize interpreter */
    g_L = lisp_new();
    if (!g_L) {
        fprintf(stderr, "ERROR: Failed to initialize Lisp interpreter\n");
        return 1;
    }
    /* The CLI grants everything: filesystem, OS, terminal and network
     * modules are available to scripts. A core-only embedder grants none. */
    lisp_register_fs(g_L);
    lisp_register_os(g_L);
    lisp_register_tty(g_L);
    lisp_register_dns(g_L, 0);
    lisp_register_net(g_L, 0);
    lisp_register_http(g_L, 0);

    Environment *env = lisp_env(g_L);
#ifdef HAVE_NACRE
    g_env = env;
#endif

    env_define(env, LISP_SYM_VAL(lisp_intern(g_L, "*command-line-args*")), NIL, NULL);

    /* Populate *load-path* from DITTY_LISP_PATH + data directories.
     *
     * DITTY_LISP_PATH entries come first, then the platform's data
     * directories: XDG_DATA_HOME and XDG_DATA_DIRS on Unix; on Windows
     * %APPDATA%\ditty\lisp plus the two exe-relative layouts - the
     * portable ZIP (ditty.exe next to share\ditty\lisp) and a prefix
     * install (ditty.exe in bin\, share\ one level up) - so `require`
     * finds the shipped libraries with no environment setup.
     */
    {
        const char *dirs[128];
        int n_dirs = 0;
        char buf[4096];
#define ADD_DIR(s)                         \
    do {                                   \
        if (n_dirs < 128 && (s) && (s)[0]) \
            dirs[n_dirs++] = GC_strdup(s); \
    } while (0)

        const char *lisp_path = getenv("DITTY_LISP_PATH");
        if (lisp_path && lisp_path[0]) {
            char *copy = strdup(lisp_path);
            char *saveptr = NULL;
#ifdef _WIN32
            const char *sep = ";";
#else
            const char *sep = ":";
#endif
            for (char *dir = strtok_r(copy, sep, &saveptr); dir;
                 dir = strtok_r(NULL, sep, &saveptr)) {
                ADD_DIR(dir);
            }
            free(copy);
        }

#ifndef _WIN32
        const char *data_home = getenv("XDG_DATA_HOME");
        if (data_home && data_home[0]) {
            snprintf(buf, sizeof(buf), "%s/ditty/lisp", data_home);
            ADD_DIR(buf);
        } else {
            const char *home = getenv("HOME");
            if (home && home[0]) {
                snprintf(buf, sizeof(buf), "%s/.local/share/ditty/lisp", home);
                ADD_DIR(buf);
            }
        }
        const char *data_dirs = getenv("XDG_DATA_DIRS");
        if (!data_dirs || !data_dirs[0])
            data_dirs = "/usr/local/share:/usr/share";
        {
            char *copy = strdup(data_dirs);
            char *saveptr = NULL;
            for (char *dir = strtok_r(copy, ":", &saveptr); dir;
                 dir = strtok_r(NULL, ":", &saveptr)) {
                snprintf(buf, sizeof(buf), "%s/ditty/lisp", dir);
                ADD_DIR(buf);
            }
            free(copy);
        }
#else
        const char *appdata = getenv("APPDATA");
        if (appdata && appdata[0]) {
            snprintf(buf, sizeof(buf), "%s\\ditty\\lisp", appdata);
            ADD_DIR(buf);
        }
        wchar_t wpath[MAX_PATH];
        if (GetModuleFileNameW(NULL, wpath, MAX_PATH) > 0) {
            char exe_path[MAX_PATH];
            WideCharToMultiByte(CP_UTF8, 0, wpath, -1, exe_path, MAX_PATH, NULL, NULL);
            char *last_sep = strrchr(exe_path, '\\');
            if (last_sep) {
                *last_sep = '\0';
                snprintf(buf, sizeof(buf), "%s\\share\\ditty\\lisp", exe_path);
                ADD_DIR(buf);
                snprintf(buf, sizeof(buf), "%s\\..\\share\\ditty\\lisp", exe_path);
                ADD_DIR(buf);
            }
        }
#endif
#undef ADD_DIR
        lisp_set_load_path(g_L, dirs, n_dirs);
    }

    /* Handle -e/--eval/-c flag */
    if (argc > 2 && (strcmp(argv[1], "-e") == 0 || strcmp(argv[1], "--eval") == 0 || strcmp(argv[1], "-c") == 0)) {
        const char *code = argv[2];
        const char *input = code;

        while (*input) {
            const char *parse_start = input;
            LispObject *expr = lisp_read(g_L, &input);

            if (expr == NULL)
                break;

            /* Check for a parse error before the progress test: the reader
             * does not advance past a stray ')' glued to the previous form,
             * and stopping there would silently drop the rest of the code. */
            if (LISP_TYPE(expr) == LISP_ERROR) {
                fprintf(stderr, "%s\n", lisp_error_report(expr));
                lisp_free(g_L);
                return 1;
            }

            if (input == parse_start) {
                fprintf(stderr, "ERROR: reader made no progress\n");
                lisp_free(g_L);
                return 1;
            }

            LispObject *result = NULL;

            LispStatus status = cli_try_eval(expr, env, &result);
            if (status == LISP_EXIT) {
                int code = (int)LISP_INT_VAL(result);
                lisp_free(g_L);
                return code;
            }
            if (status == LISP_SIGNALED) {
                fprintf(stderr, "%s\n", lisp_error_report(result));
                lisp_free(g_L);
                return 1;
            }

            printf("%s\n", lisp_print(result));
        }

        lisp_free(g_L);
        return 0;
    }

    /* File execution mode */
    if (argc > 1) {
        int separator_pos = -1;
        for (int i = 1; i < argc; i++) {
            if (strcmp(argv[i], "--") == 0) {
                separator_pos = i;
                break;
            }
        }

        int file_end = (separator_pos > 0) ? separator_pos : argc;

        if (separator_pos > 0) {
            LispObject *args_list = argv_to_list(separator_pos + 1, argc, argv);
            env_set(env, LISP_SYM_VAL(lisp_intern(g_L, "*command-line-args*")), args_list);
        }

        for (int i = 1; i < file_end; i++) {
            char resolved[4096];
            const char *path = file_resolve(argv[i], resolved, sizeof(resolved));
            FILE *file = file_open(path, "rb");
            if (file == NULL) {
                fprintf(stderr, "ERROR: Cannot open file: %s\n", argv[i]);
                return 1;
            }

            /* Resolve to an absolute path so *load-pathname* and the script
             * directory are stable regardless of how the script was invoked
             * (relative vs absolute, and independent of CWD). */
            char abs_buf[4096];
            const char *abs = file_absolute_path(path, abs_buf, sizeof(abs_buf));
            const char *effective_path = abs ? abs : path;

            /* Register the directory of the first script so `require` finds
             * sibling libraries without relying on CWD or DITTY_LISP_PATH.
             * Only the first file is treated as "the app" (multi-file
             * invocation is rare and accumulating dirs is surprising). */
            if (i == 1 && abs) {
                char dir_buf[4096];
                file_dirname(abs, dir_buf, sizeof(dir_buf));
                if (dir_buf[0]) {
                    /* Prepend so the script's siblings win over the
                     * startup path; *load-path* mirrors the change. */
                    lisp_add_load_path(g_L, dir_buf);
                }
            }

            fseek(file, 0, SEEK_END);
            long size = ftell(file);
            fseek(file, 0, SEEK_SET);

            char *buffer = GC_malloc(size + 1);
            size_t actual_read = fread(buffer, 1, size, file);
            buffer[actual_read] = '\0';
            fclose(file);

            /* Set *load-pathname* to the absolute script path */
            env_set(env, LISP_SYM_VAL(sym_star_load_pathname_star), lisp_make_string(effective_path));

            const char *input = buffer;

            while (*input) {
                const char *parse_start = input;
                LispObject *expr = lisp_read(g_L, &input);

                if (expr == NULL)
                    break;

                /* Check for a parse error before the progress test: the
                 * reader does not advance past a stray ')' glued to the
                 * previous form, and stopping there would silently drop the
                 * rest of the script. */
                if (LISP_TYPE(expr) == LISP_ERROR) {
                    fprintf(stderr, "%s: %s\n", argv[i], lisp_error_report(expr));
                    return 1;
                }

                if (input == parse_start) {
                    fprintf(stderr, "%s: ERROR: reader made no progress\n", argv[i]);
                    return 1;
                }

                LispObject *result = NULL;

                LispStatus status = cli_try_eval(expr, env, &result);
                if (status == LISP_EXIT) {
                    int code = (int)LISP_INT_VAL(result);
                    lisp_free(g_L);
                    return code;
                }
                if (status == LISP_SIGNALED) {
                    fprintf(stderr, "%s: %s\n", argv[i], lisp_error_report(result));
                    lisp_free(g_L);
                    return 1;
                }
            }
        }

        lisp_free(g_L);
        return 0;
    }

#ifdef HAVE_NACRE
    /* Interactive REPL */
    run_interactive_repl(env);

    env_free(env);
    lisp_free(g_L);

    return 0;
#else
    /* Line-mode REPL fallback (no nacre required) */
    printf("Ditty Lisp %s\n", DITTY_VERSION);
    printf("Copyright (C) 2026 Thomas Christensen\n");
    printf("License MIT: <https://opensource.org/licenses/MIT>\n");
    printf("This is free software: you are free to change and redistribute it.\n");
    printf("There is NO WARRANTY, to the extent permitted by law.\n");
    printf("\n");
    printf("Type expressions to evaluate, /quit to exit\n\n");

    char line[8192];
    char expr_buf[8192] = { 0 };
    int expr_len = 0;
    int exit_code = 0;

    while (1) {
        const char *prompt = expr_len > 0 ? "... " : ">>> ";
        printf("%s", prompt);
        fflush(stdout);

        if (!fgets(line, sizeof(line), stdin)) {
            printf("\n");
            break;
        }

        /* Strip trailing newline */
        size_t line_len = strlen(line);
        while (line_len > 0 && (line[line_len - 1] == '\n' || line[line_len - 1] == '\r'))
            line[--line_len] = '\0';

        /* Skip blank lines when not accumulating */
        if (expr_len == 0) {
            int blank = 1;
            for (size_t i = 0; i < line_len; i++) {
                if (line[i] != ' ' && line[i] != '\t') {
                    blank = 0;
                    break;
                }
            }
            if (blank)
                continue;
        }

        /* Handle /quit */
        if (expr_len == 0 && strncmp(line, "/quit", 5) == 0)
            break;

        /* Accumulate */
        if (expr_len > 0 && expr_len < (int)sizeof(expr_buf) - 2)
            expr_buf[expr_len++] = ' ';
        if (expr_len + (int)line_len < (int)sizeof(expr_buf) - 1) {
            strcpy(expr_buf + expr_len, line);
            expr_len += line_len;
        }

        /* Try to parse */
        const char *input_ptr = expr_buf;
        LispObject *expr = lisp_read(g_L, &input_ptr);

        if (expr != NULL && LISP_TYPE(expr) == LISP_ERROR &&
            LISP_ERROR_TYPE(expr) == sym_unclosed_input) {
            /* Incomplete — keep reading */
            continue;
        }

        if (expr == NULL) {
            expr_len = 0;
            expr_buf[0] = '\0';
            continue;
        }

        if (LISP_TYPE(expr) == LISP_ERROR) {
            char *err_str = lisp_print(expr);
            printf("%s\n", err_str);
            expr_len = 0;
            expr_buf[0] = '\0';
            continue;
        }

        /* Evaluate */
        LispObject *result = NULL;

        LispStatus status = cli_try_eval(expr, env, &result);
        if (status == LISP_EXIT) {
            exit_code = (int)LISP_INT_VAL(result);
            break;
        }
        if (status == LISP_SIGNALED) {
            printf("%s\n", lisp_error_report(result));
        } else {
            printf("%s\n", lisp_print(result));
        }

        expr_len = 0;
        expr_buf[0] = '\0';
    }

    lisp_free(g_L);
    return exit_code;
#endif
}
