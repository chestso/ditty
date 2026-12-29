# Ditty HTTP(S) Stack — Design Draft

> **Status:** initial draft. This document records the goals, decisions, and
> current shape of the HTTP(S) stack ported from nevermore into `libditty.a`.
> It describes the code as it exists today; it is not a compatibility promise.

## Goals

1. **Embeddable, low-footprint HTTP(S) client.** The stack lives in
   `libditty.a` with no terminal-UI or event-loop dependency. It should be
   usable from C embedders today and from Lisp later without pulling in a
   runtime framework.
2. **Memory reuse over allocation churn.** Ditty targets embedded use and a
   small footprint. Per-read, per-chunk, and per-header allocations are
   avoided; growable buffers keep their capacity and are reused across
   requests and connections.
3. **Async-native, but no invented asyncio.** The core never blocks on the
   network. Requests are driven by a small event-loop contract (`step`,
   `source`, `wait_ms`) and report progress through callbacks. A future ditty
   asyncio can own the poll loop; the HTTP stack does not implement a
   scheduler or event loop of its own.
4. **One TLS backend on every platform.** TLS uses **mbedTLS only** on Linux,
   macOS, and Windows. OS-native TLS stacks are intentionally not adopted.
5. **Hand-rolled, bounded HTTP/1.1.** Plain HTTP is a character-level
   implementation over BSD sockets / Winsock with chunked transfer decoding,
   gzip/deflate decoding, bounded response-header retention, redirects, and
   explicit inactivity/connect/handshake budgets.

### Non-goals (for now)

- No Lisp-level `http-*` or asyncio builtins yet; the public surface is the C
  API in `<ditty/http.h>`.
- No HTTP/2, HTTP/3, WebSockets, proxies, cookies, or authentication flows
  beyond caller-supplied headers.
- No connection multiplexing or multi-threaded client. A client is driven by
  one thread at a time; connections are one exchange at a time.
- No DNS-over-TLS/DoH. Name resolution is still the platform resolver, with a
  small in-process address cache.
- No full RFC 9110 compliance guarantee; framing is bounded and strict where
  it matters for safety and connection reuse.

## Decisions

### Callback-driven requests

The public model is a request object plus callbacks:

- `on_headers` fires when the final response head is parsed. Intermediate
  redirect hops do not fire it.
- `on_body` fires per decoded body chunk. Returning non-zero aborts the
  transfer with `HTTP_ERR_ABORTED`.
- `on_done` fires exactly once at the terminal state. `http_request_cancel()`
  is silent and does not invoke `on_done`.

Callbacks fire only from `http_request_step()` or the blocking
`http_request_run()`, never from `http_request_start()`. This keeps callback
re-entry predictable for an event loop. `on_headers` and `on_body` must not
free or cancel the request mid-step; `on_done` is the terminal callback and may
release the request.

### The event-loop seam

A request exposes three calls that are sufficient for any external poll loop:

```c
HttpStatus http_request_step(HttpRequest *req);
int        http_request_source(const HttpRequest *req, HttpSource *out);
int        http_request_wait_ms(const HttpRequest *req);
```

- `http_request_step()` returns `HTTP_PENDING` while more I/O or a deadline is
  needed, otherwise the terminal `HTTP_OK` / `HTTP_ERR_*` status.
- `http_request_source()` reports `{}` (`handle == -1`) when there is nothing
  to wait on, or a socket handle (`HTTP_SRC_FD` / `HTTP_SRC_SOCKET`) with
  `HTTP_IO_READ` / `HTTP_IO_WRITE` interest.
- `http_request_wait_ms()` returns `-1` when purely readiness-driven, `0` when
  a step is due immediately, and a positive millisecond deadline for the
  connect walk, TLS handshake, or inactivity timeout.

`http_request_run()` is a convenience loop built on those same primitives; it
is intended for synchronous callers and tests, not as the architectural event
loop.

### Memory reuse

The memory model is explicit:

- **Per client:** a fixed-size pool of idle keep-alive connections (four
  slots, one per key) and a free list of request objects.
- **Per connection:** one request buffer and one response-head buffer, grown
  geometrically and retained when the connection is recycled into the
  client's free list. Each connection also has fixed scratch windows (`4096`
  bytes for body staging, gzip staging, and response headers) and fixed-size
  retained response headers.
- **Per request:** reusable buffers for the target path, current/final URL,
  redirect resolution scratch, copied request-header arena, and collected body.
- **Fixed bounds:** response headers (`HTTP_RESPONSE_HEADERS_MAX = 24`,
  names `48`, values `192`), error details (`320`), response-head size
  (`64 KiB`), redirect cap, and default body cap (`4 MiB`, with
  `HTTP_BODY_MAX_UNCAPPED` available).

Structs that can hold callback `userdata` (`HttpClient`, `HttpRequest`,
`HttpConnection`) are allocated with `GC_malloc`, so a future Lisp binding may
keep `LispObject *` values reachable across asynchronous requests. Pure byte
buffers use plain heap allocation and keep capacity across resets.

### TLS: mbedTLS only

mbedTLS (`>= 2.28`, `mbedx509`, `mbedcrypto`) is the single TLS backend on all
platforms. The backend keeps one process-lifetime mbedTLS config, trust store,
and DRBG, and one SSL context per connection. System trust comes from the usual
Unix PEM bundles (`/etc/ssl/certs/ca-certificates.crt`, etc.) and from the
Windows `ROOT` certificate store via CryptoAPI on Windows. `DITTY_TLS_CA_FILE`
adds a private CA or test certificate.

Configure accepts `--with-tls=mbedtls` (required), `--with-tls=none` (plain
HTTP only), or the default (`auto`: mbedTLS when found, otherwise warn and
build plain HTTP). `http_tls_backend_name()` returns `"mbedtls"` or `NULL`.

### Connection lifecycle, pooling, and keep-alive

One connection is one exchange at a time. The phase machine is:

`IDLE -> CONNECTING -> HANDSHAKE (TLS only) -> SENDING -> READING`

- Connect is non-blocking and walks up to eight resolved addresses one at a
  time. A per-address budget (`connect_timeout_ms`, default 750 ms) abandons a
  black-holed address. Address answers are cached for 60 seconds in a fixed
  process-local table.
- The TLS handshake is a phase of the state machine: one backend attempt per
  step, with the backend declaring read/write interest. A handshake budget
  (`handshake_timeout_ms`, default 10 s; negative disables) bounds the whole
  handshake.
- Keep-alive is off by default. When enabled, completed reusable connections
  are shelved in the client's fixed pool (four slots) and requests omit
  `Connection: close`. A stale pooled connection is transparently redialled
  once if it fails before a response byte arrives.
- `HttpClient` owns the pool; there is no process-global configuration store
  or global connection pool. `http_client_close_idle()` flushes idle sockets.

### Redirects and secret headers

Redirects are opt-in per request (`max_redirects`). Only `GET` and `HEAD` with
an empty body are allowed. Redirect hops resolve relative `Location` values
through the ported URL resolver, preserve the reusable capacity buffers, and
strip request headers marked `secret` (for example `Authorization`) on
cross-origin hops. Intermediate response heads do not reach the callbacks.

### Framing, decoding, and bounds

- HTTP/1.1 response framing supports `Content-Length`, chunked transfer
  encoding (with trailers merged into retained headers), and EOF-delimited
  bodies.
- `Content-Encoding: gzip` and `deflate` (zlib-framed or raw DEFLATE) are
  decoded transparently through the ported incremental inflater; other
  encodings are refused with a named error. The inflater also enforces a
  decompression bomb backstop.
- Response headers are retained in fixed-size storage; over-cap headers are
  dropped and over-long values truncated. The reuse verdict is computed inline
  while parsing the head, so a `Connection: close` past the header-retention
  cap cannot be missed.
- `204`/`304` responses are treated as bodyless. `HEAD` is supported as a
  request method, though callers should expect bodyless framing.

### Error model

The public status vocabulary is `HttpStatus`: `HTTP_PENDING`, `HTTP_OK`, and
named transport/protocol errors (`HTTP_ERR_SOCKET`, `HTTP_ERR_TLS`,
`HTTP_ERR_SEND`, `HTTP_ERR_PROTOCOL`, `HTTP_ERR_CLOSED`, `HTTP_ERR_NOMEM`,
`HTTP_ERR_TIMEOUT`, `HTTP_ERR_BAD_URL`, `HTTP_ERR_BODY_LIMIT`,
`HTTP_ERR_TOO_MANY_REDIRECTS`, `HTTP_ERR_BAD_REDIRECT`,
`HTTP_ERR_CANCELLED`, `HTTP_ERR_ABORTED`). Every failure carries a
human-readable detail string; details are fixed-size, never heap-allocated.

Immediate validation failures (bad URL, invalid method, invalid redirect
combination) are stored on the request and delivered by the first `step()`
through `on_done`, so callbacks are never invoked from `start()`.

## Module map

| File                                                    | Role                                                                             |
| ------------------------------------------------------- | -------------------------------------------------------------------------------- |
| `include/ditty/http.h`                                  | Public client/request/callback/buffer API                                        |
| `src/http_client.c`                                     | `HttpClient`, request engine, callbacks, redirects, header builder               |
| `src/http_buf.c`                                        | Reusable `HttpBuf` implementation                                                |
| `src/http_transport.c`                                  | Connection lifecycle, phase machine, pool, readiness wait, wire-tap seam         |
| `src/http_connection.h`                                 | Shared `HttpConnection` layout (transport + socket modules)                      |
| `src/http_internal.h`                                   | Internal declarations and TLS backend interface                                  |
| `src/http_socket.c`                                     | Sockets, bounded address walk, request serialization, HTTP/1.1 + chunked framing |
| `src/http_tls_mbedtls.c`                                | mbedTLS backend (all platforms)                                                  |
| `src/http_inflate.c/.h`                                 | Incremental gzip/deflate decoder                                                 |
| `src/http_url.c/.h`, `src/http_idna.c/.h`               | URL authority split, reference resolver, IDN A-labels                            |
| `src/http_sse.c/.h`                                     | Incremental Server-Sent Events parser (internal; ready for streaming consumers)  |
| `src/http_addr_cache.c/.h`, `src/http_addr_policy.c/.h` | 60-second address cache and public-address predicate                             |
| `src/http_clock.c/.h`, `src/http_sigpipe.h`             | Monotonic clock helpers and SIGPIPE-safe writes                                  |
| `tests/test_http.c`                                     | Unit + loopback HTTP/HTTPS tests                                                 |

## Build and configuration

`configure.ac` detects mbedTLS through `pkg-config` and defines
`DITTY_TLS_MBEDTLS`; `src/Makefile.am` compiles `http_tls_mbedtls.c` when it is
available. All binaries and tests link `$(TLS_LIBS)` because `libditty.a` is a
static archive. `ditty.pc` exports the TLS link flags. On Windows `TLS_LIBS`
also carries `-lws2_32` (and `-lcrypt32` when TLS is enabled).

## Testing

`tests/test_http.c` covers:

- `HttpBuf` capacity reuse and `HttpRequestHeaders` building.
- URL split/resolve (including IPv6 and IRI handling).
- SSE event assembly across feeds.
- gzip, zlib-deflate, raw-deflate, and a malformed-stream rejection.
- Plain HTTP GET through the callback/step/source contract.
- Chunked + gzip body with a chunked trailer exposed by header lookup.
- Redirect following and final URL tracking.
- Body caps in truncate and fail modes.
- Callback-initiated abort.
- Keep-alive reuse proven against a one-connection loopback server.
- Cancellation and request/buffer reuse.
- A local mbedTLS HTTPS request using committed test certificate fixtures.

The TLS server test is POSIX-only and compiles under `DITTY_TLS_MBEDTLS`; the
offline and plain-HTTP tests run on all platforms.

## Open questions / next steps

- **Lisp bindings:** decide whether the first exposure is a synchronous
  builtin built on `http_request_run()` or an asyncio-shaped integration that
  drives requests from the Lisp event loop. The callback/`step`/`source`
  seam is deliberately ready for either.
- **Allocator policy:** the request/connection structs use `GC_malloc` so
  callback userdata is GC-visible. Confirm this is the right tradeoff for
  non-Lisp embedders, or add an allocator hook.
- **Header retention:** 24 headers and 192-byte values are deliberately
  bounded; revisit if real APIs need more or if a caller-provided header sink
  is preferable.
- **TLS trust on Windows:** the CryptoAPI root-store export is initial and
  untested in CI here; validate on MSYS2 and consider certificate filtering
  (validity, EKU) if mbedTLS rejects real store entries.
- **HTTP semantics:** `HEAD`, `100-continue`, and more precise `303` method
  rewriting are not fully exercised. Decide how much of RFC 9110 belongs in
  the initial scope before exposing this to Lisp.
- **Streaming helpers:** the SSE parser and wire-tap hooks are internal only;
  future streaming APIs should decide whether to expose them.
- **Cancellation semantics:** `http_request_cancel()` is silent today.
  An asyncio integration may prefer a terminal `on_done(HTTP_ERR_CANCELLED)`
  notification instead.
