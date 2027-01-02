# Net

TCP and TLS connections (the `net` module). Granted by the host with
`lisp_register_net(L, policy)`; the `ditty` CLI grants it by default.
The host policy `LISP_NET_PUBLIC_ONLY` refuses private and loopback
addresses on every connect; scripts can tighten but never relax it.

Connections are generic handles (`LISP_HANDLE`). A closed connection signals
`network-error` with `error-data` `:closed`; network failures signal
`network-error` whose `error-data` is a kind keyword (`:dns`, `:socket`,
`:tls`, `:timeout`, `:closed`, `:cancelled`, `:protocol`, ...).

A connection is born dialing, becomes connected (through a TLS handshake when
asked for), or becomes terminal: a failed or cancelled connect leaves a
tombstone handle whose every operation signals the latched error until
`net:close` (or the garbage collector) frees it. `net:wait` accepts a
connecting connection and steps it without blocking.

Certificate verification is always on. `:ca` takes PEM text in memory, never a
file path, so granting `net` does not grant file reads. Name resolution is
synchronous in `net:connect` (one lookup per uncached name); everything after
it can be stepped.

## `net:connect`

Open a TCP connection, optionally upgrading it to TLS.

### Parameters

- `host` - Host name or literal address (string).
- `port` - TCP port (integer, 1–65535).
- `:tls` (optional) - When truthy, perform a TLS handshake after connecting.
- `:server-name` (optional) - Name used for SNI and certificate verification
  (default: `host`).
- `:ca` (optional) - Extra trust anchors as PEM text (string).
- `:public-only` (optional) - When truthy, refuse private and loopback
  addresses. A host grant with `LISP_NET_PUBLIC_ONLY` enforces this
  regardless of the value passed here.
- `:timeout` (optional) - Millisecond budget for the dial and TLS handshake
  (default 30000). Without `:async`, `0` gives the connect one step's chance.
  With `:async #t`, `0` disables the self-timeout: the handle keeps
  connecting until it connects, fails or is cancelled (each address still
  gets the default 750 ms attempt budget so a dead one is abandoned).
- `:async` (optional) - When truthy, return the handle immediately after name
  resolution instead of driving the connect to completion. The handle starts
  in the connecting state (`net:connecting?` is `#t`) and is waitable: park
  it in `net:wait` and step it with `net:step` (or with any operation;
  `net:read` with `:timeout 0` also steps, but may consume a byte when that
  step completes the dial). A failed or timed-out connect is latched on the
  handle instead of being signalled from `net:connect`; the first operation
  signals it.

Every operation that needs a connection (`net:read`, `net:read-line`,
`net:write`, `net:start-tls`) finishes a pending connect within its own
`:timeout` budget, exactly as if it had called `net:connect` itself. With
`:timeout 0` such an operation takes one step: `net:read` and `net:read-line`
return `timeout`, while `net:write` and `net:start-tls` signal `:timeout` and
close the handle. `net:write-step` takes one non-blocking connect step and
returns `:pending` while the dial or handshake is still in flight (or signals
`:timeout` and closes when its deadline is already due).

### Returns

A net connection handle (connect still pending when `:async` is truthy).

### Errors

Signals `network-error` with `error-data` `:dns` (name resolution), `:socket`
(refused or non-public address), `:tls` (TLS unavailable, configuration or
handshake failure), or `:timeout`. With `:async #t` only name resolution and
configuration errors are signalled here; dial and handshake failures, and
cancellation, are reported by later operations as `:socket`, `:tls`,
`:timeout`, `:closed` or `:cancelled`.

### Examples

```lisp
(define c (net:connect "irc.libera.chat" 6697 :tls #t))
(define s (net:connect "127.0.0.1" 8080 :timeout 2000))

;; Non-blocking connect in a cooperative loop
(define a (net:connect "example.com" 443 :tls #t :async #t))
(let loop ()
  (when (net:connecting? a)
    (net:wait (list a) 100)
    (net:step a)                     ; one non-consuming step
    (loop)))
(net:read a :timeout 0)              ; now reads (or signals the latched error)
```

## `net:write`

Write all bytes of a string or bytevector to a connection.

### Parameters

- `connection` - Net connection handle.
- `data` - String or bytevector.
- `:timeout` (optional) - Milliseconds for the whole call (default 30000).

### Returns

The number of bytes written (integer).

### Errors

Signals `network-error` on failure. A write that times out closes the
connection (a partial TLS write cannot be abandoned safely) and signals
`error-data` `:timeout`. On a still-connecting handle the write drives the
connect within its own `:timeout` first; `:timeout 0` therefore signals
`:timeout` and closes the handle.

`net:write` remains a blocking call even inside an async fiber: it can wait
for the send window until its `:timeout` expires. `:timeout 0` is destructive
(it closes the handle when the bytes do not all fit in one attempt) and cannot
be used as a non-blocking step; use `net:write-step` (or the
`async-io:net-write` wrapper) for cooperative writes. While a cooperative
write is pending on the connection, `net:write` signals `program-error`
`"net:write: a write is already pending on this connection"`. Internally it
shares the `net:write-step` advance; its observable contract (values, errors,
close points, interrupts) is unchanged.

### Examples

```lisp
(net:write c "NICK x\r\n")
(net:write c #u8(1 2 0 255))
```

## `net:write-step`

Start or advance a cooperative, non-blocking write.

### Parameters

- `connection` - Net connection handle.
- `data` - String or bytevector (start form only).
- `:timeout` (optional, start form only) - Milliseconds for the whole write
  (default 30000).

`(net:write-step CONNECTION DATA [:timeout MS])` starts a write and
`(net:write-step CONNECTION)` continues the pending write. Starting a write
copies the bytes into the connection, so the original string or bytevector
may be collected while the write is pending. Empty data returns `0`
immediately without creating pending state.

### Returns

The number of bytes written (integer) once the whole buffer has been accepted,
or `:pending` when the socket would block or the connection is still
connecting. The step never waits and never spins; the connection's deadline
and socket writability wake `net:wait`/`await` between steps.

### Errors

Validation uses `net:write`'s arguments and error messages (closed handle
`:closed`, bad data type, bad options/`:timeout`). Starting a write while one
is already pending signals `program-error` `"net:write: a write is already
pending on this connection"`; continuing without a pending write on an open
connection signals `program-error` `"net:write-step: no write is pending"`.
A terminal connection signals its latched error and stays open as a tombstone.

A write error closes the connection and signals `network-error` with the
transport's kind/message; a timeout closes the connection and signals
`network-error` `:timeout` `"net:write timed out after N ms; connection
closed"`; a pending interrupt closes the connection and signals
`interrupt-error`. While a cooperative write is pending, `net:read`,
`net:read-line`, `net:start-tls`, blocking `net:write` and another
`net:write-step` start are refused with `program-error`; `net:close`,
`net:cancel`, `net:step` and predicates remain allowed.

### Examples

```lisp
(define r (net:write-step c "GET / HTTP/1.0\r\n\r\n"))
(let loop ()
  (when (eq? r :pending)
    (net:wait (list c) 100)
    (set! r (net:write-step c))
    (loop)))
r                                     ; => bytes written
```

## `net:read`

Read up to `:max` bytes from a connection.

### Parameters

- `connection` - Net connection handle.
- `:max` (optional) - Most bytes returned (default 65536).
- `:timeout` (optional) - Milliseconds for the whole call (default 30000; 0
  polls without waiting).

### Returns

A bytevector of 1–`:max` bytes, the symbol `timeout` when no data arrived
before the timeout, or `nil` at end of file. On a still-connecting handle the
read drives the connect within its `:timeout` first, so `:timeout 0` returns
`timeout` until the connection is established. While a cooperative write is
pending (`net:write-step`), `net:read` signals `program-error`
`"net:read: a write is pending on this connection"`.

### Examples

```lisp
(net:read c :max 4096 :timeout 0)
```

## `net:wait`

Wait until at least one waitable handle is ready, or a timeout expires.

### Parameters

- `handles` - List of handles: net connections, HTTP streams and HTTP request
  handles (`http:request :async #t`).
- `timeout-ms` (optional) - Maximum wait in milliseconds (integer ≥ 0), or
  `nil` / omitted to wait forever. `0` polls without waiting.

### Returns

A list of the ready handles, in the order they appeared in `handles`, or
`nil` when the timeout expires first. A connection is ready when it has
buffered data, already-decrypted TLS plaintext (`ditty_tls_pending()`), end of
file, a readable socket, a failed or cancelled terminal state, or when a
pending connect needs stepping (its dial socket wants the connection or its
budget is due). While a cooperative write is pending (`net:write-step`) the
connection is ready when its socket is writable or its write deadline is due;
buffered read data and EOF do not make it ready. An HTTP stream is ready when
it has a body chunk, has finished, needs its next step, or its request
deadline is due. An HTTP request handle is ready when it has finished or needs
its next step (`http:step` advances it), or its request deadline is due.

Readiness means "call an operation to step this handle", not "connected":
`net:wait` itself never steps a connect, so a waking handle may still be
dialing or handshaking and needs one more step to advance.

### Errors

Signals `type-error` for a non-list or a value that is not a waitable handle.
A closed handle signals `network-error` with `error-data` `:closed`. An
interpreter interrupt raises an error and clears the interrupt flag.

### Examples

```lisp
(define ready (net:wait (list c1 c2) 5000))
(if (null? ready) "idle" (net:read-line (car ready)))
```

## `net:step`

Advance an asynchronous connection (dial or TLS handshake) by one
non-blocking step.

### Parameters

- `connection` - Net connection handle.

### Returns

`:connected` when the connection is ready for data, or `:connecting` when
the dial or handshake is still in progress. A connected handle returns
`:connected` as a no-op.

### Errors

Signals `type-error` for a non-connection, and `network-error` `:closed` for
a closed handle. A failed or cancelled terminal handle signals its latched
`network-error` (`:socket`, `:tls`, `:timeout`, `:closed`, `:cancelled`, ...)
without changing state; the handle stays open as a tombstone until
`net:close` (or the garbage collector) frees it, exactly as for
`net:connect :async #t`.

### Behaviour

`net:step` never blocks, never reads or writes user data and never clears or
overwrites the first latched outcome. It is the non-consuming step for
cooperative loops and `async-io` wrappers: `net:read` with `:timeout 0` is
not a substitute because a step that completes the dial may also read and
return bytes. When a handle is connecting, `net:wait` wakes on its socket or
deadline; call `net:step` after each wakeup.

### Examples

```lisp
(define a (net:connect "example.com" 443 :tls #t :async #t))
(let loop ()
  (case (net:step a)
    (:connected (net:write a "GET / HTTP/1.0\r\n\r\n"))
    (:connecting (net:wait (list a) 100) (loop))))
```

## `net:read-line`

Read one line from a connection.

### Parameters

- `connection` - Net connection handle.
- `:timeout` (optional) - Milliseconds for the whole call (default 30000; 0
  polls without waiting).

### Returns

A string with the trailing CR/LF stripped, the symbol `timeout` when no
complete line arrived before the timeout (a partial line is kept for the next
call), or `nil` at end of file. Lines are decoded lossily (invalid UTF-8 and
NUL become U+FFFD) and capped at 64 KiB; a longer line closes the connection
and signals `network-error` `:protocol`.

Do not mix `net:read-line` with `net:read` on the same connection: after a
timeout the partial line is held for the next `read-line` call, and a
`net:read` in between takes only the socket bytes that follow it. While a
cooperative write is pending (`net:write-step`), `net:read-line` signals
`program-error` `"net:read-line: a write is pending on this connection"`.

### Examples

```lisp
(net:read-line c)
```

## `net:start-tls`

Upgrade an already-connected plain connection to TLS.

### Parameters

- `connection` - Net connection handle.
- `:server-name` (optional) - Name used for SNI and verification (default: the
  connection's host or `:server-name` from `net:connect`).
- `:ca` (optional) - Extra trust anchors as PEM text.
- `:timeout` (optional) - Milliseconds for the whole call (default 30000).
- `:async` (optional) - When truthy, start the handshake and return the
  handle immediately; it stays connecting (`net:connecting?`) until a later
  operation steps it to connected. `:timeout 0` then disables the handshake
  self-timeout. The plaintext guards are still checked before returning.

### Returns

The connection handle (now TLS, or handshaking with `:async #t`).

### Errors

Signals `network-error` `:protocol` if plaintext data is still buffered in the
connection or pending on the socket (STARTTLS injection guard), `:protocol` if
the connection is already TLS, `:tls` on backend/configuration/handshake
failure, `:closed` or `:timeout` on transport failure. A failed handshake
closes the handle: a started handshake may have put bytes on the wire. While a
cooperative write is pending (`net:write-step`), `net:start-tls` signals
`program-error` `"net:start-tls: a write is pending on this connection"`.

### Examples

```lisp
(net:start-tls c)
(net:start-tls c :server-name "mail.example" :ca ca-pem-text)

;; Non-blocking upgrade
(net:start-tls c :async #t)
(net:wait (list c) 1000)
(net:read-line c :timeout 0)
```

## `net:close`

Close a net connection. Idempotent. An in-flight connect, handshake or
pending cooperative write is aborted and its pending write buffer freed; the
handle is freed immediately and later operations signal `network-error`
`:closed`. Use `net:cancel` instead when someone may be parked on the handle
in `net:wait` and needs to observe the cancellation.

### Parameters

- `connection` - Net connection handle.

### Returns

`nil`.

### Examples

```lisp
(net:close c)
```

## `net:connecting?`

Test whether a connection is still dialing or handshaking.

### Parameters

- `connection` - Net connection handle.

### Returns

`#t` while the handle is connecting (an `:async` connect or `:async`
`net:start-tls` that has not finished), `#f` once it is connected, failed,
cancelled or closed. It performs no I/O and never signals a network error.

### Errors

Signals `type-error` for a value that is not a net connection handle.

### Examples

```lisp
(net:connecting? (net:connect "example.com" 443 :async #t))  ; => #t
```

## `net:cancel`

Abort a connection without closing it.

### Parameters

- `connection` - Net connection handle.

### Behaviour

Whatever the handle is doing is aborted and `:cancelled` is latched: an
in-flight dial, TLS handshake or pending cooperative write is abandoned, or a
connected socket is closed. The handle stays open, terminal and ready, so a
waiter parked on it in `net:wait` wakes; every operation on it (`net:read`,
`net:read-line`, `net:write`, `net:write-step`, `net:start-tls`) signals
`network-error` `:cancelled`; `net:close` frees it.

Cancelling an already terminal handle (failed or cancelled) is a no-op: the
first latched outcome is kept.

### Returns

`nil`.

### Errors

Signals `type-error` for a non-connection and `network-error` `:closed` for a
closed handle.

### Examples

```lisp
(net:cancel c)
(condition-case e (net:read c)
  (network-error (error-data e)))   ; => :cancelled
(net:close c)
```

## `net:connection?`

Test whether a value is a net connection handle.

### Parameters

- `value` - Any value.

### Returns

`#t` when `value` is a net connection handle, `#f` otherwise. A closed
handle is still a net connection handle; `net:connecting?` and the operations
report its state.

### Examples

```lisp
(net:connection? c)    ; => #t
(net:connection? 42)   ; => nil
```

## `net:tls-backend`

Report the compiled TLS backend.

### Returns

`"mbedtls"`, or `nil` when built with `--with-tls=none`.

### Examples

```lisp
(net:tls-backend)      ; => "mbedtls"
```
