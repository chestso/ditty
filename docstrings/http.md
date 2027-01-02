# HTTP

HTTP and HTTPS client requests (the `http` module). Granted by the host with
`lisp_register_http(L, policy)`; the `ditty` CLI grants it by default.
The host policy `LISP_NET_PUBLIC_ONLY` refuses private and loopback
addresses on every request and stream; scripts can tighten but never relax
it.

Each interpreter owns one HTTP client wired to its DNS cache and default TLS
trust configuration. Keep-alive is off: every request uses its own connection.
Certificate verification is always on.

A 404 or 500 is an ordinary result, not an error. Network failures signal
`network-error`; `error-data` is the kind keyword: `:dns` (name resolution),
`:socket` (connect or send), `:tls` (TLS unavailable or handshake failure),
`:timeout`, `:closed` (peer closed early or the stream was closed),
`:cancelled` (the stream or connection was cancelled), `:aborted` (a body
callback aborted the transfer), `:url` (invalid URL), `:body-limit` (the
`:max-body` cap was exceeded), `:redirect` (redirect failure), or `:protocol`
(invalid request options and other protocol errors).

Text bodies and header values decode lossily: invalid UTF-8 and NUL bytes
become U+FFFD. Use `:binary #t` when the response body must be exact bytes.

## `http:request`

Perform an HTTP(S) request and collect the response.

### Parameters

- `url` - Absolute `http://` or `https://` URL (string).
- `:method` (optional) - Request method (default `"GET"`).
- `:headers` (optional) - List of `(name . value)` string pairs.
- `:body` (optional) - Request body: a string or a bytevector.
- `:binary` (optional) - When truthy, return the response body as a
  bytevector instead of a lossily decoded string.
- `:output` (optional) - An open output stream (file stream or output string
  port). The response body is written to it with no size cap, and no body is
  collected in memory.
- `:timeout` (optional) - Inactivity timeout in milliseconds (default 30000;
  0 disables it).
- `:max-redirects` (optional) - Redirect hop limit. Defaults to 5 for `GET`
  or `HEAD` without a body, otherwise 0. Only `GET`/`HEAD` without a body
  follow redirects; `:max-redirects` above 0 on other requests signals
  `network-error` `:protocol`. A `303` on `GET`/`HEAD` keeps its method.
- `:max-body` (optional) - Cap on the collected response body in bytes:
  a positive integer, or `nil` for no cap (default 4 MiB). Ignored with
  `:output`.
- `:public-only` (optional) - When truthy, refuse private and loopback
  addresses. A host grant with `LISP_NET_PUBLIC_ONLY` enforces this
  regardless of the value passed here.
- `:secret-headers` (optional) - Extra header names (list of strings) that
  must be dropped on a cross-origin redirect, in addition to `Authorization`,
  `Cookie`, `Proxy-Authorization` and `Host`.
- `:async` (optional) - When truthy, return immediately with a waitable
  request handle (a generic handle of type `"http-request"`) instead of
  waiting for the response; advance it with `http:step`. Last value wins.
  `http:open` does not accept `:async` (it is always a handle). Immediate
  validation failures (option parsing, an invalid URL/method/redirect
  configuration, a closed `:output` stream) are still raised at the call.

### Returns

Without `:async`, an association list with symbol keys:

- `status` - HTTP status code (integer).
- `headers` - List of `(name . value)` string pairs in wire order (head
  headers, then chunked trailers). Header names are lowercased.
- `url` - Final URL after redirects.
- `body` - Response body (string; bytevector with `:binary`), or `nil` when
  `:output` was given.

With `:async #t`, an `http-request` handle instead. It is a waitable handle:
`net:wait` and `tty:wait` accept it and report it ready when the request has
finished or its next step is due (`http:step` advances it). The handle's
`wait_ms()` deadline is the request's own `:timeout` inactivity budget.

### Errors

Signals `network-error` on transport/protocol failure (see the module
overview). Exceeding `:max-body` signals `network-error` `:body-limit`. A
closed `:output` stream signals `stream-error`. With `:async #t`, start-time
failures raise here with the same error objects as the blocking call; engine
failures surface from `http:step`.

### Examples

```lisp
(define r (http:request "https://example.com/api"
            :method "POST"
            :headers '(("Content-Type" . "application/json"))
            :body "{\"q\":1}"))

(alist-get 'status r)    ; => 200
(alist-get 'headers r)   ; => (("content-type" . "application/json") ...)
(alist-get 'url r)       ; => final URL after redirects
(read-json (open-input-string (alist-get 'body r)))

;; Binary response body
(http:request "https://example.com/blob" :binary #t)

;; Stream the body to an output port
(define p (open-output-string))
(http:request "https://example.com/file" :output p)
```

## `http:step`

Advance an async HTTP request one non-blocking step.

### Parameters

- `handle` - Request handle returned by `(http:request URL ... :async #t)`.

### Returns

The keyword `:pending` while the request is still in flight (or a step is
due), or the result association list on success (same shape as
`http:request`). A terminal outcome is latched on the handle: later steps
return the same result or re-raise the same terminal error.

### Errors

Signals `type-error` for a non-handle or non-request handle, and
`network-error` `:closed` for a closed request handle.

Signals `network-error` on transport/protocol failure with the same kind,
message and `error-data` as the blocking `http:request` (`:timeout`,
`:socket`, `:dns`, `:tls`, `:closed`, `:body-limit`, `:redirect`,
`:protocol`, `:url`, ...). Exceeding `:max-body` signals `network-error`
`:body-limit`; an `:output` write or flush failure signals `stream-error`
with the blocking call's messages; a cancelled request signals
`network-error` `:cancelled` with detail `"cancelled"`.

### Examples

```lisp
(define h (http:request "https://example.com/api" :async #t))

;; Cooperative loop without fibers
(let loop ()
  (let ((r (http:step h)))
    (if (eq? r :pending)
        (progn (net:wait (list h) 1000) (loop))
        (alist-get 'status r))))
(http:close h)
```

## `http:open`

Start a streaming request. The response head and body are pulled lazily with
`http:response` and `http:read`.

### Parameters

- `url` - Absolute `http://` or `https://` URL (string).
- `:method`, `:headers`, `:body`, `:timeout`, `:max-redirects`,
  `:public-only`, `:secret-headers` - As for `http:request`.
- `:binary` (optional) - When truthy, `http:read` returns bytevectors instead
  of strings.

### Returns

An http stream handle. It is a waitable handle: `net:wait` and
`tty:wait` accept it and report it ready when a body chunk is buffered,
the stream finished, or the request needs its next step.

### Errors

Signals `network-error` immediately for an invalid URL, invalid request
options or an immediate connection setup failure.

### Examples

```lisp
(define s (http:open "https://example.com/events"
            :method "POST"
            :body "{\"subscribe\":1}"))
(http:response s)        ; blocks until status and headers
(http:read s)            ; next chunk, nil at end
(http:close s)
```

## `http:response`

Wait for the response status and headers to become available.

### Parameters

- `stream` - Http stream handle from `http:open`.
- `:timeout` (optional) - Budget in milliseconds for this call. Omitted
  waits until the head arrives (the request's own `:timeout` still applies).
  `0` advances the request once and returns immediately; a positive value
  waits at most that long.

### Returns

An association list with `status`, `headers` (lowercased names, in wire
order) and `url` (the final URL after redirects), or the symbol `timeout`
when `:timeout` expired before the head arrived. The stream stays usable
after a timeout and can be retried; it can be called again later.

### Errors

Signals `network-error` (with kind `:closed` for a closed handle, or
`:cancelled` when the stream was cancelled before the head was observed).

### Examples

```lisp
(alist-get 'status (http:response s))

;; Non-blocking step inside a cooperative net:wait loop
(let ((r (http:response s :timeout 0)))
  (if (eq? r 'timeout)
      'not-ready
      (alist-get 'status r)))
```

## `http:read`

Return the next chunk of the response body from a stream.

### Parameters

- `stream` - Http stream handle from `http:open`.
- `:timeout` (optional) - Budget in milliseconds for this call. Omitted
  waits until a chunk is available or the body ends. `0` advances the
  request once and returns immediately; a positive value waits at most that
  long.

### Returns

A string (or a bytevector when opened with `:binary #t`) for the next body
chunk, `nil` at the end of the body, or the symbol `timeout` when `:timeout`
expired before a chunk arrived. `timeout` is not end-of-stream: call again
after `net:wait` reports the stream ready. Text chunks never split a UTF-8
character: an incomplete trailing sequence is held until the next chunk or
the end of the stream (where it decodes as U+FFFD). Invalid bytes and NUL
decode lossily to U+FFFD.

The request is advanced only by calls to `http:read` and `http:response`.
With `:timeout 0` a stalled peer never holds the cooperative loop: the call
returns `timeout` and the stream can be parked in `net:wait` again. An idle
reader applies TCP backpressure to the sender.

### Errors

Signals `network-error` on a transport/protocol failure, with kind
`:cancelled` when the stream was cancelled. Bytes received before a terminal
error (including a cancel) are returned first; the next `http:read` signals
the error.

### Examples

```lisp
(do ((chunk (http:read s) (http:read s)))
    ((null? chunk))
  (write-string out chunk))

;; Non-blocking poll
(if (eq? (http:read s :timeout 0) 'timeout)
    (net:wait (list s) 1000)
    nil)
```

## `http:close`

Close an http stream or request handle. Idempotent; an in-flight request is
cancelled silently and its connection released. Use `http:cancel` instead
when someone may be parked on the handle in `net:wait` and needs to observe
the cancellation.

### Parameters

- `handle` - Http stream handle from `http:open` or request handle from
  `(http:request URL ... :async #t)`.

### Returns

`nil`.

### Examples

```lisp
(http:close s)
```

## `http:cancel`

Cancel an in-flight stream or request handle without closing it.

### Parameters

- `handle` - Http stream handle from `http:open` or request handle from
  `(http:request URL ... :async #t)`.

### Behaviour

The request's connection is released and the handle becomes terminal with
kind `:cancelled`, but the handle stays open: `net:wait` reports it ready (so
a parked waiter wakes), `http:response` signals `network-error` `:cancelled`
(a request handle signals it from `http:step`), and `http:read` returns any
bytes already received before signalling `:cancelled` on the next call.
`http:close` afterwards frees the handle.

Cancelling an already finished handle is a no-op and does not overwrite the
completed or failed outcome.

### Returns

`nil`.

### Errors

Signals `type-error` for a non-handle and `network-error` `:closed` for a
closed handle (the message names the handle kind: `"http:cancel: stream is
closed"` or `"http:cancel: request is closed"`).

### Examples

```lisp
;; A cooperative loop cancelling one stalled transfer
(http:cancel s)
;; A waiter parked on s in net:wait wakes, then:
(condition-case e (http:read s)
  (network-error (error-data e)))   ; => :cancelled
(http:close s)
```
