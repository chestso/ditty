# Test suite using Automake's parallel test harness
# C unit tests (compiled, run as plain executables)
FLARE_TESTS = \
    test_token_type \
    test_color \
    test_style \
    test_flare \
    test_flare_lexer_ditty_classifier \
    test_flare_lexer_ditty \
    test_flare_lexer_commonmark \
    test_flare_terminal_style \
    test_highlight_sequence

check_PROGRAMS = test_sf_kind test_repl_completeness test_auto_indent test_file_utils test_utf16 test_utf8 test_interpreters test_eval_machine test_async_fibers test_async_io test_modules test_addr_cache test_net test_http test_http_lisp $(FLARE_TESTS)
if HAVE_NACRE
check_PROGRAMS += test_repl_app test_history
endif
if HOST_WINDOWS
check_PROGRAMS += test_win_conpty
endif

test_win_conpty_SOURCES = test_win_conpty.c

test_sf_kind_SOURCES = test_sf_kind.c
test_sf_kind_CPPFLAGS = \
    -I$(top_srcdir)/include \
    -I$(top_srcdir)/src \
    -I$(top_builddir)/src \
    $(GC_CFLAGS) \
    $(PCRE2_CFLAGS)
test_sf_kind_LDADD = \
    $(top_builddir)/src/libditty.a \
    $(GC_LIBS) \
    $(PCRE2_LIBS)

# file_utils.c is compiled into this binary directly (like test_addr_cache's
# addr_cache.c): the test exercises the real resolver, not a stale copy in
# libditty.a that an incremental tests-only build would not relink.
test_file_utils_SOURCES = test_file_utils.c ../src/file_utils.c
test_file_utils_CPPFLAGS = \
    -I$(top_srcdir)/include \
    -I$(top_srcdir)/src \
    -I$(top_builddir)/src \
    $(GC_CFLAGS) \
    $(PCRE2_CFLAGS)
test_file_utils_LDADD = \
    $(GC_LIBS) \
    $(PCRE2_LIBS)

test_utf16_SOURCES = test_utf16.c
test_utf16_CPPFLAGS = \
    -I$(top_srcdir)/include \
    -I$(top_srcdir)/src \
    -I$(top_builddir)/src \
    $(GC_CFLAGS) \
    $(PCRE2_CFLAGS)
test_utf16_LDADD = \
    $(top_builddir)/src/libditty.a \
    $(GC_LIBS) \
    $(PCRE2_LIBS)

test_utf8_SOURCES = test_utf8.c
test_utf8_CPPFLAGS = \
    -I$(top_srcdir)/include \
    -I$(top_srcdir)/src \
    -I$(top_builddir)/src \
    $(GC_CFLAGS) \
    $(PCRE2_CFLAGS)
test_utf8_LDADD = \
    $(top_builddir)/src/libditty.a \
    $(GC_LIBS) \
    $(PCRE2_LIBS)

test_interpreters_SOURCES = test_interpreters.c
test_interpreters_CPPFLAGS = \
    -I$(top_srcdir)/include \
    -I$(top_srcdir)/src \
    -I$(top_builddir)/src \
    $(GC_CFLAGS) \
    $(PCRE2_CFLAGS)
test_interpreters_LDADD = \
    $(top_builddir)/src/libditty.a \
    $(GC_LIBS) \
    $(PCRE2_LIBS)

test_eval_machine_SOURCES = test_eval_machine.c
test_eval_machine_CPPFLAGS = \
    -I$(top_srcdir)/include \
    -I$(top_srcdir)/src \
    -I$(top_builddir)/src \
    $(GC_CFLAGS) \
    $(PCRE2_CFLAGS)
test_eval_machine_LDADD = \
    $(top_builddir)/src/libditty.a \
    $(GC_LIBS) \
    $(PCRE2_LIBS)

test_async_fibers_SOURCES = test_async_fibers.c
test_async_fibers_CPPFLAGS = \
    -I$(top_srcdir)/include \
    -I$(top_srcdir)/src \
    -I$(top_builddir)/src \
    -DDITTY_TEST_SRCDIR=\"$(abs_top_srcdir)\" \
    $(GC_CFLAGS) \
    $(PCRE2_CFLAGS)
test_async_fibers_LDADD = \
    $(top_builddir)/src/libditty.a \
    $(GC_LIBS) \
    $(PCRE2_LIBS)

test_async_io_SOURCES = test_async_io.c
test_async_io_CPPFLAGS = \
    -I$(top_srcdir)/include \
    -I$(top_srcdir)/src \
    -I$(top_builddir)/src \
    -I$(top_builddir) \
    -DHAVE_CONFIG_H \
    -DDITTY_TEST_SRCDIR=\"$(abs_top_srcdir)\" \
    $(GC_CFLAGS) \
    $(PCRE2_CFLAGS) \
    $(TLS_CFLAGS)
test_async_io_LDADD = \
    $(top_builddir)/src/libditty.a \
    $(GC_LIBS) \
    $(PCRE2_LIBS) \
    $(TLS_LIBS)

test_modules_SOURCES = test_modules.c
test_modules_CPPFLAGS = \
    -I$(top_srcdir)/include \
    -I$(top_srcdir)/src \
    -I$(top_builddir)/src \
    -DDITTY_TEST_SRCDIR=\"$(abs_top_srcdir)\" \
    $(GC_CFLAGS) \
    $(PCRE2_CFLAGS)
test_modules_LDADD = \
    $(top_builddir)/src/libditty.a \
    $(GC_LIBS) \
    $(PCRE2_LIBS) \
    $(TLS_LIBS)

# DNS address cache: the clock is the fake (this binary links fake_clock.c
# INSTEAD of src/ditty_clock.c), so expiry is moved through, not waited out.
test_addr_cache_SOURCES = test_addr_cache.c fake_clock.c ../src/addr_cache.c
test_addr_cache_CPPFLAGS = \
    -I$(top_srcdir)/include \
    -I$(top_srcdir)/src \
    $(GC_CFLAGS) \
    $(PCRE2_CFLAGS)

test_net_SOURCES = test_net.c
test_net_CPPFLAGS = \
    -I$(top_srcdir)/include \
    -I$(top_srcdir)/src \
    -I$(top_builddir)/src \
    -I$(top_builddir) \
    -DHAVE_CONFIG_H \
    -DDITTY_TEST_SRCDIR=\"$(abs_top_srcdir)\" \
    $(GC_CFLAGS) \
    $(PCRE2_CFLAGS) \
    $(TLS_CFLAGS)
test_net_LDADD = \
    $(top_builddir)/src/libditty.a \
    $(GC_LIBS) \
    $(PCRE2_LIBS) \
    $(TLS_LIBS)

test_http_SOURCES = test_http.c
test_http_CPPFLAGS = \
    -I$(top_srcdir)/include \
    -I$(top_srcdir)/src \
    -I$(top_builddir)/src \
    -I$(top_builddir) \
    -DHAVE_CONFIG_H \
    -DDITTY_TEST_SRCDIR=\"$(abs_top_srcdir)\" \
    $(GC_CFLAGS) \
    $(PCRE2_CFLAGS) \
    $(TLS_CFLAGS)
test_http_LDADD = \
    $(top_builddir)/src/libditty.a \
    $(GC_LIBS) \
    $(PCRE2_LIBS) \
    $(TLS_LIBS)

test_http_lisp_SOURCES = test_http_lisp.c
test_http_lisp_CPPFLAGS = $(test_http_CPPFLAGS)
test_http_lisp_LDADD = $(test_http_LDADD)

# HTTP stack: ported unit tests and the defect regressions.
HTTP_UNIT_TESTS = test_http_url test_http_idna test_http_addr_policy
check_PROGRAMS += $(HTTP_UNIT_TESTS) test_http_regress

test_http_url_SOURCES = test_http_url.c
test_http_url_CPPFLAGS = $(test_http_CPPFLAGS)
test_http_url_LDADD = $(test_http_LDADD)

test_http_idna_SOURCES = test_http_idna.c
test_http_idna_CPPFLAGS = $(test_http_CPPFLAGS)
test_http_idna_LDADD = $(test_http_LDADD)

test_http_addr_policy_SOURCES = test_http_addr_policy.c
test_http_addr_policy_CPPFLAGS = $(test_http_CPPFLAGS)
test_http_addr_policy_LDADD = $(test_http_LDADD)

test_http_regress_SOURCES = test_http_regress.c
test_http_regress_CPPFLAGS = $(test_http_CPPFLAGS)
test_http_regress_LDADD = $(test_http_LDADD)

$(test_http_url_OBJECTS) $(test_http_idna_OBJECTS) \
$(test_http_addr_policy_OBJECTS) $(test_http_regress_OBJECTS): $(top_builddir)/src/ditty_version.h

# Flare unit tests
AM_FLARE_CPPFLAGS = \
    -I$(top_srcdir)/include \
    -I$(top_srcdir)/src \
    -I$(top_builddir)/src \
    $(GC_CFLAGS) \
    $(PCRE2_CFLAGS)

AM_FLARE_LDADD = \
    $(top_builddir)/src/libditty.a \
    $(GC_LIBS) \
    $(PCRE2_LIBS)

test_token_type_SOURCES = test_token_type.c
test_token_type_CPPFLAGS = $(AM_FLARE_CPPFLAGS)
test_token_type_LDADD = $(AM_FLARE_LDADD)

test_color_SOURCES = test_color.c
test_color_CPPFLAGS = $(AM_FLARE_CPPFLAGS)
test_color_LDADD = $(AM_FLARE_LDADD)

test_style_SOURCES = test_style.c
test_style_CPPFLAGS = $(AM_FLARE_CPPFLAGS)
test_style_LDADD = $(AM_FLARE_LDADD)

test_flare_SOURCES = test_flare.c
test_flare_CPPFLAGS = $(AM_FLARE_CPPFLAGS)
test_flare_LDADD = $(AM_FLARE_LDADD)

test_flare_terminal_style_SOURCES = test_flare_terminal_style.c
test_flare_terminal_style_CPPFLAGS = $(AM_FLARE_CPPFLAGS)
test_flare_terminal_style_LDADD = $(AM_FLARE_LDADD)

test_flare_lexer_ditty_classifier_SOURCES = test_flare_lexer_ditty_classifier.c
test_flare_lexer_ditty_classifier_CPPFLAGS = $(AM_FLARE_CPPFLAGS)
test_flare_lexer_ditty_classifier_LDADD = $(AM_FLARE_LDADD)

test_flare_lexer_ditty_SOURCES = test_flare_lexer_ditty.c
test_flare_lexer_ditty_CPPFLAGS = $(AM_FLARE_CPPFLAGS)
test_flare_lexer_ditty_LDADD = $(AM_FLARE_LDADD)

test_flare_lexer_commonmark_SOURCES = test_flare_lexer_commonmark.c
test_flare_lexer_commonmark_CPPFLAGS = $(AM_FLARE_CPPFLAGS)
test_flare_lexer_commonmark_LDADD = $(AM_FLARE_LDADD)

test_highlight_sequence_SOURCES = test_highlight_sequence.c
test_highlight_sequence_CPPFLAGS = $(AM_FLARE_CPPFLAGS)
test_highlight_sequence_LDADD = $(AM_FLARE_LDADD)

test_repl_completeness_SOURCES = test_repl_completeness.c
test_repl_completeness_CPPFLAGS = \
    -I$(top_srcdir)/include \
    -I$(top_srcdir)/src \
    -I$(top_builddir)/src \
    $(GC_CFLAGS) \
    $(PCRE2_CFLAGS)
test_repl_completeness_LDADD = \
    $(top_builddir)/src/libditty.a \
    $(GC_LIBS) \
    $(PCRE2_LIBS)

test_auto_indent_SOURCES = test_auto_indent.c
test_auto_indent_CPPFLAGS = \
    -I$(top_srcdir)/include \
    -I$(top_srcdir)/src \
    -I$(top_builddir)/src \
    $(GC_CFLAGS) \
    $(PCRE2_CFLAGS)
test_auto_indent_LDADD = \
    $(top_builddir)/src/libditty.a \
    $(GC_LIBS) \
    $(PCRE2_LIBS)

test_history_SOURCES = test_history.c ../cli/history.c
test_history_CPPFLAGS = \
    -I$(top_srcdir)/include \
    -I$(top_srcdir)/src \
    -I$(top_builddir)/src \
    -I$(top_srcdir)/cli \
    $(GC_CFLAGS) \
    $(PCRE2_CFLAGS) \
    $(NACRE_CFLAGS)
test_history_LDADD = \
    $(top_builddir)/src/libditty.a \
    $(GC_LIBS) \
    $(PCRE2_LIBS) \
    $(NACRE_LIBS)

test_repl_app_SOURCES = test_repl_app.c ../cli/repl_app.c
test_repl_app_CPPFLAGS = \
    -I$(top_srcdir)/include \
    -I$(top_srcdir)/src \
    -I$(top_builddir)/src \
    -I$(top_srcdir)/cli \
    $(GC_CFLAGS) \
    $(PCRE2_CFLAGS) \
    $(NACRE_CFLAGS)
test_repl_app_LDADD = \
    $(top_builddir)/src/libditty.a \
    $(GC_LIBS) \
    $(PCRE2_LIBS) \
    $(NACRE_LIBS)

# Force ditty_version.h to exist before test objects compile
$(test_sf_kind_OBJECTS): $(top_builddir)/src/ditty_version.h
$(test_repl_completeness_OBJECTS): $(top_builddir)/src/ditty_version.h
$(test_auto_indent_OBJECTS): $(top_builddir)/src/ditty_version.h
$(test_file_utils_OBJECTS): $(top_builddir)/src/ditty_version.h
$(test_utf16_OBJECTS): $(top_builddir)/src/ditty_version.h
$(test_utf8_OBJECTS): $(top_builddir)/src/ditty_version.h
$(test_interpreters_OBJECTS): $(top_builddir)/src/ditty_version.h
$(test_eval_machine_OBJECTS): $(top_builddir)/src/ditty_version.h
$(test_async_fibers_OBJECTS): $(top_builddir)/src/ditty_version.h
$(test_async_io_OBJECTS): $(top_builddir)/src/ditty_version.h
$(test_modules_OBJECTS): $(top_builddir)/src/ditty_version.h
$(test_net_OBJECTS): $(top_builddir)/src/ditty_version.h
$(test_http_OBJECTS): $(top_builddir)/src/ditty_version.h
$(test_history_OBJECTS): $(top_builddir)/src/ditty_version.h
if HAVE_NACRE
$(test_repl_app_OBJECTS): $(top_builddir)/src/ditty_version.h
endif
$(FLARE_TESTS_OBJECTS): $(top_builddir)/src/ditty_version.h

NACRE_TESTS =
if HAVE_NACRE
NACRE_TESTS += test_repl_app test_history
endif

# Lisp script tests
TESTS = \
    basic/alists.lisp \
    basic/async_promises.lisp \
    basic/async_io.lisp \
    basic/apply.lisp \
    basic/assert_error.lisp \
    basic/and_or_list.lisp \
    basic/bitwise.lisp \
    basic/bytevectors.lisp \
    basic/characters.lisp \
    basic/define_shorthand.lisp \
    basic/dns.lisp \
    basic/http.lisp \
    basic/net.lisp \
    basic/error-types.lisp \
    basic/exit.lisp \
    basic/filesystem.lisp \
    basic/floor_modulo.lisp \
    basic/format.lisp \
    basic/hash_tables.lisp \
    basic/integer_ops.lisp \
    basic/integers.lisp \
    basic/json.lisp \
    basic/keywords.lisp \
    basic/length.lisp \
    basic/list_cxr.lisp \
    basic/list_reverse.lisp \
    basic/make_string.lisp \
    basic/math.lisp \
    basic/named_let.lisp \
    basic/number_literals.lisp \
    basic/optional_defaults.lisp \
    basic/path_expansion.lisp \
    basic/path_functions.lisp \
    basic/printing.lisp \
    basic/read_from_string.lisp \
    basic/recursion.lisp \
    basic/string-index.lisp \
    basic/string_escapes.lisp \
    basic/string_number_conversion.lisp \
    basic/string_ports.lisp \
    basic/strings.lisp \
    basic/symbols.lisp \
    basic/packages.lisp \
    basic/vectors.lisp \
    basic/utf8_display_width.lisp \
    basic/stdlib.lisp \
    basic/terminal_sleep.lisp \
    basic/terminal_primitives.lisp \
    basic/terminal_read_byte.lisp \
    basic/terminal_write.lisp \
    basic/terminal_events.lisp \
    basic/terminal_loop.lisp \
    basic/terminal_modes.lisp \
    basic/terminal_query.lisp \
    basic/terminal_utf8.lisp \
    advanced/async_fibers.lisp \
    advanced/collection_iteration.lisp \
    advanced/cond_case.lisp \
    advanced/condition-system.lisp \
    advanced/do_loop.lisp \
    advanced/docstrings.lisp \
    advanced/equality.lisp \
    advanced/eval_machine.lisp \
    advanced/file_io.lisp \
    advanced/let_star.lisp \
    advanced/lisp-fmt.lisp \
    advanced/load.lisp \
    advanced/macro_hygiene.lisp \
    advanced/package_namespaces.lisp \
    advanced/macros.lisp \
    advanced/named_functions.lisp \
    advanced/optional-parameters.lisp \
    advanced/progn.lisp \
    advanced/quasiquote.lisp \
    advanced/regex.lisp \
    advanced/require_provide.lisp \
    advanced/introspection.lisp \
    advanced/tail_recursion.lisp \
    advanced/utf8.lisp \
    advanced/load_path.lisp \
    regression/colon_symbol.lisp \
    regression/cond_case_multi_expr.lisp \
    regression/condition_case_tail_call.lisp \
    regression/condition_case_unwind.lisp \
    regression/integer_precision.lisp \
    regression/list_ref_type_check.lisp \
    regression/multiline_parsing.lisp \
    regression/nested-unknown-hash-syntax.lisp \
    regression/tail_call_unwrap.lisp \
    regression/unwind_protect_tail_call.lisp \
    test_sf_kind \
    test_repl_completeness \
    test_auto_indent \
    test_file_utils \
    test_utf16 \
    test_utf8 \
    test_interpreters \
    test_eval_machine \
    test_async_fibers \
    test_async_io \
    test_modules \
    test_addr_cache \
    test_net \
    test_http \
    test_http_lisp \
    $(HTTP_UNIT_TESTS) \
    test_http_regress \
    $(FLARE_TESTS) \
    $(NACRE_TESTS)
if HOST_WINDOWS
TESTS += test_win_conpty.sh
endif

TEST_EXTENSIONS = .lisp
LISP_LOG_COMPILER = $(srcdir)/run-test.sh

AM_TESTS_ENVIRONMENT = \
    DITTY_BIN="$(abs_top_builddir)/cli/ditty"; \
    DITTY_TOP_SRC="$(abs_top_srcdir)"; \
    export DITTY_BIN DITTY_TOP_SRC;

# Shell tests
TESTS += regression/test_caught_error_suppress_print.sh
TESTS += regression/async_tty_pipe.sh
TESTS += regression/terminal_utf8_pipe.sh
TESTS += regression/terminal_output_pipe.sh
TESTS += regression/script_stray_paren.sh

EXTRA_DIST = \
    run-test.sh \
    test_sf_kind.c \
    test_repl_completeness.c \
    test_auto_indent.c \
    test_file_utils.c \
    test_utf16.c \
    test_utf8.c \
    test_interpreters.c \
    test_eval_machine.c \
    test_async_fibers.c \
    test_async_io.c \
    test_modules.c \
    test_addr_cache.c \
    test_net.c \
    fake_clock.c \
    fake_clock.h \
    test_http.c \
    test_http_lisp.c \
    test_http_url.c \
    test_http_idna.c \
    test_http_addr_policy.c \
    test_http_regress.c \
    test_repl_app.c \
    flare_testkit.h \
    test-helpers.lisp \
    basic/alists.lisp \
    basic/async_io.lisp \
    basic/apply.lisp \
    basic/assert_error.lisp \
    basic/and_or_list.lisp \
    basic/bitwise.lisp \
    basic/bytevectors.lisp \
    basic/characters.lisp \
    basic/define_shorthand.lisp \
    basic/dns.lisp \
    basic/http.lisp \
    basic/net.lisp \
    basic/error-types.lisp \
    basic/exit.lisp \
    basic/filesystem.lisp \
    basic/floor_modulo.lisp \
    basic/format.lisp \
    basic/hash_tables.lisp \
    basic/integer_ops.lisp \
    basic/integers.lisp \
    basic/json.lisp \
    basic/keywords.lisp \
    basic/length.lisp \
    basic/list_cxr.lisp \
    basic/list_reverse.lisp \
    basic/make_string.lisp \
    basic/math.lisp \
    basic/named_let.lisp \
    basic/number_literals.lisp \
    basic/optional_defaults.lisp \
    basic/path_expansion.lisp \
    basic/path_functions.lisp \
    basic/printing.lisp \
    basic/read_from_string.lisp \
    basic/recursion.lisp \
    basic/string-index.lisp \
    basic/string_escapes.lisp \
    basic/string_number_conversion.lisp \
    basic/string_ports.lisp \
    basic/strings.lisp \
    basic/symbols.lisp \
    basic/packages.lisp \
    basic/vectors.lisp \
    basic/utf8_display_width.lisp \
    basic/stdlib.lisp \
    basic/terminal_sleep.lisp \
    basic/terminal_primitives.lisp \
    basic/terminal_read_byte.lisp \
    basic/terminal_write.lisp \
    basic/terminal_events.lisp \
    basic/terminal_loop.lisp \
    basic/terminal_modes.lisp \
    basic/terminal_query.lisp \
    basic/terminal_utf8.lisp \
    advanced/async_fibers.lisp \
    advanced/collection_iteration.lisp \
    advanced/cond_case.lisp \
    advanced/condition-system.lisp \
    advanced/do_loop.lisp \
    advanced/docstrings.lisp \
    advanced/equality.lisp \
    advanced/eval_machine.lisp \
    advanced/file_io.lisp \
    advanced/let_star.lisp \
    advanced/lisp-fmt.lisp \
    advanced/load.lisp \
    advanced/macro_hygiene.lisp \
    advanced/package_namespaces.lisp \
    advanced/macros.lisp \
    advanced/named_functions.lisp \
    advanced/optional-parameters.lisp \
    advanced/progn.lisp \
    advanced/quasiquote.lisp \
    advanced/regex.lisp \
    advanced/require_provide.lisp \
    advanced/introspection.lisp \
    advanced/tail_recursion.lisp \
    advanced/utf8.lisp \
    advanced/load_path.lisp \
    regression/colon_symbol.lisp \
    regression/cond_case_multi_expr.lisp \
    regression/condition_case_tail_call.lisp \
    regression/condition_case_unwind.lisp \
    regression/integer_precision.lisp \
    regression/list_ref_type_check.lisp \
    regression/multiline_parsing.lisp \
    regression/nested-unknown-hash-syntax.lisp \
    regression/tail_call_unwrap.lisp \
    regression/unwind_protect_tail_call.lisp \
    regression/test_caught_error_suppress_print.sh \
    regression/async_tty_pipe.sh \
    regression/terminal_utf8_pipe.sh \
    regression/terminal_output_pipe.sh \
    regression/script_stray_paren.sh \
    regression/caught_error_suppress_print.lisp \
    bench/fib.lisp \
    bench/loop.lisp \
    bench/signal.lisp \
    bench/run.sh \
    fixtures/app_lib/app-helper.lisp \
    fixtures/extra_lib/extra-lib.lisp \
    fixtures/async_tty.lisp \
    fixtures/terminal_keys.lisp \
    fixtures/terminal_session.lisp \
    fixtures/terminal_write.lisp \
    fixtures/terminal_write_large.lisp \
    fixtures/win_conpty_app.lisp \
    fixtures/http_test_cert.pem \
    fixtures/http_test_key.pem \
    test_win_conpty.c \
    test_win_conpty.sh
