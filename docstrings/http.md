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
`:timeout`, `:closed` (peer closed early or the stream was closed), or
`:protocol` (bad URL, invalid request options, redirect failure, body cap,
and other protocol errors).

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

### Returns

An association list with symbol keys:

- `status` - HTTP status code (integer).
- `headers` - List of `(name . value)` string pairs in wire order (head
  headers, then chunked trailers). Header names are lowercased.
- `url` - Final URL after redirects.
- `body` - Response body (string; bytevector with `:binary`), or `nil` when
  `:output` was given.

### Errors

Signals `network-error` on transport/protocol failure (see the module
overview). Exceeding `:max-body` signals `network-error` `:protocol`. A
closed `:output` stream signals `stream-error`.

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

Block until the response status and headers are available.

### Parameters

- `stream` - Http stream handle from `http:open`.

### Returns

An association list with `status`, `headers` (lowercased names, in wire
order) and `url` (the final URL after redirects). It can be called again
later.

### Errors

Signals `network-error` (with kind `:closed` for a closed handle).

### Examples

```lisp
(alist-get 'status (http:response s))
```

## `http:read`

Return the next chunk of the response body from a stream.

### Parameters

- `stream` - Http stream handle from `http:open`.

### Returns

A string (or a bytevector when opened with `:binary #t`) for the next body
chunk, or `nil` at the end of the body. Text chunks never split a UTF-8
character: an incomplete trailing sequence is held until the next chunk or
the end of the stream (where it decodes as U+FFFD). Invalid bytes and NUL
decode lossily to U+FFFD.

The request is only advanced while `http:read` (or `http:response`) waits, so
an idle reader applies TCP backpressure to the sender.

### Errors

Signals `network-error` on a transport/protocol failure. Bytes received before
a terminal error are returned first; the next `http:read` signals the error.

### Examples

```lisp
(do ((chunk (http:read s) (http:read s)))
    ((null? chunk))
  (write-string out chunk))
```

## `http:close`

Close an http stream. Idempotent; an in-flight request is cancelled silently
and its connection released.

### Parameters

- `stream` - Http stream handle from `http:open`.

### Returns

`nil`.

### Examples

```lisp
(http:close s)
```
