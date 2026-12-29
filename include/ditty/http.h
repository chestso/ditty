/* http.h - callback-driven async HTTP(S) client for ditty
 *
 * This is the ditty port of nevermore's HTTP/1.1 stack: a hand-rolled
 * HTTP/1.1 client over BSD sockets / Winsock with gzip/deflate decoding,
 * chunked framing, redirects and optional TLS through mbedTLS on every
 * platform (configure --with-tls=mbedtls|none).
 *
 * The stack is asynchronous at its core. Nothing in a request blocks:
 * the caller drives it with http_request_step(), waits on the source
 * returned by http_request_source() and wakes at http_request_wait_ms().
 * That is the entire event-loop contract, so a future ditty asyncio can
 * own the poll loop and callbacks; the stack itself invents no event
 * loop. http_request_run() is a small blocking convenience built on the
 * same contract.
 *
 * Memory model (memory reuse): a connection owns its request buffer,
 * response-head buffer and fixed scratch windows once and reuses their
 * capacities across exchanges; response headers live in fixed-size
 * storage; a client keeps a fixed-size idle-connection pool and a free
 * list of request objects whose growable buffers are also reused. No
 * allocation happens per read, per chunk or per header.
 */

#ifndef DITTY_HTTP_H
#define DITTY_HTTP_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------------------------------------------------------- */
/* Status + transport vocabulary                                     */
/* ---------------------------------------------------------------- */

typedef enum
{
    HTTP_OK = 0,
    HTTP_ERR_SOCKET = 1,
    HTTP_ERR_TLS,
    HTTP_ERR_SEND,
    HTTP_ERR_PROTOCOL,
    HTTP_ERR_CLOSED,
    HTTP_ERR_NOMEM,
    HTTP_ERR_TIMEOUT,
    HTTP_ERR_BAD_URL,
    HTTP_ERR_BODY_LIMIT,
    HTTP_ERR_TOO_MANY_REDIRECTS,
    HTTP_ERR_BAD_REDIRECT,
    HTTP_ERR_CANCELLED,
    HTTP_ERR_ABORTED,
    HTTP_PENDING = 100 /* not an error: step again when ready/due */
} HttpStatus;

/* Human-readable failure detail cap. Fixed-size, never heap. */
#define HTTP_ERR_DETAIL_MAX 320

/* Event-loop interest bits for an HttpSource. */
#define HTTP_IO_READ  (1u << 0) /* readable / EOF */
#define HTTP_IO_WRITE (1u << 1) /* connect completion, send room */

/* What an HttpSource's handle names: a POSIX fd or a Windows SOCKET.
 * (The HTTP transport only ever waits on sockets; the kind keeps the
 * Windows event loop from having to guess.) */
#define HTTP_SRC_FD     0
#define HTTP_SRC_SOCKET 1

/* One waitable I/O source: handle -1 means "nothing to wait on". */
typedef struct HttpSource
{
    intptr_t handle; /* fd / SOCKET; -1 = nothing */
    unsigned flags;  /* HTTP_IO_READ / HTTP_IO_WRITE / both */
    int kind;        /* HTTP_SRC_FD / HTTP_SRC_SOCKET */
} HttpSource;

/* Per-address connect budget default (ms). A hostname resolved to
 * several addresses is walked one at a time; an address that goes
 * silent for this long is abandoned for the next one. */
#define HTTP_CONNECT_ATTEMPT_MS 750

/* TLS handshake budget default (ms). Bounds the whole handshake, not
 * one read; the handshake is part of the non-blocking state machine.
 * A negative handshake_timeout_ms in HttpClientConfig disables it. */
#define HTTP_HANDSHAKE_TIMEOUT_MS 10000

/* Keep-alive idle window default (ms). */
#define HTTP_KEEPALIVE_IDLE_MS 30000

/* Margin a response's `Keep-Alive: timeout=N` hint loses so the client
 * never races the peer's cutoff. */
#define HTTP_KEEPALIVE_HINT_MARGIN_MS 2000

/* Default cap on a collected response body (bytes). Applied when
 * HttpRequestOptions.body_max is 0. Pass HTTP_BODY_MAX_UNCAPPED to turn
 * the cap off. */
#define HTTP_DEFAULT_BODY_MAX  (4u * 1024u * 1024u)
#define HTTP_BODY_MAX_UNCAPPED ((size_t)-1)

/* Extra trust-anchor file read by the TLS backend at init. It adds to
 * the system store (a private CA, a self-signed test cert). */
#define HTTP_TLS_CA_FILE_ENV "DITTY_TLS_CA_FILE"

/* Connect policy bits. PUBLIC_ONLY drops loopback/private/link-local
 * addresses from the resolved list (mixed answers keep the public
 * subset); 0 = unrestricted. */
#define HTTP_CONNECT_POLICY_PUBLIC_ONLY 0x1u

/* Bounded response-header retention. Head headers and chunked trailers
 * are stored in fixed-size slots; headers past the cap are dropped and
 * over-long values are truncated. */
#define HTTP_RESPONSE_HEADERS_MAX      24
#define HTTP_RESPONSE_HEADER_NAME_MAX  48
#define HTTP_RESPONSE_HEADER_VALUE_MAX 192

typedef struct HttpResponseHeader
{
    char name[HTTP_RESPONSE_HEADER_NAME_MAX];
    char value[HTTP_RESPONSE_HEADER_VALUE_MAX];
} HttpResponseHeader;

/* ---------------------------------------------------------------- */
/* Reusable growable byte buffer                                     */
/* ---------------------------------------------------------------- */

/* Grow geometrically, reset keeps capacity, OOM latches `failed`.
 * Plain heap memory (no Lisp objects inside). */
typedef struct HttpBuf
{
    char *p;    /* NUL-terminated at p[len]; NULL until first append */
    size_t len; /* bytes held (embedded NULs kept) */
    size_t cap; /* allocated bytes, including the NUL */
    int failed; /* sticky OOM latch */
} HttpBuf;

void http_buf_free(HttpBuf *b);
void http_buf_reset(HttpBuf *b);
int http_buf_grow(HttpBuf *b, size_t extra);
void http_buf_add(HttpBuf *b, const char *s, size_t n);
void http_buf_puts(HttpBuf *b, const char *s);
void http_buf_putc(HttpBuf *b, char c);
int http_buf_ok(const HttpBuf *b);
char *http_buf_detach(HttpBuf *b);

/* ---------------------------------------------------------------- */
/* Request headers                                                   */
/* ---------------------------------------------------------------- */

/* A request header. `secret` marks values that must not be forwarded
 * across a cross-origin redirect (Authorization and caller-marked
 * extras); the builder marks its own auth header. */
typedef struct HttpRequestHeader
{
    const char *name;
    const char *value;
    int secret;
} HttpRequestHeader;

/* Provider-supplied extra headers on top of the fixed set. Pairs with
 * a NULL name or NULL/empty value are skipped. n_extra above the cap
 * is clamped defensively. */
#define HTTP_EXTRA_HEADERS_MAX   4u
#define HTTP_REQUEST_HEADERS_MAX (3u + HTTP_EXTRA_HEADERS_MAX)

typedef struct HttpRequestHeaders
{
    HttpRequestHeader hdrs[HTTP_REQUEST_HEADERS_MAX];
    size_t n;
    char *auth; /* owned formatted Authorization value; NULL when keyless */
} HttpRequestHeaders;

typedef struct HttpRequestHeaderOpts
{
    int json_content_type;          /* send Content-Type: application/json */
    const char *auth_header;        /* printf format with one %s, or NULL */
    const char *api_key;            /* NULL/empty = no Authorization header */
    const HttpRequestHeader *extra; /* borrowed; may be NULL */
    size_t n_extra;
    const char *user_agent; /* NULL = "ditty/<version>" */
} HttpRequestHeaderOpts;

/* Build the set in `hs` (overwritten). 0 on success, -1 on OOM. */
int http_request_headers_build(HttpRequestHeaders *hs,
                               const HttpRequestHeaderOpts *opts);

/* Release the owned auth value; the struct is left zeroed. */
void http_request_headers_free(HttpRequestHeaders *hs);

/* ---------------------------------------------------------------- */
/* Client                                                            */
/* ---------------------------------------------------------------- */

typedef struct HttpClientConfig
{
    /* Per-address TCP connect budget (ms). <= 0 = default. */
    int connect_timeout_ms;
    /* TLS handshake budget (ms). < 0 = no deadline; 0 = default. */
    int handshake_timeout_ms;
    /* 1 = keep completed connections in the idle pool for reuse. */
    int keepalive;
    /* Idle window for pooled connections (ms). <= 0 = default. */
    int keepalive_idle_ms;
} HttpClientConfig;

typedef struct HttpClient HttpClient;

/* Create a client. `cfg` NULL selects the defaults (keepalive off).
 * Returns NULL on allocation failure. */
HttpClient *http_client_new(const HttpClientConfig *cfg);

/* Close idle connections and release client state. Requests owned by
 * the client must be freed first. */
void http_client_free(HttpClient *client);

/* Close all pooled idle connections (keeps the client usable). */
void http_client_close_idle(HttpClient *client);

/* Name of the compiled-in TLS backend ("mbedtls"), or NULL when TLS
 * was compiled out (--with-tls=none). */
const char *http_tls_backend_name(void);

/* ---------------------------------------------------------------- */
/* Request + callback contract                                       */
/* ---------------------------------------------------------------- */

typedef struct HttpRequest HttpRequest;

/* Parsed response head. Borrowed from the request; valid until the
 * request is freed or reused. */
typedef struct HttpHead
{
    int status;
    int http_minor;
    long long content_length; /* -1 when absent */
    int chunked;
    const char *content_type; /* NULL when absent */
    const HttpResponseHeader *headers;
    size_t n_headers;
} HttpHead;

/* Callbacks. All fire from inside http_request_step()/http_request_run(),
 * never from http_request_start(). `userdata` is opaque to the stack.
 *
 * on_headers: response head parsed (not fired for intermediate redirect
 *             hops). `head` is borrowed; copy what you need.
 * on_body:    a decoded body chunk arrived, in order. Return 0 to
 *             continue; non-zero aborts the transfer with
 *             HTTP_ERR_ABORTED and delivers on_done.
 * on_done:    terminal callback, exactly once per completed/failed
 *             request (not for http_request_cancel()). Accessors still
 *             work inside it.
 *
 * on_headers and on_body must not free or cancel the request. */
typedef struct HttpCallbacks
{
    void *userdata;
    void (*on_headers)(void *ud, HttpRequest *req, const HttpHead *head);
    int (*on_body)(void *ud, HttpRequest *req, const char *data, size_t len);
    void (*on_done)(void *ud, HttpRequest *req, HttpStatus status,
                    const char *detail);
} HttpCallbacks;

typedef struct HttpRequestOptions
{
    const char *method;               /* NULL = "GET"; copied before start returns */
    const char *url;                  /* absolute http(s) URL; path may be empty */
    const HttpRequestHeader *headers; /* copied; borrowed only for start */
    size_t n_headers;
    const char *body; /* serialized before start returns */
    size_t body_len;
    /* Collected-body cap in bytes. 0 = HTTP_DEFAULT_BODY_MAX;
     * HTTP_BODY_MAX_UNCAPPED = no cap. Ignored when body_out is NULL and
     * stream is 1. */
    size_t body_max;
    int body_truncate; /* 1 = keep body_max bytes and complete OK;
                        * 0 = HTTP_ERR_BODY_LIMIT */
    /* Inactivity budget (ms) once the request is on the wire; reset on
     * every progress event. 0 = none. */
    int timeout_ms;
    unsigned connect_policy; /* HTTP_CONNECT_POLICY_* */
    /* Follow 301/302/303/307/308 with Location, up to this many hops.
     * 0 = never follow. Redirects require GET/HEAD with an empty body. */
    int max_redirects;
    /* 1 = stream body to on_body without collecting it (unless body_out
     * is supplied). */
    int stream;
    /* Optional caller-owned sink; reset at start, reused capacity. */
    HttpBuf *body_out;
} HttpRequestOptions;

/* Start a request. Non-blocking: only name resolution and connection
 * setup happen here; all network waiting is in step(). Returns NULL on
 * invalid arguments or OOM. Invalid URLs/methods/configurations are
 * reported by the first step() through on_done. */
HttpRequest *http_request_start(HttpClient *client,
                                const HttpRequestOptions *opts,
                                const HttpCallbacks *callbacks);

/* Make one non-blocking step. Returns HTTP_PENDING while more I/O (or a
 * deadline) is needed, or the terminal status once done. Idempotent
 * after terminal. */
HttpStatus http_request_step(HttpRequest *req);

/* Current wait target. Returns 1 and fills `out` when there is a socket
 * to wait on, 0 when there is none. */
int http_request_source(const HttpRequest *req, HttpSource *out);

/* Milliseconds until a step is due with no source ready: -1 = purely
 * interest-driven (or finished), 0 = step now, >0 = deadline in ms. */
int http_request_wait_ms(const HttpRequest *req);

/* Blocking convenience: drive the request until terminal using
 * select()/poll and the wait hints above. Returns the terminal status. */
HttpStatus http_request_run(HttpRequest *req);

/* Cancel an in-flight request: releases its connection and marks it
 * HTTP_ERR_CANCELLED. No callbacks fire. Idempotent. */
void http_request_cancel(HttpRequest *req);

/* Release the request back to the client's free list (its growable
 * buffers keep their capacity for the next request). Cancels silently
 * if still in flight. */
void http_request_free(HttpRequest *req);

/* ---------------------------------------------------------------- */
/* Result accessors (valid until request_free)                       */
/* ---------------------------------------------------------------- */

HttpStatus http_request_status(const HttpRequest *req);
const char *http_request_error(const HttpRequest *req); /* "" when none */
int http_request_http_status(const HttpRequest *req);
const HttpHead *http_request_head(const HttpRequest *req);
const char *http_request_header(const HttpRequest *req, const char *name);
const HttpBuf *http_request_body(const HttpRequest *req);
int http_request_body_truncated(const HttpRequest *req);
const char *http_request_final_url(const HttpRequest *req);

#ifdef __cplusplus
}
#endif

#endif /* DITTY_HTTP_H */
