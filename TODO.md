# Ditty TODO

## Standard Library / Ergonomics

### Everyday names missing from the core surface

**Status:** OPEN — hit while writing a small concurrent HTTP downloader;
each failure was `unbound-variable`.

A Scheme/CL-familiar surface misses forms that scripts reach for first:

- `begin` is unbound — only `progn` exists.
- `newline` is unbound — only `terpri` exists.
- `for-each` is unbound — side-effecting loops have to abuse `map`.
- `flush-output` / `flush` does not exist at all (see the HTTP / Async
  section for why that matters).

```lisp
(begin (princ "x") (terpri))   ; Undefined symbol: begin
(for-each princ '(1 2 3))      ; Undefined symbol: for-each
```

**Fix:** add small aliases/macros in the stdlib seed (`begin` → `progn`,
`newline` → `terpri`, `for-each` as a real builtin or macro), and document
the omissions if any stay intentional.

**Tests:** a small `tests/basic/` file for each alias plus doc entries in
`docstrings/`.

### `format` has only `~A ~S ~% ~~`

**Status:** OPEN — a downloader script had to hand-roll fixed-decimal
formatting because `~F`/`~D`, width/padding and argument reordering are
unsupported.

```lisp
(format nil "~D" 42)             ; prints `~D` literally
(format nil "~6,2F" 1.5)         ; prints `~6,2F` literally
```

**Fix:** add numeric directives (at least `~D`, `~F`, `~X`) and width/pad
modifiers, or document the deliberately tiny directive set prominently.

**Tests:** extend the format tests with directives, widths, padding and
bad-directive handling.

## HTTP / Async

### The Lisp HTTP stream API has no non-blocking step

**Status:** OPEN — `net:wait` multiplexes stream sockets, but advancing a
ready stream (`http:response` / `http:read`) still drives the request
internally until the next event or timeout. A server that accepts a
connection and stalls before sending response headers holds the whole
cooperative loop until its inactivity timeout.

A script can work around this with one state machine per `http:open`
stream parked in `net:wait`, but header stalls still serialize the loop.
Fully non-blocking variants need a step/ready split on the Lisp side (the
C seam `http_request_step/source/wait_ms` already has the shape).

**Fix:** expose a non-blocking `http:step` (or make `http:read` return
`timeout` like `net:read` with `:timeout 0`) so a scheduler can step one
event without blocking, and/or land a Lisp fiber scheduler that awaits
over `LispHandlePoll`.

**Tests:** a loopback server that accepts connections and delays response
heads; with N streams open, one stalled head must not delay the others.

### No Lisp-level stdout flush

**Status:** OPEN — `princ`/`format #t` go through stdio, buffered when
stdout is not a line-buffered terminal, and there is no builtin to flush
the sink. A script drawing a live progress line has to use `tty:write`
(which flushes stdio before writing) and silently degrades when the tty
module is absent.

**Fix:** add a `flush-output` builtin (default stdout, optionally an output
stream/port) backed by `fflush`, and make it part of the output-sink contract
so embeddings can flush their own sinks.

**Tests:** write without a newline to a pipe, flush, and assert the bytes
arrive before exit.

## Terminal / Docs

### `tty:size` docstring says `(cols . rows)`, returns `(rows . cols)`

**Status:** OPEN — `docstrings/tty.md` and the implementation in
`src/builtins_tty.c` both use `(rows . cols)`, while the module export
docstring registered in `lisp_register_tty()` says `"Return (cols . rows)
of the terminal."`; callers reading `(documentation 'tty:size)` get the
wrong order.

**Fix:** change the export registration string to `(rows . cols)` and keep
the docstrings consistent.

**Tests:** documentation check in the terminal tests asserting the
docstring matches the returned cons layout.

### `fs:open` docs omit binary modes

**Status:** OPEN — `docstrings/fs.md` lists only `"r"`, `"w"`, `"a"`, while
`write-bytes`/`read-bytes` examples pass `"wb"`/`"rb"`. The mode is
accepted, but the documentation never says `b` is valid or what it changes
on POSIX/Windows.

**Fix:** document `"rb"`/`"wb"` (or say the `b` suffix is accepted and
ignored on POSIX) in `fs:open`.

**Tests:** cover `"wb"`/`"rb"` round-tripping binary bytes in the filesystem
tests.
