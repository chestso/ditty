# Async I/O

The `async-io` library (`lisp/async-io.lisp`, loaded with
`(require 'async-io)`) wraps the blocking `http`, `net` and `tty` module
operations as fiber-blocking functions. Each wrapper accepts the same
arguments and keyword options as its blocking counterpart and returns the
same values or signals the same errors. Instead of blocking the thread, a
wrapper steps the underlying handle with a zero-timeout operation and, when
that returns `'timeout`, suspends only the calling fiber through `await`
until the handle is ready again.

## `async-io` library

The library requires `async` and lives in its own `async-io` package. It
loads with no host grants; each wrapper checks lazily that its module was
granted and signals `program-error` naming the missing module otherwise.

```lisp
(require 'async)
(require 'async-io)
(use-package 'async)
(use-package 'async-io)

(run
  (lambda ()
    (let ((s (http:open "http://example.com/")))
      (unwind-protect
          (let ((head (http-response s)))
            (do ((chunk (http-read s) (http-read s))
                 (n 0 (+ n (string-length chunk))))
                ((null? chunk) (list (alist-get 'status head) n))))
        (http:close s)))))
```

Wrappers are ordinary functions: they return values, not promises. Use
`spawn`/`join`/`await`/`with-timeout` to run several of them concurrently.
Raw module builtins keep working unchanged: `http:read`, `http:request :async
#t` + `http:step`, `net:connect :async #t`, `net:wait` and `tty:wait` do not
suspend fibers.

### Exports and timeout behavior

| Wrapper           | Underlying op                                                      | Returns                                                   | `:timeout` default                                        | `:timeout 0`                                                          | Handle ownership                                                                                                                         |
| ----------------- | ------------------------------------------------------------------ | --------------------------------------------------------- | --------------------------------------------------------- | --------------------------------------------------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------- |
| `http-request`    | `http:request :async #t` + `http:step`                             | result alist                                              | none (waits; request inactivity timeout applies)          | engine inactivity budget disabled (not a single-step mode)            | owns the request handle; always closes it (success, error, timeout, cancel, exit)                                                        |
| `http-response`   | `http:response` steps                                              | head alist or `'timeout`                                  | none (waits for head; request inactivity timeout applies) | one step, `'timeout` if not ready, never suspends                     | none (caller's stream)                                                                                                                   |
| `http-read`       | `http:read` steps                                                  | chunk (string or bytevector), `nil` at EOF, or `'timeout` | none (same)                                               | same                                                                  | none                                                                                                                                     |
| `net-connect`     | `net:connect :async #t` + `net:step`                               | connection handle                                         | 30000                                                     | blocking one-step connect: handle or exact error, closes on failure   | owns the new handle; closes unless it returns successfully                                                                               |
| `net-read`        | `net:read` steps                                                   | bytevector, `nil` at EOF, or `'timeout`                   | 30000                                                     | one step, `'timeout`                                                  | none                                                                                                                                     |
| `net-read-line`   | `net:read-line` steps                                              | string, `nil` at EOF, or `'timeout`                       | 30000                                                     | one step, `'timeout`                                                  | none                                                                                                                                     |
| `net-start-tls`   | connect finish + `net:start-tls :async #t` + `net:step`            | connection handle                                         | 30000                                                     | blocking one-step handshake: handle or exact error, closes on failure | closes on handshake failure/timeout/cancel; keeps on success and on pre-handshake errors                                                 |
| `net-write`       | `net:write-step` steps                                             | integer bytes written                                     | 30000                                                     | blocking single attempt: byte count or close + `:timeout`             | closes on timeout/socket error; closes on cancel/with-timeout/exit while pending; keeps tombstone on latched connect errors/`net:cancel` |
| `tty-read-byte`   | `tty:input-available?` + `tty:read-byte-timeout 0` + `:input` wait | byte integer, or `nil` at EOF                             | none (use `with-timeout`)                                 | —                                                                     | none                                                                                                                                     |
| `tty-wait-resize` | `tty:resized?` + `:resize` wait                                    | `#t`                                                      | none (use `with-timeout`)                                 | —                                                                     | none                                                                                                                                     |

Options are passed through verbatim; the wrapper appends its own override
(`:timeout 0`, `:async #t` or `:async nil`) at the end, relying on the C
parsers' last-value-wins rule. All argument and option validation is done by
the underlying C builtin, so error types, messages and timing match the
blocking call; the Lisp layer never parses keys. A malformed option list is
passed through so the C validator raises its exact error.

Read/response/read-line wrappers compute one absolute deadline from the
`async` clock seam for the whole call once the first zero-timeout step
returns `'timeout`. A positive timeout that expires returns `'timeout` and
leaves the handle open with its state retained. The handle's own deadlines
(a connect attempt or handshake budget, the HTTP request's inactivity
timeout) wake the scheduler through its wait interface; the next step raises
the module's exact `network-error` (`:timeout`, `:socket`, `:tls`,
`:cancelled`, ...). `net-connect` and `net-start-tls` report a positive
timeout as that latched `network-error :timeout` and close the handle, like
the blocking calls. Ready beats expiry: a final step that finds a ready
handle delivers its data/error before the wrapper's budget is considered
expired.

### `http-request`

```
(http-request URL [OPTIONS...]) -> alist | (signals)
```

Perform a collected HTTP(S) request without blocking the scheduler. Takes
`http:request`'s exact arguments and keyword options (including `:async`,
which the wrapper overrides) and returns the same result alist or signals the
same error objects and messages. The first `http:step` runs synchronously
(validation and small/direct completions do not suspend); while `:pending`
the wrapper awaits the request handle, driven by its socket and its own
inactivity deadline, and steps again. The wrapper adds no total-call
deadline: `:timeout` remains the engine inactivity budget (default 30000 ms,
`0` disables it). The request handle it owns is always closed, including on
success, error, timeout, cancellation, `with-timeout`, `exit` and interrupt;
the returned result alist is independent of the handle. Requires the `http`
module.

```lisp
(run (lambda ()
  (list
    (alist-get 'status (http-request "https://example.com/a"))
    (alist-get 'status (http-request "https://example.org/b")))))
```

### `http-response`

```
(http-response STREAM [:timeout MS]) -> alist | 'timeout
```

Wait for an HTTP stream's status and headers. Takes `http:response`'s exact
arguments. With `:timeout` omitted, waits for the head while the stream's own
inactivity timeout still applies. `:timeout 0` steps once and returns
`'timeout` without suspending. Never closes the caller's stream. Requires the
`http` module.

### `http-read`

```
(http-read STREAM [:timeout MS]) -> string | bytevector | nil | 'timeout
```

Wait for the next body chunk. Takes `http:read`'s exact arguments. Returns a
string (text, UTF-8 boundaries preserved) or bytevector (`:binary`), `nil` at
end of stream, or `'timeout`. `:timeout 0` steps once and never suspends.
Never closes the caller's stream. Requires the `http` module.

### `net-connect`

```
(net-connect HOST PORT [OPTIONS...]) -> connection | (signals)
```

Connect without blocking the scheduler. Takes `net:connect`'s exact
arguments and options (`:tls`, `:server-name`, `:ca`, `:public-only`,
`:timeout`, `:async`). The wrapper chooses the async strategy itself: a
user-supplied `:async` is overridden. With effective `:timeout 0` it runs the
blocking builtin's one-step connect path (returning the handle or signalling
its exact error). Otherwise it starts the dial with `:async #t`, advances it
with `net:step`, and awaits the handle between steps. A failed, timed-out,
cancelled, interrupted or exited dial closes the handle the wrapper created.
Requires the `net` module.

### `net-read`

```
(net-read CONNECTION [:max N] [:timeout MS]) -> bytevector | nil | 'timeout
```

Wait for bytes from a connection. Takes `net:read`'s exact arguments. The
default total-call timeout is 30000 ms. `:timeout 0` steps once and returns
`'timeout` without suspending. Errors (including the underlying builtin
closing the connection on a socket failure) come from the C builtin
unchanged; a timeout leaves the connection open. Requires the `net` module.

### `net-read-line`

```
(net-read-line CONNECTION [:timeout MS]) -> string | nil | 'timeout
```

Wait for a line. Takes `net:read-line`'s exact arguments. Default timeout
30000 ms; `:timeout 0` steps once. A partial line stays in the connection
across timeouts. Never closes the connection. Requires the `net` module.

### `net-start-tls`

```
(net-start-tls CONNECTION [OPTIONS...]) -> connection | (signals)
```

Upgrade a connection to TLS without blocking the scheduler. Takes
`net:start-tls`'s exact arguments (`:server-name`, `:ca`, `:timeout`,
`:async`); `:async` is overridden. Effective `:timeout 0` runs the blocking
builtin's one-step handshake path. Otherwise a pending connect is finished
cooperatively with `await` + `net:step` (its latched connect error is raised
with the handle left open, like the blocking builtin's `require_connected`),
then the handshake starts with `:async #t`. Pre-handshake validation and
plaintext-guard errors leave the handle open; from the moment the handshake
starts, failure, timeout, cancellation, interrupt and `exit` close the
handle. Requires the `net` module.

### `net-write`

```
(net-write CONNECTION DATA [:timeout MS]) -> integer | (signals)
```

Write all bytes of a string or bytevector without blocking the scheduler.
Takes `net:write`'s exact arguments and signals its exact error types,
messages and `error-data` (validation is the shared C `net:write` parser).
The first `net:write-step` runs synchronously: small writes complete without
suspending, and `:timeout 0` has the blocking builtin's single-attempt
semantics (bytes written, or close + `network-error :timeout`). While a write
is pending the wrapper awaits the connection; the C connection owns the write
deadline and reports writable-or-deadline-due readiness, so no Lisp timeout
arithmetic is involved. A timeout or socket error closes the connection like
`net:write`; a latched connect failure or `net:cancel` leaves the handle open
as a tombstone. Cancelling the fiber, `with-timeout` or `exit` while the write
is pending closes the connection (a partial write cannot be abandoned).
Requires the `net` module.

### `tty-read-byte`

```
(tty-read-byte) -> byte | nil
```

Wait for one byte of terminal input and return it as an integer, or `nil` at
EOF. Checks `tty:input-available?` first (EOF counts as readable), reads with
`tty:read-byte-timeout 0`, and otherwise waits on an `:input` wait through the
scheduler. No timeout of its own; wrap in `with-timeout` for a bounded wait.
Requires the `tty` module.

### `tty-wait-resize`

```
(tty-wait-resize) -> #t
```

Wait for the next terminal resize and return `#t`. Checks `tty:resized?`
first (which clears the flag) and otherwise waits on a `:resize` wait through
the scheduler. No timeout of its own; wrap in `with-timeout`. Requires the
`tty` module.

### Grants and loading

Loading `async-io` requires no host module. Each wrapper signals
`program-error` `"async-io:<name>: the <module> module is not granted"` when
its module is missing. `http:open`, `http:step`, `http:close`, `http:cancel`,
`net:connecting?`, `net:close`, `net:cancel`, `net:connection?`,
`net:tls-backend`, `tty:size`, `tty:raw`, `tty:restore` and the other
immediate or non-blocking module builtins need no wrapper and remain
module-qualified calls.

### Limits

- **Raw `net:write` stays blocking.** A fiber calling it can stall the
  scheduler on a full send window for up to its `:timeout` (default 30 s);
  `net:write` with `:timeout 0` is destructive (closes the connection and
  signals `:timeout`) and cannot be used as a step. Use `net:write-step` for a
  raw cooperative loop or `async-io:net-write` for the fiber-blocking wrapper;
  both share the blocking builtin's contract and close points.
- **Raw `http:request` stays blocking.** Use `async-io:http-request` for the
  collected fiber-blocking call, or `http:request :async #t` + `http:step` for
  a raw cooperative loop over a waitable request handle. Streaming
  (`http:open` + `http-response`/`http-read`) remains available for lazily
  pulled responses.
- **Raw builtins do not suspend.** `http:read`, `http:request :async #t`,
  `net:connect :async #t`, `net:read :timeout 0`, `net:wait` and `tty:wait`
  stay cooperative/blocking primitives. A pending raw blocking call inside a
  fiber blocks the scheduler until it returns.
- **Name resolution is synchronous** in `net-connect`, `http-request` and
  `http:open`.
- **Cancellation is cooperative**: a wrapper close runs through
  `unwind-protect`; streaming wrappers never close a caller's handle, so the
  caller's own `unwind-protect` must.

### The concurrent fetch pattern

```lisp
(require 'async)
(require 'async-io)
(use-package 'async)
(use-package 'async-io)

(define (fetch url)
  (condition-case err
      (let ((s (http:open url)))
        (unwind-protect
            (let ((status (alist-get 'status (http-response s))))
              (do ((chunk (http-read s) (http-read s))
                   (n 0 (+ n (string-length chunk))))
                  ((null? chunk) (list url status n))))
          (http:close s)))
    (network-error (list url 'failed (error-message err)))))

(run
  (lambda ()
    (let ((f1 (spawn (lambda () (fetch "https://example.com"))))
          (f2 (spawn (lambda () (fetch "https://example.org")))))
      (with-timeout 5000
        (list (join f1) (join f2))))))
```

`http:open` and `http:close` stay immediate module builtins; the response and
read calls suspend only the calling fiber, and the `unwind-protect` closes
each stream on success, error and cancellation.
