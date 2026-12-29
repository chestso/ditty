/* http_internal.h - internal plumbing for the ditty HTTP(S) stack
 *
 * The public surface is include/ditty/http.h. This header is the seam
 * between the modules that implement it:
 *
 *   http_transport.c   connection lifecycle, phase machine, TLS
 *                      handshake, keep-alive pool, readiness wait
 *   http_socket.c      sockets, request serialization and HTTP/1.1 +
 *                      chunked framing
 *   tls.c              the standalone TLS client (mbedTLS)
 *   http_client.c      HttpClient/HttpRequest, callbacks, redirects
 *
 * No nacre, no config-file store: budgets and policy are per-client
 * fields carried on the connection, so embedding ditty cannot collide
 * with another process-global configuration.
 */

#ifndef HTTP_INTERNAL_H
#define HTTP_INTERNAL_H

#include "../include/ditty/http.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------------------------------------------------------- */
/* Connection + phase vocabulary                                     */
/* ---------------------------------------------------------------- */

typedef struct HttpConnection HttpConnection;

typedef enum
{
    HTTP_PLAIN = 0, /* http:// */
    HTTP_TLS = 1    /* https:// */
} HttpTransportMode;

typedef enum
{
    HTTP_CONN_IDLE = 0,
    HTTP_CONN_RESOLVING,
    HTTP_CONN_CONNECTING,
    HTTP_CONN_HANDSHAKE,
    HTTP_CONN_SENDING,
    HTTP_CONN_READING
} HttpConnPhase;

#define HTTP_RESOLVE_TIMEOUT_MS 10000
#define HTTP_RESOLVE_POLL_MS    10

/* Connect diagnostics out-parameter (internal: request failures copy
 * the detail into the request's own error buffer). */
typedef struct HttpConnectInfo
{
    HttpStatus status;
    char detail[HTTP_ERR_DETAIL_MAX];
} HttpConnectInfo;

/* Read/write sentinels below the error enum; distinct from a real
 * status so callers can tell "nothing is ready" from "failed". */
#define HTTP_READ_WOULD_BLOCK  (-2)
#define HTTP_WRITE_WOULD_BLOCK (-3)

/* Response head facts on the connection. */
typedef struct HttpResponse
{
    int status;
    int http_minor;
    int chunked;
    long long content_len; /* -1 if absent */
} HttpResponse;

/* ---------------------------------------------------------------- */
/* Connection pool (owned by HttpClient)                             */
/* ---------------------------------------------------------------- */

#define HTTP_POOL_SLOTS 4

typedef struct HttpPoolSlot
{
    HttpConnection *conn; /* NULL = free */
    double idle_at;       /* monotonic seconds, stamped at release */
} HttpPoolSlot;

typedef struct HttpPool
{
    HttpPoolSlot slots[HTTP_POOL_SLOTS];
    HttpConnection *free_conns; /* closed connections kept for buffer reuse */
    int connect_timeout_ms;
    int handshake_timeout_ms; /* 0 = no deadline */
    int keepalive;
    int keepalive_idle_ms;
    DittyTlsConfig *tls_config;  /* caller-owned; default_tls when NULL */
    DittyTlsConfig *default_tls; /* per-client system-trust config (lazy) */
    DittyResolveFn resolve;
    void *resolve_ud;
} HttpPool;

void http_pool_init(HttpPool *pool, const HttpClientConfig *cfg);
HttpConnection *http_pool_acquire(HttpPool *pool, const char *host, int port,
                                  HttpTransportMode mode, unsigned policy,
                                  HttpConnectInfo *info);
void http_pool_release(HttpPool *pool, HttpConnection *conn);
void http_pool_flush(HttpPool *pool);
void http_pool_destroy(HttpPool *pool);

/* Connection allocation/recycling (http_transport.c). Recycle closes the
 * channel, frees per-exchange state and pushes the connection onto the
 * pool's free list; its retained request/head buffers keep capacity. */
HttpConnection *http_connection_alloc(HttpPool *pool, const char *host,
                                      int port, unsigned policy);
void http_connection_recycle(HttpPool *pool, HttpConnection *conn);
void http_connection_close_channel(HttpConnection *conn);
void http_connection_destroy_buffers(HttpConnection *conn);

/* ---------------------------------------------------------------- */
/* Transport surface (http_transport.c)                              */
/* ---------------------------------------------------------------- */

const char *http_connection_last_error(const HttpConnection *conn);
HttpStatus http_connection_error_status(const HttpConnection *conn);
HttpConnPhase http_connection_phase(const HttpConnection *conn);
uint64_t http_connection_progress(const HttpConnection *conn);
HttpSource http_connection_source(HttpConnection *conn);
HttpStatus http_connection_step(HttpConnection *conn);
HttpStatus http_request_queue(HttpConnection *conn, const char *method,
                              const char *path, const HttpBuf *headers,
                              int strip_secret, const char *body,
                              size_t body_len);
const HttpResponse *http_response(const HttpConnection *conn);
const char *http_response_header(const HttpConnection *conn, const char *name);
const HttpBuf *http_response_headers(const HttpConnection *conn, size_t *n);
const char *http_header_find(const HttpBuf *h, const char *name);
long http_read_body(HttpConnection *conn, char *buf, size_t buf_len);
HttpStatus http_connection_read_head(HttpConnection *conn);
int http_connection_wait_ms(const HttpConnection *conn);
int http_connection_reusable(const HttpConnection *conn);
void http_connection_close(HttpConnection *conn);

HttpConnection *http_connect_async_policy(const char *host, int port,
                                          HttpTransportMode mode,
                                          unsigned policy, HttpConnectInfo *info,
                                          HttpPool *pool);

HttpSource http_source_none(void);

/* ---------------------------------------------------------------- */
/* Socket/framing surface (http_socket.c)                           */
/* ---------------------------------------------------------------- */

/* The Host header value for host:port over plain/TLS (default port
 * omitted, IPv6 bracketed). 0 on success, -1 on failure. */
int http_host_header_value(const char *host, int port, int tls, char *out,
                           size_t cap);
int http_name_eq(const char *a, const char *b);
HttpStatus http_socket_request_queue(HttpConnection *conn, const char *method,
                                     const char *path, const HttpBuf *headers,
                                     int strip_secret, const char *body,
                                     size_t body_len);
HttpStatus http_socket_step_send(HttpConnection *conn);
int http_socket_wait_ms(const HttpConnection *conn);
long http_socket_read_body(HttpConnection *conn, char *buf, size_t buf_len);
HttpStatus http_socket_head_step(HttpConnection *conn);
int http_socket_body_framing_end(const HttpConnection *conn);
int http_handshake_left(double t0, int budget_ms);
const char *http_handshake_timeout_reason(int budget_ms);
long http_conn_write(HttpConnection *conn, const char *buf, size_t len);
long http_conn_read(HttpConnection *conn, char *buf, size_t len);
const char *http_sock_errstr(void);
HttpConnection *http_socket_connect_async(HttpPool *pool, const char *host,
                                          int port, unsigned policy,
                                          HttpConnectInfo *info);

#ifdef __cplusplus
}
#endif

#endif /* HTTP_INTERNAL_H */
