/* test_modules.c - host module registration, the dns grant, and the
 * per-interpreter name-resolution cache.
 */

#include "flare_testkit.h"
#include "../include/lisp.h"
#include "../include/ditty/dns.h"
#include "../include/ditty/net.h"

#include <stdio.h>
#include <string.h>

#ifndef DITTY_TEST_SRCDIR
#define DITTY_TEST_SRCDIR ".."
#endif

static LispObject *builtin_mud_send(Lisp *L, LispObject *args, Environment *env)
{
    (void)L;
    (void)args;
    (void)env;
    return lisp_make_string("sent");
}

static const LispExport mud_exports[] = {
    { "send", builtin_mud_send, "Send a line to the server." },
    { NULL, NULL, NULL },
};

static void test_define_module_binds_qualified_only(void)
{
    Lisp *a = lisp_new();
    Lisp *b = lisp_new();
    ASSERT_NOT_NULL(a);
    ASSERT_NOT_NULL(b);
    lisp_define_module(a, "mud", mud_exports);

    LispObject *out = NULL;
    ASSERT_EQ(lisp_try_eval_string(a, "(mud:send)", &out), LISP_OK);
    ASSERT_STR_EQ(LISP_STR_VAL(out), "sent");
    ASSERT_EQ(lisp_try_eval_string(a, "(bound? 'mud:send)", &out), LISP_OK);
    ASSERT_EQ(out, LISP_TRUE);
    ASSERT_EQ(lisp_try_eval_string(a, "(bound? 'send)", &out), LISP_OK);
    ASSERT_EQ(out, NIL);
    ASSERT_EQ(lisp_try_eval_string(a, "(documentation 'mud:send)", &out),
              LISP_OK);
    ASSERT_STR_EQ(LISP_STR_VAL(out), "Send a line to the server.");
    ASSERT_EQ(lisp_try_eval_string(a, "(function-name mud:send)", &out),
              LISP_OK);
    ASSERT_STR_EQ(LISP_STR_VAL(out), "mud:send");

    /* The module is not imported until use-package; then its exports are
     * accessible unqualified (and require succeeds only on a granted host). */
    ASSERT_EQ(lisp_try_eval_string(a, "(bound? 'send)", &out), LISP_OK);
    ASSERT_EQ(out, NIL);
    ASSERT_EQ(lisp_try_eval_string(a, "(require 'mud)", &out), LISP_OK);
    ASSERT_EQ(out, lisp_intern(a, "mud"));
    ASSERT_EQ(lisp_try_eval_string(a, "(provided? 'mud)", &out), LISP_OK);
    ASSERT_EQ(out, LISP_TRUE);
    ASSERT_EQ(lisp_try_eval_string(a,
                                   "(progn (use-package 'mud) (send))",
                                   &out),
              LISP_OK);
    ASSERT_STR_EQ(LISP_STR_VAL(out), "sent");
    ASSERT_EQ(lisp_try_eval_string(a, "(documentation 'send)", &out),
              LISP_OK);
    ASSERT_STR_EQ(LISP_STR_VAL(out), "Send a line to the server.");

    /* Another interpreter did not grant the module. */
    ASSERT_EQ(lisp_try_eval_string(b, "(bound? 'mud:send)", &out), LISP_OK);
    ASSERT_EQ(out, NIL);
    ASSERT_EQ(lisp_try_eval_string(b, "(mud:send)", &out), LISP_SIGNALED);
    ASSERT_EQ(LISP_TYPE(out), LISP_ERROR);
    /* Ungranted host modules cannot be required. */
    ASSERT_EQ(lisp_try_eval_string(b, "(require 'mud)", &out), LISP_SIGNALED);
    ASSERT_EQ(LISP_TYPE(out), LISP_ERROR);

    lisp_free(a);
    lisp_free(b);
}

static void test_dns_grant_and_network_error(void)
{
    Lisp *L = lisp_new();
    Lisp *plain = lisp_new();
    ASSERT_NOT_NULL(L);
    ASSERT_NOT_NULL(plain);
    lisp_register_dns(L, 0);

    ASSERT_TRUE(lisp_dns(L) != NULL);
    ASSERT_EQ(lisp_dns(L), lisp_dns(L));

    LispObject *out = NULL;
    ASSERT_EQ(lisp_try_eval_string(L, "(bound? 'dns:resolve)", &out), LISP_OK);
    ASSERT_EQ(out, LISP_TRUE);
    ASSERT_EQ(lisp_try_eval_string(L, "(bound? 'resolve)", &out), LISP_OK);
    ASSERT_EQ(out, NIL);
    ASSERT_EQ(lisp_try_eval_string(L, "(require 'dns)", &out), LISP_OK);
    ASSERT_EQ(lisp_try_eval_string(
                  L, "(progn (use-package 'dns) (bound? 'resolve))", &out),
              LISP_OK);
    ASSERT_EQ(out, LISP_TRUE);
    ASSERT_EQ(lisp_try_eval_string(
                  L, "(condition-case e (use-package 'http) "
                     "(package-error (error-type e)))",
                  &out),
              LISP_OK);
    ASSERT_EQ(out, sym_package_error);

    ASSERT_EQ(lisp_try_eval_string(L, "(dns:public? \"8.8.8.8\")", &out),
              LISP_OK);
    ASSERT_EQ(out, LISP_TRUE);
    ASSERT_EQ(lisp_try_eval_string(L, "(dns:public? \"10.0.0.1\")", &out),
              LISP_OK);
    ASSERT_EQ(out, NIL);
    ASSERT_EQ(lisp_try_eval_string(L, "(dns:public? \"::1\")", &out),
              LISP_OK);
    ASSERT_EQ(out, NIL);

    /* Numeric resolve does not touch DNS or the network. */
    ASSERT_EQ(lisp_try_eval_string(
                  L,
                  "(equal? (dns:resolve \"127.0.0.1\" :family :v4) "
                  "'(\"127.0.0.1\"))",
                  &out),
              LISP_OK);
    ASSERT_EQ(out, LISP_TRUE);
    ASSERT_EQ(lisp_try_eval_string(
                  L, "(null? (dns:resolve \"127.0.0.1\" :family :v6))", &out),
              LISP_OK);
    ASSERT_EQ(out, LISP_TRUE);
    ASSERT_EQ(lisp_try_eval_string(L, "(null? (dns:flush))", &out), LISP_OK);
    ASSERT_EQ(out, LISP_TRUE);

    /* A host that cannot be encoded signals network-error with data :dns. */
    ASSERT_EQ(lisp_try_eval_string(
                  L,
                  "(condition-case e (dns:resolve \"\") "
                  "(network-error (list (error-type e) (error-data e))))",
                  &out),
              LISP_OK);
    ASSERT_EQ(LISP_TYPE(out), LISP_CONS);
    ASSERT_EQ(LISP_CAR(out), sym_network_error);
    ASSERT_EQ(LISP_CAR(LISP_CDR(out)), lisp_make_keyword(L, ":dns"));

    /* A core-only interpreter has no dns names and cannot require it. */
    ASSERT_EQ(lisp_try_eval_string(plain, "(bound? 'dns:resolve)", &out),
              LISP_OK);
    ASSERT_EQ(out, NIL);
    ASSERT_EQ(lisp_try_eval_string(plain, "(require 'dns)", &out),
              LISP_SIGNALED);
    ASSERT_EQ(LISP_TYPE(out), LISP_ERROR);

    lisp_free(L);
    lisp_free(plain);
}

/* The host's connect-policy floor: scripts can tighten but never relax it.
 * Refusal happens at the address filter, so no server is needed. */
static void test_policy_floor(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    LispObject *out = NULL;

    /* A PUBLIC_ONLY dns grant does not even list private addresses. */
    lisp_register_dns(L, LISP_NET_PUBLIC_ONLY);
    ASSERT_EQ(lisp_try_eval_string(L, "(dns:resolve \"127.0.0.1\")", &out),
              LISP_OK);
    ASSERT_EQ(out, NIL);
    ASSERT_EQ(lisp_try_eval_string(
                  L, "(dns:resolve \"127.0.0.1\" :family :v4)", &out),
              LISP_OK);
    ASSERT_EQ(out, NIL);
    /* The predicate itself is unaffected. */
    ASSERT_EQ(lisp_try_eval_string(L, "(dns:public? \"127.0.0.1\")", &out),
              LISP_OK);
    ASSERT_EQ(out, NIL);
    lisp_free(L);

    /* Policy bits accumulate across grants: net granted unrestricted, then
     * http granted PUBLIC_ONLY, floors net too. */
    L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_net(L, 0);
    lisp_register_http(L, LISP_NET_PUBLIC_ONLY);
    ASSERT_EQ(lisp_try_eval_string(
                  L,
                  "(condition-case e (net:connect \"127.0.0.1\" 80 "
                  "                                :public-only nil) "
                  "  (network-error (error-data e)))",
                  &out),
              LISP_OK);
    ASSERT_EQ(out, lisp_make_keyword(L, ":socket"));
    ASSERT_EQ(lisp_try_eval_string(
                  L,
                  "(condition-case e (http:request \"http://127.0.0.1:1/\") "
                  "  (network-error (error-data e)))",
                  &out),
              LISP_OK);
    ASSERT_EQ(out, lisp_make_keyword(L, ":socket"));
    /* A stream fails at its first pull, not at http:open. */
    ASSERT_EQ(lisp_try_eval_string(
                  L,
                  "(condition-case e "
                  "    (http:response (http:open \"http://127.0.0.1:1/\")) "
                  "  (network-error (error-data e)))",
                  &out),
              LISP_OK);
    ASSERT_EQ(out, lisp_make_keyword(L, ":socket"));
    lisp_free(L);

    /* Without a floor the script can still tighten per call. */
    L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_net(L, 0);
    ASSERT_EQ(lisp_try_eval_string(
                  L,
                  "(condition-case e (net:connect \"127.0.0.1\" 80 "
                  "                                :public-only #t) "
                  "  (network-error (error-data e)))",
                  &out),
              LISP_OK);
    ASSERT_EQ(out, lisp_make_keyword(L, ":socket"));
    lisp_free(L);
}

static void test_addr_format_parse_and_dns_resolve(void)
{
    DittyAddr a;
    char text[128];

    ASSERT_EQ(ditty_addr_parse("127.0.0.1", &a), 0);
    ASSERT_EQ(ditty_addr_format(&a, text, sizeof(text)), 0);
    ASSERT_STR_EQ(text, "127.0.0.1");
    ASSERT_EQ(ditty_addr_format(&a, text, 3), -1);
    ASSERT_EQ(ditty_addr_parse("::1", &a), 0);
    ASSERT_EQ(ditty_addr_format(&a, text, sizeof(text)), 0);
    ASSERT_STR_EQ(text, "::1");
    ASSERT_EQ(ditty_addr_parse("[::1]", &a), 0);
    ASSERT_EQ(ditty_addr_parse("not-an-ip", &a), -1);
    ASSERT_EQ(ditty_addr_parse("", &a), -1);

    DittyDns *dns = ditty_dns_new();
    ASSERT_NOT_NULL(dns);
    DittyAddr out[4];
    char err[160];
    int n = ditty_dns_resolve(dns, "127.0.0.1", 80, out, 4, err, sizeof(err));
    ASSERT_TRUE(n >= 1);
    ASSERT_EQ(ditty_addr_format(&out[0], text, sizeof(text)), 0);
    ASSERT_STR_EQ(text, "127.0.0.1");

    /* IDN encoding is applied before the resolver; an invalid name fails
     * with a reason and stores nothing. */
    ASSERT_EQ(ditty_dns_resolve(dns, "a..b", 80, out, 4, err, sizeof(err)), -1);
    ASSERT_TRUE(err[0] != '\0');
    ditty_dns_flush(dns);
    ditty_dns_free(dns);
    ditty_dns_free(NULL);
}

static int has_completion(char **items, const char *name)
{
    if (!items)
        return 0;
    for (int i = 0; items[i]; i++) {
        if (strcmp(items[i], name) == 0)
            return 1;
    }
    return 0;
}

static void test_package_completion_and_per_binding_docs(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_define_module(L, "mud", mud_exports);
    LispObject *out = NULL;

    ASSERT_EQ(lisp_try_eval_string(L, "(in-package 'app)", &out), LISP_OK);
    ASSERT_EQ(lisp_try_eval_string(L, "(define public-var 1)", &out), LISP_OK);
    ASSERT_EQ(lisp_try_eval_string(L, "(define private-var 2)", &out), LISP_OK);
    ASSERT_EQ(lisp_try_eval_string(L, "(define (hidden-fn) 3)", &out), LISP_OK);
    ASSERT_EQ(lisp_try_eval_string(L, "(export 'public-var)", &out), LISP_OK);
    ASSERT_EQ(lisp_try_eval_string(L, "(in-package 'user)", &out), LISP_OK);
    ASSERT_EQ(lisp_try_eval_string(L, "(use-package 'app)", &out), LISP_OK);
    ASSERT_EQ(lisp_try_eval_string(L, "(use-package 'mud)", &out), LISP_OK);

    char **all = lisp_get_completions(lisp_env(L), "", LISP_COMPLETE_ALL);
    ASSERT_TRUE(has_completion(all, "public-var"));
    ASSERT_TRUE(!has_completion(all, "private-var"));
    ASSERT_TRUE(has_completion(all, "send"));
    ASSERT_TRUE(has_completion(all, "car"));
    lisp_free_completions(all);

    char **callable = lisp_get_completions(lisp_env(L), "", LISP_COMPLETE_CALLABLE);
    ASSERT_TRUE(has_completion(callable, "send"));
    ASSERT_TRUE(!has_completion(callable, "public-var"));
    lisp_free_completions(callable);

    /* Per-binding docs: two packages with the same symbol name. */
    ASSERT_EQ(lisp_try_eval_string(L, "(in-package 'doc-a)", &out), LISP_OK);
    ASSERT_EQ(lisp_try_eval_string(L, "(define value 1)", &out), LISP_OK);
    ASSERT_EQ(lisp_try_eval_string(L, "(export 'value)", &out), LISP_OK);
    ASSERT_EQ(lisp_try_eval_string(L, "(in-package 'doc-b)", &out), LISP_OK);
    ASSERT_EQ(lisp_try_eval_string(L, "(define value 2)", &out), LISP_OK);
    ASSERT_EQ(lisp_try_eval_string(L, "(export 'value)", &out), LISP_OK);
    ASSERT_EQ(lisp_try_eval_string(L, "(set-documentation! 'doc-a:value \"A\")", &out),
              LISP_OK);
    ASSERT_EQ(lisp_try_eval_string(L, "(set-documentation! 'doc-b:value \"B\")", &out),
              LISP_OK);
    ASSERT_EQ(lisp_try_eval_string(L, "(equal? (documentation 'doc-a:value) \"A\")", &out),
              LISP_OK);
    ASSERT_EQ(out, LISP_TRUE);
    ASSERT_EQ(lisp_try_eval_string(L, "(equal? (documentation 'doc-b:value) \"B\")", &out),
              LISP_OK);
    ASSERT_EQ(out, LISP_TRUE);

    /* Sealed packages refuse mutation through the evaluator too. */
    ASSERT_EQ(lisp_try_eval_string(L, "(in-package 'user)", &out), LISP_OK);
    ASSERT_EQ(lisp_try_eval_string(L, "(set! car 1)", &out), LISP_SIGNALED);
    ASSERT_EQ(LISP_ERROR_TYPE(out), sym_package_error);

    lisp_free(L);
}

/* ---- Step 10: fs/os/tty leave core; exit; output; host load path ---- */

static void test_core_only_reaches_nothing(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    LispObject *out = NULL;

    /* No file, environment or terminal access without a grant. */
    const char *unbound[] = {
        "fs:open",
        "fs:load",
        "fs:read-file",
        "fs:write-file",
        "fs:exists?",
        "fs:mkdir",
        "fs:delete",
        "fs:save-package",
        "fs:add-load-path",
        "os:getenv",
        "os:sleep",
        "tty:raw",
        "tty:wait",
        "tty:read-byte",
        "tty:write",
        /* the old core names are gone */
        "open",
        "load",
        "delete-file",
        "read-file-raw",
        "file-exists?",
        "file-is-directory?",
        "mkdir",
        "delete-directory",
        "expand-path",
        "current-directory",
        "pwd",
        "home-directory",
        "config-directory",
        "data-directory",
        "temporary-file-directory",
        "make-temp-file",
        "getenv",
        "sleep",
        "package-save",
        "set-terminal-raw",
        "restore-terminal",
        "terminal-size",
        "terminal-wait",
        "terminal-write",
        "read-byte",
        "read-byte-timeout",
    };
    for (size_t i = 0; i < sizeof(unbound) / sizeof(unbound[0]); i++) {
        char code[128];
        snprintf(code, sizeof(code), "(bound? '%s)", unbound[i]);
        ASSERT_EQ(lisp_try_eval_string(L, code, &out), LISP_OK);
        ASSERT_EQ(out, NIL);
    }
    ASSERT_EQ(lisp_try_eval_string(L, "(fs:open \"x\")", &out), LISP_SIGNALED);
    ASSERT_EQ(lisp_try_eval_string(L, "(os:getenv \"PATH\")", &out), LISP_SIGNALED);

    /* Working with values you already hold stays in core, as do the pure
     * path-name helpers and the platform identifier. */
    const char *bound[] = {
        "close",
        "read-line",
        "write-line",
        "write-string",
        "read-bytes",
        "write-bytes",
        "stream-eol",
        "read-sexp",
        "read-json",
        "read-from-string",
        "open-input-string",
        "open-output-string",
        "system-type",
        "file-name-directory",
        "file-name-nondirectory",
        "directory-file-name",
        "exit",
        "quit",
        "require",
        "provide",
    };
    for (size_t i = 0; i < sizeof(bound) / sizeof(bound[0]); i++) {
        char code[128];
        snprintf(code, sizeof(code), "(bound? '%s)", bound[i]);
        ASSERT_EQ(lisp_try_eval_string(L, code, &out), LISP_OK);
        ASSERT_EQ(out, LISP_TRUE);
    }

    /* require searches only the host load path: empty path, no file —
     * even one that exists in the working directory. */
    FILE *f = fopen("test-modules-cwd-lib.lisp", "w");
    ASSERT_NOT_NULL(f);
    fputs("(provide 'test-modules-cwd-lib)\n", f);
    fclose(f);
    ASSERT_EQ(lisp_try_eval_string(L, "(require 'test-modules-cwd-lib)", &out),
              LISP_SIGNALED);
    remove("test-modules-cwd-lib.lisp");

    /* Grants are per interpreter. */
    Lisp *G = lisp_new();
    ASSERT_NOT_NULL(G);
    lisp_register_fs(G);
    lisp_register_os(G);
    lisp_register_tty(G);
    ASSERT_EQ(lisp_try_eval_string(G, "(bound? 'fs:open)", &out), LISP_OK);
    ASSERT_EQ(out, LISP_TRUE);
    ASSERT_EQ(lisp_try_eval_string(G, "(bound? 'os:getenv)", &out), LISP_OK);
    ASSERT_EQ(out, LISP_TRUE);
    ASSERT_EQ(lisp_try_eval_string(G, "(bound? 'tty:wait)", &out), LISP_OK);
    ASSERT_EQ(out, LISP_TRUE);
    ASSERT_EQ(lisp_try_eval_string(G, "(require 'fs)", &out), LISP_OK);
    ASSERT_EQ(lisp_try_eval_string(L, "(bound? 'fs:open)", &out), LISP_OK);
    ASSERT_EQ(out, NIL);
    ASSERT_EQ(lisp_try_eval_string(L, "(require 'fs)", &out), LISP_SIGNALED);

    /* A granted, sealed module cannot be modified by scripts. */
    ASSERT_EQ(lisp_try_eval_string(G, "(set! fs:open 1)", &out), LISP_SIGNALED);
    ASSERT_EQ(lisp_try_eval_string(
                  G, "(progn (in-package 'fs) (define open 1))", &out),
              LISP_SIGNALED);

    lisp_free(G);
    lisp_free(L);
}

/* An ungranted grant module fails clearly and cannot be satisfied by a
 * load-path file of the same name. */
static void test_require_ungranted_module(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_fs(L); /* fs granted; dns not */
    LispObject *out = NULL;

    ASSERT_EQ(lisp_try_eval_string(L, "(require 'fs)", &out), LISP_OK);
    ASSERT_EQ(lisp_try_eval_string(L, "(require 'dns)", &out), LISP_SIGNALED);
    ASSERT_EQ(LISP_ERROR_TYPE(out), sym_package_error);
    ASSERT_NOT_NULL(LISP_ERROR_MESSAGE(out));
    ASSERT_TRUE(strstr(LISP_ERROR_MESSAGE(out), "not granted") != NULL);

    /* A file named fs.lisp on the load path does not grant the module. */
    FILE *f = fopen("fs.lisp", "w");
    ASSERT_NOT_NULL(f);
    fputs("(provide 'fs)\n", f);
    fclose(f);
    const char *dirs[] = { "." };
    lisp_set_load_path(L, dirs, 1);
    Lisp *G = lisp_new(); /* no grants at all */
    ASSERT_NOT_NULL(G);
    lisp_set_load_path(G, dirs, 1);
    ASSERT_EQ(lisp_try_eval_string(G, "(require 'fs)", &out), LISP_SIGNALED);
    ASSERT_EQ(LISP_ERROR_TYPE(out), sym_package_error);
    ASSERT_EQ(lisp_try_eval_string(G, "(bound? 'fs:open)", &out), LISP_OK);
    ASSERT_EQ(out, NIL);
    remove("fs.lisp");

    lisp_free(G);
    lisp_free(L);
}

static void test_exit_unwinds_with_cleanups(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    LispObject *out = NULL;

    /* exit unwinds to the try boundary with the code; cleanups run. */
    ASSERT_EQ(lisp_try_eval_string(
                  L, "(progn (define cleaned nil) "
                     "       (unwind-protect (exit 7) (set! cleaned #t)))",
                  &out),
              LISP_EXIT);
    ASSERT_EQ(LISP_TYPE(out), LISP_INTEGER);
    ASSERT_EQ(LISP_INT_VAL(out), 7);
    ASSERT_EQ(lisp_try_eval_string(L, "cleaned", &out), LISP_OK);
    ASSERT_EQ(out, LISP_TRUE);

    /* condition-case cannot catch an exit, even with the catch-all. */
    ASSERT_EQ(lisp_try_eval_string(
                  L, "(condition-case e (exit 3) (error 'caught))", &out),
              LISP_EXIT);
    ASSERT_EQ(LISP_INT_VAL(out), 3);

    /* Nested cleanups run innermost-first on the way out. */
    ASSERT_EQ(lisp_try_eval_string(
                  L, "(progn (define trail nil) "
                     "  (unwind-protect "
                     "    (unwind-protect (exit 0) "
                     "      (set! trail (cons 'inner trail))) "
                     "    (set! trail (cons 'outer trail))))",
                  &out),
              LISP_EXIT);
    ASSERT_EQ(LISP_INT_VAL(out), 0);
    ASSERT_EQ(lisp_try_eval_string(L, "trail", &out), LISP_OK);
    ASSERT_EQ(lisp_car(out), lisp_intern(L, "outer"));
    ASSERT_EQ(lisp_car(lisp_cdr(out)), lisp_intern(L, "inner"));

    /* Default code is 0; the interpreter stays usable afterwards. */
    ASSERT_EQ(lisp_try_eval_string(L, "(exit)", &out), LISP_EXIT);
    ASSERT_EQ(LISP_INT_VAL(out), 0);
    ASSERT_EQ(lisp_try_eval_string(L, "(+ 1 2)", &out), LISP_OK);
    ASSERT_EQ(LISP_INT_VAL(out), 3);

    /* quit is the same builtin. */
    ASSERT_EQ(lisp_try_eval_string(L, "(quit 2)", &out), LISP_EXIT);
    ASSERT_EQ(LISP_INT_VAL(out), 2);

    lisp_free(L);
}

typedef struct
{
    char buf[4096];
    size_t len;
} OutputCapture;

static void capture_output(void *data, const char *text)
{
    OutputCapture *c = data;
    size_t n = strlen(text);
    if (c->len + n < sizeof(c->buf)) {
        memcpy(c->buf + c->len, text, n);
        c->len += n;
    }
    c->buf[c->len] = '\0';
}

static int capture_flush_count;

static void capture_flush(void *data)
{
    (void)data;
    capture_flush_count++;
}

static void test_output_redirect(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    OutputCapture cap = { { 0 }, 0 };
    LispObject *out = NULL;

    lisp_set_output(L, capture_output, &cap);
    ASSERT_EQ(lisp_try_eval_string(
                  L, "(progn (princ \"hi\") (terpri) "
                     "       (prin1 \"s\") (print 'x) "
                     "       (format #t \"~A=~S\" 42 \"v\"))",
                  &out),
              LISP_OK);
    ASSERT_STR_EQ(cap.buf, "hi\n\"s\"\nx 42=\"v\"");

    /* format with nil still returns a string, untouched by the sink. */
    size_t before = cap.len;
    ASSERT_EQ(lisp_try_eval_string(L, "(format nil \"~A\" 9)", &out), LISP_OK);
    ASSERT_STR_EQ(LISP_STR_VAL(out), "9");
    ASSERT_EQ(cap.len, before);

    /* flush-output invokes the sink's flush callback, and does not write. */
    capture_flush_count = 0;
    lisp_set_output_flush(L, capture_flush, &cap);
    ASSERT_EQ(lisp_try_eval_string(
                  L, "(progn (flush-output) (flush-output nil))", &out),
              LISP_OK);
    ASSERT_EQ(out, NIL);
    ASSERT_EQ(capture_flush_count, 2);
    ASSERT_STR_EQ(cap.buf, "hi\n\"s\"\nx 42=\"v\"");
    lisp_set_output_flush(L, NULL, NULL);

    /* NULL restores stdout; the sink is per interpreter. */
    Lisp *Other = lisp_new();
    ASSERT_NOT_NULL(Other);
    ASSERT_EQ(lisp_try_eval_string(Other, "(bound? 'princ)", &out), LISP_OK);
    ASSERT_EQ(out, LISP_TRUE);
    lisp_free(Other);
    lisp_set_output(L, NULL, NULL);

    lisp_free(L);
}

static void test_load_path_host_owned(void)
{
    Lisp *L = lisp_new();
    ASSERT_NOT_NULL(L);
    lisp_register_fs(L);
    LispObject *out = NULL;

    /* The host sets the path; *load-path* mirrors it. */
    const char *dirs[] = { ".", DITTY_TEST_SRCDIR "/tests/fixtures/extra_lib" };
    lisp_set_load_path(L, dirs, 2);
    ASSERT_EQ(lisp_try_eval_string(L, "(length *load-path*)", &out), LISP_OK);
    ASSERT_EQ(LISP_INT_VAL(out), 2);

    /* Lisp cannot set! the root binding. */
    ASSERT_EQ(lisp_try_eval_string(L, "(set! *load-path* nil)", &out),
              LISP_SIGNALED);

    /* fs:add-load-path prepends and require honors it. */
    char code[512];
    snprintf(code, sizeof(code), "(fs:add-load-path \"%s/tests/fixtures/extra_lib\")",
             DITTY_TEST_SRCDIR);
    ASSERT_EQ(lisp_try_eval_string(L, code, &out), LISP_OK);
    ASSERT_EQ(lisp_try_eval_string(L, "(require 'extra-lib)", &out), LISP_OK);
    ASSERT_EQ(lisp_try_eval_string(L, "extra-lib:extra-lib-value", &out),
              LISP_OK);
    ASSERT_EQ(LISP_INT_VAL(out), 4242);

    /* lisp_add_load_path is the C twin. */
    lisp_add_load_path(L, DITTY_TEST_SRCDIR "/tests/fixtures");
    ASSERT_EQ(lisp_try_eval_string(L, "(car *load-path*)", &out), LISP_OK);
    ASSERT_STR_EQ(LISP_STR_VAL(out), DITTY_TEST_SRCDIR "/tests/fixtures");

    lisp_free(L);
}

int main(void)
{
    printf("test_modules:\n");
    RUN_TEST(test_define_module_binds_qualified_only);
    RUN_TEST(test_dns_grant_and_network_error);
    RUN_TEST(test_policy_floor);
    RUN_TEST(test_addr_format_parse_and_dns_resolve);
    RUN_TEST(test_package_completion_and_per_binding_docs);
    RUN_TEST(test_core_only_reaches_nothing);
    RUN_TEST(test_require_ungranted_module);
    RUN_TEST(test_exit_unwinds_with_cleanups);
    RUN_TEST(test_output_redirect);
    RUN_TEST(test_load_path_host_owned);
    TEST_SUMMARY();
}
