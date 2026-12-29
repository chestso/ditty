# Ditty TODO

## Embedding

### `flare_highlight()` breaks the host's interpreter

**Status:** FIXED — `flare_highlight()` now uses a private interpreter created
with `lisp_new()` and frees only that one (originally guarded with
`lisp_is_initialized()`).

`flare_highlight()` (`src/flare_highlight.c`) calls `lisp_init()` to classify
symbols and `lisp_cleanup()` when it is done, even when the host already had an
interpreter. The cleanup drops that shared interpreter. The next `lisp_init()`
builds a new symbol table, so the host's `Environment *` no longer matches the
symbols the reader produces.

```c
Environment *env = lisp_init();
lisp_try_eval_string("(define (f) 1)", env, &out);
flare_highlight("(a)", 3, NULL, NULL);
flare_highlight("(a)", 3, NULL, NULL);
lisp_try_eval_string("(f)", env, &out); /* Undefined symbol: f */
```

The host's function still works after one call and fails after the second.

**Fix:** never clean up an interpreter the call did not create.

**Tests:** `tests/test_highlight_sequence.c`
(`test_flare_highlight_preserves_host_interpreter`).

## Strings

### UTF-8 helpers read past a truncated sequence

**Status:** FIXED — `utf8_char_bytes()` scans continuation bytes and stops at
the terminating NUL or first non-continuation byte; `utf8_get_codepoint()`,
`utf8_char_at()` and `utf8_next_char()` use the same bounds.

The helpers in `src/utf8.c` trust the length the lead byte claims and do not
check the continuation bytes. A string that ends partway through a sequence, such
as the bytes `F0 00`, is read past its end. AddressSanitizer reports this in
`utf8_strlen`, `utf8_char_at`, `utf8_byte_offset`, `utf8_grapheme_byte_offset`,
`utf8_grapheme_bytes`, `utf8_get_codepoint` and `utf8_display_width`.
`utf8_validate` is safe.

Lisp can reach it: `read-file-raw` returns a file's bytes unchecked, and
`length` calls `utf8_strlen`. Fix this before any network data reaches a Lisp
string.

**Fix:** stop at the first byte that is not a continuation byte, including the
terminating NUL.

**Tests:** `tests/test_utf8.c` — truncated 2, 3 and 4-byte sequences in
exactly sized buffers, run under ASan.

## Libraries

### `require` accepts `../` in a library name

**Status:** FIXED — `file_resolve_library()` and
`file_resolve_library_in_dirs()` accept bare names only.

`try_library_in_dir()` (`src/file_utils.c`) joins the name to each search
directory without checking it, so a name can leave the load path.

```lisp
(set! *load-path* (list "/app/lib"))
(require "../secret")   ; evaluates /app/secret.lisp
```

The file runs before `require` checks that it provided the feature, so the
"did not call provide" error comes too late.

**Fix:** accept bare names only: no path separators and no `..`.

**Tests:** `tests/test_file_utils.c` (refused names) and
`tests/advanced/require_provide.lisp` (a refused name whose file must not run).

## Macros

### Nested backquote has no levels

**Status:** FIXED — `eval_quasiquote()` tracks nesting level: nested quasiquote
adds one, unquote removes one, evaluation happens only at level zero; inner
unquote and unquote-splicing forms are preserved.

`eval_quasiquote()` (`src/eval.c`) evaluates every unquote it meets, including
those that belong to an inner backquote. Macros that write macros fail.

```lisp
(defmacro mk (name) `(defmacro ,name (x) `(list ,x ,,name)))
(mk zz)                 ; Undefined symbol: x
```

**Fix:** each backquote adds a level, each unquote removes one, and evaluation
happens only at level zero.

**Tests:** `tests/advanced/quasiquote.lisp` — the macro above, nested unquotes,
and unquote-splicing at both levels.

## Special Forms

### `case` evaluates its values and cannot match symbols

**Status:** FIXED. **Decided:** values are literal, as in Scheme and Common Lisp.
`eval_case()` no longer evaluates values, matches symbols, keywords, characters,
numbers, strings and booleans, and signals `program-error` on a list value.

`eval_case()` (`src/eval.c`) has two faults:

- It evaluates each value, so `((b) ...)` reads the variable `b`.
- It compares with a local `objects_equal()` that handles only numbers, strings,
  booleans and `nil`. Symbols, keywords and characters never match, so `else`
  runs. The docstring's own character example fails.

```lisp
(case 'b ((b) 1) (else 2))      ; Undefined symbol: b, should be 1
(case :b ((:b) 1) (else 2))     ; 2, should be 1
(case #\b ((#\b) 1) (else 2))   ; 2, should be 1
```

**Fix:** do not evaluate the values. Compare symbols and keywords by identity and
characters by value. Numbers and strings keep matching by value, so
`docstrings/special-forms.md` must stop promising `eq?` semantics. Regenerate
`BUILTIN_REFERENCE.md` afterwards.

Also signal `program-error` for a value that is a non-empty list. `'b` reads as
`(quote b)`, which can never match and would otherwise fall to `else` silently.

**Tests:** `tests/advanced/cond_case.lisp` — one case per type, a symbol value
that names no variable, and the error for a quoted value. Documentation updated
in `docstrings/special-forms.md` and `BUILTIN_REFERENCE.md`.

## Error Handling

### unwind-protect + tail-call optimization

**Status:** FIXED — cleanups run on the way out, innermost first, once.

`unwind-protect` installs an `EvalFrame`; a signal raised in its body
longjmps to that frame, `frame_unwind()` restores the call-stack depth, the
cleanup forms run, and the original error object is re-raised. The pending
error travels in a local (not a global), so a cleanup that raises and catches
its own error cannot clobber it; a cleanup that raises replaces the pending
error. See `src/eval.c` (`eval_unwind_protect`) and `src/condition.c`.

**Tests:** `tests/regression/unwind_protect_tail_call.lisp` (8 cases) and
`tests/regression/condition_case_unwind.lisp`.

### condition-case resumes at the failing call, not at the handler

**Status:** FIXED in `eae2a6a` — signaling is a non-local exit.

`condition-case` installs an `EvalFrame`; `lisp_raise()` longjmps to it, the
frame is popped, the handler is matched, and the handler body runs in a child
environment with the error bound to VAR. Nothing between the signal and the
handler resumes: the rest of the body, the rest of the failing call, and every
frame in between are abandoned. A handler that raises propagates to an outer
handler instead of recursing into its own.

```lisp
(defun boom () (error "x"))

(condition-case e (progn (boom) 'more) (error 'caught))          ; => caught
(condition-case e (if (boom) 'yes 'no) (error 'caught))          ; => caught
(condition-case e (list (boom)) (error 'caught))                 ; => caught
(condition-case e (let ((r (boom))) (error? r)) (error 'caught)) ; => caught
```

Error objects are data: returning one from a handler, `car`, `apply`, `eval`
or a `map` callback does not re-signal it. `(signal ERR)` re-raises one.

The `error?` checks in `lisp/terminal.lisp`'s event loop are gone; the loop's
outer `condition-case` catches and returns the error object.

**Tests:** `tests/regression/condition_case_unwind.lisp`,
`tests/regression/test_caught_error_suppress_print.sh`,
`tests/advanced/condition-system.lisp`.

## Reader

### Hex escapes in string literals

**Status:** FIXED — strict escape set with `\xHH`, `\uXXXX`, `\UXXXXXXXX`.

`read_string()` in `src/reader.c` accepts `\a \b \t \n \v \f \r \e \\ \"`,
1–3 octal digits (`\033` keeps working), and fixed-width hex escapes:
`\xHH` (2 digits), `\uXXXX` (4), `\UXXXXXXXX` (8). All numeric escapes
denote Unicode codepoints encoded as UTF-8, so the reader always
produces valid UTF-8 strings (octal `\377` no longer emits a raw byte).
Hex escapes are fixed-width — `"\x41bc"` reads as `"Abc"` — unlike the
greedy `#\x` character literals, because inside a string there is no
delimiter.

Unknown escapes are no longer silently read as text: they signal
`reader-error`, as do malformed hex escapes, surrogates (U+D800–U+DFFF)
and codepoints above U+10FFFF. Input ending mid-escape returns
`unclosed-input`, so the REPL continues the line. This also fixed an
out-of-bounds read when a string ended in a lone backslash at end of
input. The escape set is documented in `LANGUAGE_GUIDE.md`
(String Escapes).

**Tests:** `tests/basic/string_escapes.lisp` and
`tests/test_repl_completeness.c` (trailing backslash, truncated hex,
malformed escapes, fixed width).
