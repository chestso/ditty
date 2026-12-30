# Net

TCP and TLS connections (the `net` module). Granted by the host with
`lisp_register_net(L, policy)`; the `ditty` CLI grants it by default.
The host policy `LISP_NET_PUBLIC_ONLY` refuses private and loopback
addresses on every connect; scripts can tighten but never relax it.

Connections are generic handles (`LISP_HANDLE`). A closed connection signals
`network-error` with `error-data` `:closed`; network failures signal
`network-error` whose `error-data` is a kind keyword (`:dns`, `:socket`,
`:tls`, `:timeout`, `:closed`, `:protocol`, ...).

Certificate verification is always on. `:ca` takes PEM text in memory, never a
file path, so granting `net` does not grant file reads.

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
- `:timeout` (optional) - Milliseconds for the whole call (default 30000).

### Returns

A net connection handle.

### Errors

Signals `network-error` with `error-data` `:dns` (name resolution), `:socket`
(refused or non-public address), `:tls` (TLS unavailable, configuration or
handshake failure), or `:timeout`.

### Examples

```lisp
(define c (net:connect "irc.libera.chat" 6697 :tls #t))
(define s (net:connect "127.0.0.1" 8080 :timeout 2000))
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
`error-data` `:timeout`.

### Examples

```lisp
(net:write c "NICK x\r\n")
(net:write c #u8(1 2 0 255))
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
before the timeout, or `nil` at end of file.

### Examples

```lisp
(net:read c :max 4096 :timeout 0)
```

## `net:wait`

Wait until at least one waitable handle is ready, or a timeout expires.

### Parameters

- `handles` - List of handles: net connections and HTTP streams.
- `timeout-ms` (optional) - Maximum wait in milliseconds (integer ≥ 0), or
  `nil` / omitted to wait forever. `0` polls without waiting.

### Returns

A list of the ready handles, in the order they appeared in `handles`, or
`nil` when the timeout expires first. A connection is ready when it has
buffered data, already-decrypted TLS plaintext (`ditty_tls_pending()`), end of
file, or a readable socket. An HTTP stream is ready when it has a body chunk,
has finished, needs its next step, or its request deadline is due.

### Errors

Signals `type-error` for a non-list or a value that is not a waitable handle.
A closed handle signals `network-error` with `error-data` `:closed`. An
interpreter interrupt raises an error and clears the interrupt flag.

### Examples

```lisp
(define ready (net:wait (list c1 c2) 5000))
(if (null? ready) "idle" (net:read-line (car ready)))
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
`net:read` in between takes only the socket bytes that follow it.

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

### Returns

The connection handle (now TLS).

### Errors

Signals `network-error` `:protocol` if plaintext data is still buffered in the
connection or pending on the socket (STARTTLS injection guard), `:protocol` if
the connection is already TLS, `:tls` on backend/configuration/handshake
failure, `:closed` or `:timeout` on transport failure.

### Examples

```lisp
(net:start-tls c)
(net:start-tls c :server-name "mail.example" :ca ca-pem-text)
```

## `net:close`

Close a net connection. Idempotent.

### Parameters

- `connection` - Net connection handle.

### Returns

`nil`.

### Examples

```lisp
(net:close c)
```

## `net:connection?`

Test whether a value is a net connection handle.

### Parameters

- `value` - Any value.

### Returns

`#t` when `value` is a net connection handle, `#f` otherwise.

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
