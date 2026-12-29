# Ditty HTTP(S) Stack — Design Draft

> **Status:** design draft. This document records the goals, decisions, and
> current shape of the HTTP(S) stack in `libditty.a`. It describes the code as
> it exists today; it is not a compatibility promise.

## Goals

1. **Embeddable, low-footprint HTTP(S) client.** The stack lives in
   `libditty.a` with no terminal-UI or event-loop dependency. It should be
   usable from C embedders today and from Lisp later without pulling in a
   runtime framework.
2. **Memory reuse over allocation churn.** Ditty targets embedded use and a
   small footprint. Growable buffers keep their capacity and are reused
   across requests and connections.
3. **Async-native, but no invented asyncio.** The core never blocks on the
   network except in the default name resolver (`getaddrinfo`); pass
   `HttpClientConfig.resolve` to replace it. Requests are driven by a small
   event-loop contract (`step`, `source`, `wait_ms`) and report progress
   through callbacks. A future ditty asyncio can own the poll loop; the HTTP
   stack does not implement a scheduler or event loop of its own.
4. **One TLS backend on every platform.** TLS uses **mbedTLS only** on Linux,
   macOS, and Windows. OS-native TLS stacks are intentionally not adopted.
   The TLS client is also usable on its own through `<ditty/tls.h>`.
5. **Hand-rolled, bounded HTTP/1.1.** Plain HTTP is a character-level
   implementation over BSD sockets / Winsock with chunked transfer decoding,
   gzip/deflate decoding, bounded response-head size, redirects, and explicit
   inactivity/connect/handshake budgets.

### Non-goals (for now)

- No Lisp-level `http-*` or asyncio builtins yet; the public surface is the C
  API in `<ditty/http.h>`.
- No HTTP/2, HTTP/3, WebSockets, proxies, cookies, or authentication flows
  beyond caller-supplied headers.
- No connection multiplexing or multi-threaded client. A client is driven by
  one thread at a time; connections are one exchange at a time.
- No DNS-over-TLS/DoH. Name resolution is the platform resolver by default,
  replaceable through `HttpClientConfig.resolve`.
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
loop. It waits with `ditty_net_wait()`: `poll` on POSIX and `select` on Windows.

### Memory reuse

The memory model is explicit:

- **Per client:** a fixed-size pool of idle keep-alive connections (four
  slots, one per key) and a free list of request objects.
- **Per connection:** one request buffer, one response-head buffer, the
  retained response headers (head headers plus chunked trailers), and one
  trailer-line buffer, all grown geometrically and retained when the
  connection is recycled. Each connection also has fixed scratch windows
  (`4096` bytes for body staging and gzip staging).
- **Per request:** reusable buffers for the target path, current/final URL,
  redirect resolution scratch, request-header arena, response-header snapshot,
  and collected body.
- **Fixed bounds:** error details (`320`), response-head size (`64 KiB`),
  chunk framing (`64 KiB`), redirect cap, and default body cap (`4 MiB`, with
  `HTTP_BODY_MAX_UNCAPPED` available). Response headers themselves have no
  count or value-length limit.

`HttpClient` and `HttpRequest` are allocated with `GC_malloc_uncollectable`, so
a future Lisp binding may keep `LispObject *` userdata reachable across
asynchronous requests and the GC never collects them out from under the caller;
they are released with `http_client_free()` / `http_request_free()` and
`GC_free()`. Connections are plain `calloc` structs owned by the client's pool
— they hold no Lisp objects. Byte buffers use plain heap allocation and keep
capacity across resets.

### TLS: mbedTLS only

mbedTLS (`>= 2.28`, `mbedx509`, `mbedcrypto`; 2.28 through 4.x) is the single
TLS backend on all platforms. The TLS client lives in `<ditty/tls.h>` and is
usable on its own; it keeps one config, trust store, and DRBG per
`DittyTlsConfig`, and one SSL context per `DittyTls`. System trust comes from
the usual Unix PEM bundles (`/etc/ssl/certs/ca-certificates.crt`, etc.) and
from the Windows `ROOT` certificate store via CryptoAPI on Windows.
`ditty_tls_config_new(ca_file, ...)` adds a private CA; `DITTY_TLS_CA_FILE`
adds one through the environment as well.

Configure accepts `--with-tls=mbedtls` (required), `--with-tls=none` (plain
HTTP only), or the default (`auto`: mbedTLS when found, otherwise warn and
build plain HTTP). `ditty_tls_backend()` returns `"mbedtls"` or `NULL`.

### Connection lifecycle, pooling, and keep-alive

One connection is one exchange at a time. The phase machine is:

`IDLE -> RESOLVING -> CONNECTING -> HANDSHAKE (TLS only) -> SENDING -> READING`

- Resolution is a phase of the state machine. The default resolver
  (`ditty_net_resolve`) is blocking `getaddrinfo`; a caller-supplied
  `DittyResolveFn` may return 0 while still pending, in which case the request
  polls every 10 ms and gives up after 10 s. Resolved addresses are filtered
  for `HTTP_CONNECT_POLICY_PUBLIC_ONLY` before the walk.
- Connect is non-blocking (`<ditty/net.h>`) and walks up to eight resolved
  addresses one at a time. A per-address budget (`connect_timeout_ms`, default
  750 ms) abandons a black-holed address.
- The TLS handshake is a phase of the state machine: one `ditty_tls_handshake`
  attempt per step, reporting read/write interest. A handshake budget
  (`handshake_timeout_ms`, default 10 s; negative disables) bounds the whole
  handshake.
- Keep-alive is off by default. When enabled, completed reusable connections
  are shelved in the client's fixed pool (four slots) and requests omit
  `Connection: close`. A stale pooled connection is transparently redialled
  once if it fails before a response byte arrives, but only for idempotent
  methods (`GET`, `HEAD`, `OPTIONS`, `TRACE`, `PUT`, `DELETE`).
- `HttpClient` owns the pool; there is no process-global configuration store
  or global connection pool. `http_client_close_idle()` flushes idle sockets.

### Redirects and secret headers

Redirects are opt-in per request (`max_redirects`). Only `GET` and `HEAD` with
an empty body are allowed. Redirect hops resolve relative `Location` values
through the URL resolver, preserve the reusable capacity buffers, and strip
secret request headers (`Authorization`, `Cookie`, `Proxy-Authorization`,
`Host`, and caller-marked headers) on cross-origin hops. Response headers and
trailers are read with `http_request_header()`, `http_request_header_count()`
and `http_request_header_at()`. Intermediate response heads do not reach the
callbacks.

### Framing, decoding, and bounds

- HTTP/1.1 response framing supports `Content-Length`, chunked transfer
  encoding (with trailers merged into the retained headers), and EOF-delimited
  bodies. Interim `1xx` heads are skipped (up to eight).
- `Content-Encoding: gzip` and `deflate` (zlib-framed or raw DEFLATE) are
  decoded transparently through the incremental inflater; other encodings are
  refused with a named error. The inflater enforces a decompression bomb
  backstop; streamed gzip output has no total cap beyond the decoder window,
  while collected bodies are still capped by `body_max`.
- Response headers are retained in a growable buffer for the connection and
  copied into a growable snapshot for the request. The reuse verdict is
  computed inline while parsing the head, so a `Connection: close` cannot be
  missed.
- `HEAD`, `204` and `304` responses are treated as bodyless. A TLS peer that
  closes without `close_notify` is an error; it only surfaces for
  close-delimited bodies, since a framed body completes without reading past
  its end.

### Error model

The public status vocabulary is `HttpStatus`: `HTTP_PENDING`, `HTTP_OK`, and
named transport/protocol errors (`HTTP_ERR_SOCKET`, `HTTP_ERR_DNS`,
`HTTP_ERR_TLS`, `HTTP_ERR_SEND`, `HTTP_ERR_PROTOCOL`, `HTTP_ERR_CLOSED`,
`HTTP_ERR_NOMEM`,
`HTTP_ERR_TIMEOUT`, `HTTP_ERR_BAD_URL`, `HTTP_ERR_BODY_LIMIT`,
`HTTP_ERR_TOO_MANY_REDIRECTS`, `HTTP_ERR_BAD_REDIRECT`,
`HTTP_ERR_CANCELLED`, `HTTP_ERR_ABORTED`). Every failure carries a
human-readable detail string; details are fixed-size, never heap-allocated.

Immediate validation failures (bad URL, invalid method, invalid redirect
combination) are stored on the request and delivered by the first `step()`
through `on_done`, so callbacks are never invoked from `start()`.

### Limitations

- A `POST`, `PATCH` or other non-idempotent request is never replayed on a dead
  keep-alive connection; the caller gets `HTTP_ERR_CLOSED`.
- The stack is not thread-safe. Drive a client and its requests from one
  thread; no locks are taken.
- A response is not read while the request body is still being sent.

## Module map

| File                                                      | Role                                                                                   |
| --------------------------------------------------------- | -------------------------------------------------------------------------------------- |
| `include/ditty/http.h`                                    | Public client/request/callback/buffer API                                              |
| `include/ditty/net.h`, `src/net.c`                        | Resolve, non-blocking connect walk, socket wait, close                                 |
| `include/ditty/tls.h`, `src/tls.c`                        | Standalone non-blocking TLS client (mbedTLS 2.28–4.x)                                  |
| `src/http_client.c`                                       | `HttpClient`, request engine, callbacks, redirects                                     |
| `src/http_buf.c`                                          | Reusable `HttpBuf` implementation                                                      |
| `src/http_transport.c`                                    | Connection lifecycle, phase machine, pool, response-head/body decoding                 |
| `src/http_connection.h`                                   | Shared `HttpConnection` layout (transport + socket modules)                            |
| `src/http_internal.h`                                     | Internal declarations and shared constants                                             |
| `src/http_socket.c`                                       | Request serialization, HTTP/1.1 + chunked framing                                      |
| `src/http_inflate.c/.h`                                   | Incremental gzip/deflate decoder                                                       |
| `src/http_url.c/.h`, `src/http_idna.c/.h`                 | URL authority split, reference resolver, IDN A-labels                                  |
| `src/http_addr_policy.c/.h`                               | Public-address predicate used by the resolver/connect policy                           |
| `src/ditty_clock.c/.h`                                    | One monotonic clock shared by the library                                              |
| `tests/test_http.c`                                       | Unit + loopback HTTP/HTTPS tests                                                       |
| `tests/test_http_url.c`, `test_http_idna.c`, `test_http_addr_policy.c` | Unit tests for the shared modules                                         |
| `tests/test_http_regress.c`                               | Loopback regression tests, one per known defect                                        |

## Build and configuration

`configure.ac` detects mbedTLS through `pkg-config` and defines
`DITTY_TLS_MBEDTLS`; `src/Makefile.am` always compiles `tls.c` (it builds a
plain-HTTP stub when TLS is disabled). Only HTTP consumers link `$(TLS_LIBS)`
(`test_http` and the HTTP unit tests); the `ditty` and `flare` binaries and
other tests do not need mbedTLS. `ditty.pc` exports the TLS link flags. On
Windows `TLS_LIBS` also carries `-lws2_32` (and `-lcrypt32` when TLS is
enabled).

## Testing

`tests/test_http.c` covers:

- `HttpBuf` capacity reuse.
- URL split/resolve (including IPv6 and IRI handling).
- gzip, zlib-deflate, raw-deflate, and a malformed-stream rejection.
- Plain HTTP GET through the callback/step/source contract.
- Chunked + gzip body with a chunked trailer exposed by header lookup.
- Redirect following and final URL tracking.
- Body caps in truncate and fail modes.
- Callback-initiated abort.
- Keep-alive reuse proven against a one-connection loopback server.
- Cancellation and request/buffer reuse.
- A pluggable resolver that returns pending before resolving.
- A local mbedTLS HTTPS request using committed test certificate fixtures,
  including framed/unframed `close_notify` behavior and trust failure.

The TLS server test is POSIX-only and compiles under `DITTY_TLS_MBEDTLS`; the
offline and plain-HTTP tests run on all platforms. `tests/test_http_regress.c`
adds loopback regression tests for each fixed defect; the URL, IDNA and
address-policy unit tests run in `make check`.

## Open questions / next steps

- **Lisp bindings:** decide whether the first exposure is a synchronous
  builtin built on `http_request_run()` or an asyncio-shaped integration that
  drives requests from the Lisp event loop. The callback/`step`/`source`
  seam is deliberately ready for either.
- **TLS trust on Windows:** the CryptoAPI root-store export is initial and
  untested in CI here; validate on MSYS2 and consider certificate filtering
  (validity, EKU) if mbedTLS rejects real store entries.
- **HTTP semantics:** `HEAD`, `100-continue`, and more precise `303` method
  rewriting are not fully exercised. Decide how much of RFC 9110 belongs in
  the initial scope before exposing this to Lisp.
- **Cancellation semantics:** `http_request_cancel()` is silent today.
  An asyncio integration may prefer a terminal `on_done(HTTP_ERR_CANCELLED)`
  notification instead.
