/* http_internal.h - internal plumbing for the ditty HTTP(S) stack
 *
 * The public surface is include/ditty/http.h. This header is the seam
 * between the modules that implement it:
 *
 *   http_transport.c   connection lifecycle, phase machine, TLS
 *                      handshake, keep-alive pool, readiness wait
 *   http_socket.c      sockets, the bounded address walk, request
 *                      serialization and HTTP/1.1 + chunked framing
 *   http_tls_mbedtls.c  the single TLS backend (mbedTLS, every OS)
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
    HTTP_CONN_CONNECTING,
    HTTP_CONN_HANDSHAKE,
    HTTP_CONN_SENDING,
    HTTP_CONN_READING
} HttpConnPhase;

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

/* Internal source kind for a Waitable HANDLE (never produced by the
 * HTTP transport, kept so the shared wait helper compiles). */
#define HTTP_SRC_HANDLE 2

/* Monotonic wire-tap correlation ids (connection allocation + redial). */
long http_next_conn_id(void);

/* Response head facts on the connection. content_type is fixed-size
 * (memory-reuse: no per-response malloc). */
typedef struct HttpResponse
{
    int status;
    int http_minor;
    char content_type[HTTP_RESPONSE_HEADER_VALUE_MAX];
    int chunked;
    long long content_len; /* -1 if absent */
} HttpResponse;

/* ---------------------------------------------------------------- */
/* TLS backend interface                                             */
/* ---------------------------------------------------------------- */

/* One handshake step's verdict. A vocabulary of its own rather than
 * HttpStatus: the record layer already carries its own sentinels, and
 * WANT is a readiness request translated by the connection into an
 * interest bit, not a transport phase. */
typedef enum
{
    HTTP_TLS_STEP_ERR = -1, /* failed: *err names the reason (borrowed) */
    HTTP_TLS_STEP_DONE = 0, /* the context is ready for write/read      */
    HTTP_TLS_STEP_WANT = 1  /* the fd must become ready: *want_write    */
} HttpTlsStep;

typedef struct HttpTlsBackend
{
    const char *name;
    void *(*handshake_new)(int fd, const char *host, const char **err);
    HttpTlsStep (*handshake_step)(void *ctx, int *want_write,
                                  const char **err);
    long (*write)(void *ctx, const char *buf, size_t len, const char **err);
    long (*read)(void *ctx, char *buf, size_t len, const char **err);
    void (*close)(void *ctx);
} HttpTlsBackend;

/* The backend selected at configure time, or NULL when TLS is off. */
const HttpTlsBackend *http_tls_backend(void);

/* ---------------------------------------------------------------- */
/* Wire tap (optional debugging seam; internal)                      */
/* ---------------------------------------------------------------- */

struct HttpConnection;

typedef struct HttpWireTap
{
    void (*on_connect)(const HttpConnection *conn, const char *host, int port,
                       HttpTransportMode mode);
    void (*on_request)(const HttpConnection *conn, const char *method,
                       const char *path, const HttpRequestHeader *headers,
                       size_t n_headers, const char *body, size_t body_len);
    void (*on_response_head)(const HttpConnection *conn, int status,
                             const char *status_text, const char *http_version,
                             const char *content_type, int chunked,
                             long long content_length);
    void (*on_response_trailers)(const HttpConnection *conn);
    void (*on_response)(const HttpConnection *conn, const char *body,
                        size_t body_len);
    void (*on_stream_event)(const HttpConnection *conn, const char *event,
                            const char *data, size_t data_len);
    void (*on_error)(const HttpConnection *conn, const char *stage,
                     const char *detail);
    void (*on_connect_retry)(const HttpConnection *conn, const char *host,
                             int port, int idx, int n_addrs, int family);
} HttpWireTap;

void http_transport_set_wire_tap(const HttpWireTap *tap);
const HttpWireTap *http_wire_tap(void);
void http_wire_tap_connect(const HttpConnection *conn, const char *host,
                           int port, HttpTransportMode mode);
void http_wire_tap_request(const HttpConnection *conn, const char *method,
                           const char *path, const HttpRequestHeader *headers,
                           size_t n_headers, const char *body, size_t body_len);
void http_wire_tap_response_head(const HttpConnection *conn, int status,
                                 const char *status_text,
                                 const char *http_version,
                                 const char *content_type, int chunked,
                                 long long content_length);
void http_wire_tap_response_trailers(const HttpConnection *conn);
void http_wire_tap_response(const HttpConnection *conn, const char *body,
                            size_t body_len);
void http_wire_tap_stream_event(const HttpConnection *conn, const char *event,
                                const char *data, size_t data_len);
void http_wire_tap_error(const HttpConnection *conn, const char *stage,
                         const char *detail);
void http_wire_tap_error_status(const HttpConnection *conn, const char *stage,
                                const char *detail, int http_status);

typedef void (*HttpConnectNoticeFn)(void *ud, const char *host, int port,
                                    int idx, int n_addrs, int family);
void http_transport_set_connect_notice(HttpConnectNoticeFn fn, void *ud);
void http_wire_tap_connect_retry(const HttpConnection *conn, const char *host,
                                 int port, int idx, int n_addrs, int family);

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
} HttpPool;

void http_pool_init(HttpPool *pool, const HttpClientConfig *cfg);
HttpConnection *http_pool_acquire(HttpPool *pool, const char *host, int port,
                                  HttpTransportMode mode, unsigned policy,
                                  HttpConnectInfo *info);
void http_pool_release(HttpPool *pool, HttpConnection *conn);
void http_pool_flush(HttpPool *pool);
void http_pool_destroy(HttpPool *pool);

/* Connection allocation/recycling (transport.c). Recycle closes the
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
                              const char *path,
                              const HttpRequestHeader *headers,
                              size_t n_headers, const char *body,
                              size_t body_len);
const HttpResponse *http_response(const HttpConnection *conn);
const char *http_response_header(const HttpConnection *conn, const char *name);
long http_read_body(HttpConnection *conn, char *buf, size_t buf_len);
HttpStatus http_connection_read_head(HttpConnection *conn);
int http_connection_fd(HttpConnection *conn);
int http_connection_wait_ms(const HttpConnection *conn);
int http_connection_reusable(const HttpConnection *conn);
size_t http_response_headers_copy(const HttpConnection *conn,
                                  HttpResponseHeader *out, size_t cap);
void http_connection_close(HttpConnection *conn);

HttpConnection *http_connect_async_policy(const char *host, int port,
                                          HttpTransportMode mode,
                                          unsigned policy, HttpConnectInfo *info,
                                          HttpPool *pool);
HttpConnection *http_connect_async(const char *host, int port,
                                   HttpTransportMode mode, HttpConnectInfo *info);

const char *http_family_name(int family);
#define HTTP_FAMILY_V4 1 /* AF_INET */
#define HTTP_FAMILY_V6 2 /* AF_INET6 */

/* Readiness wait over a set of HttpSources: 0 = ready, 1 = timeout,
 * -1 = error / nothing to wait on. */
int http_source_wait_any(const HttpSource *set, size_t n, int timeout_ms);
HttpSource http_source_none(void);
int http_socket_source_kind(void);

/* Blocking pump over the step/fill/wait contract (request_run uses it). */
#define HTTP_DRIVE_POLL_MS      10
#define HTTP_DRIVE_IDLE_CAP_MS  1000
#define HTTP_DRIVE_WAIT_SOURCES 32

typedef struct HttpDrive
{
    void *ctx;
    int (*step)(void *ctx);
    size_t (*fill)(const void *ctx, HttpSource *out, size_t cap);
    int (*wait_ms)(const void *ctx);
    void (*after_wait)(void *ctx);
} HttpDrive;

void http_drive_run(const HttpDrive *d);

/* ---------------------------------------------------------------- */
/* Socket/framing surface (http_socket.c)                           */
/* ---------------------------------------------------------------- */

/* The Host header value for host:port over plain/TLS (default port
 * omitted, IPv6 bracketed). 0 on success, -1 on failure. */
int http_host_header_value(const char *host, int port, int tls, char *out,
                           size_t cap);
int http_socket_connect_probe(HttpConnection *conn);
HttpStatus http_socket_request_queue(HttpConnection *conn, const char *method,
                                     const char *path,
                                     const HttpRequestHeader *headers,
                                     size_t n_headers, const char *body,
                                     size_t body_len);
HttpStatus http_socket_step_send(HttpConnection *conn);
int http_socket_fd(HttpConnection *conn);
int http_socket_wait_ms(const HttpConnection *conn);
long http_socket_read_body(HttpConnection *conn, char *buf, size_t buf_len);
HttpStatus http_socket_head_step(HttpConnection *conn);
int http_socket_body_framing_end(const HttpConnection *conn);
void http_socket_shutdown(int fd);
int http_socket_wait_ready_ms(int fd, int for_write, int ms);
int http_handshake_left(double t0, int budget_ms);
const char *http_handshake_timeout_reason(int budget_ms);
int http_socket_resolve_addrs(HttpConnection *conn, const char *host, int port);
void http_socket_arm_attempt(HttpConnection *conn, int idx);
int http_socket_connect_walk(HttpConnection *conn);
long http_conn_write(HttpConnection *conn, const char *buf, size_t len);
long http_conn_read(HttpConnection *conn, char *buf, size_t len);
const char *http_sock_errstr(void);
HttpConnection *http_socket_connect_async(HttpPool *pool, const char *host,
                                          int port, unsigned policy,
                                          HttpConnectInfo *info);

/* TLS backend factory (mbedTLS is the one backend on every platform). */
#if defined(DITTY_TLS_MBEDTLS)
const HttpTlsBackend *http_tls_backend_mbedtls(void);
#endif

#ifdef __cplusplus
}
#endif

#endif /* HTTP_INTERNAL_H */
