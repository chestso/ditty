/* transport.c - transport public API over sockets/TLS
 *
 * Hand-rolled HTTP/1.1 to keep dependencies minimal. Plain HTTP talks
 * straight over BSD sockets / Winsock; TLS is delegated to the backend
 * chosen at configure time (see transport.h). Chunked transfer decoding
 * lives in transport_socket.c alongside the response reader.
 */

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h> /* snprintf — connect/step diagnostics */
#include <gc.h>    /* GC_malloc: request/connection structs hold callback userdata */

#ifdef HAVE_CONFIG_H
#include "config.h" /* HTTP_TLS_* — configure-time backend selection */
#endif

#include "http_internal.h"

#include "http_inflate.h" /* the decoder http_read_body drives when armed */

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h> /* must precede windows.h */
#include <ws2tcpip.h>
#include <windows.h> /* Sleep */
#else
#include <errno.h>
#include <time.h> /* nanosleep */
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/types.h>
#endif

/* The SIGPIPE seam (see sigpipe.h): the handshake step and the TLS
 * close write into the socket too, so a peer that dies there must
 * answer EPIPE like any other failed write. */
#include "http_sigpipe.h"

/* The one clock (clock.h): the handshake budget's t0 stamps and the
 * remaining-budget arithmetic. After the platform headers — clock.h
 * pulls <windows.h> on Windows, and winsock2.h must come first. */
#include "http_clock.h"

/* Full definition lives in transport.c — this file needs field access,
 * so pull it in via the shared connection layout. */
#define HTTP_TRANSPORT_LAYOUT_HERE
#include "http_connection.h"

/* ---------------------------------------------------------------- */

/* ---------------------------------------------------------------- */
/* TLS backend selection                                             */
/* ---------------------------------------------------------------- */

const HttpTlsBackend *http_tls_backend(void)
{
#if defined(DITTY_TLS_MBEDTLS)
    return http_tls_backend_mbedtls();
#else
    return NULL; /* TLS disabled at configure time: plain HTTP only */
#endif
}

/* ---------------------------------------------------------------- */
/* Wire tap: the recording seam                                      */
/* ---------------------------------------------------------------- */

/* Process-global, installed once at startup (http_tls_backend
 * precedent). NULL = recording off: every hook is one pointer
 * check. */
static const HttpWireTap *g_wire_tap;

void http_transport_set_wire_tap(const HttpWireTap *tap)
{
    g_wire_tap = tap;
}

const HttpWireTap *http_wire_tap(void)
{
    return g_wire_tap;
}

void http_wire_tap_connect(const struct HttpConnection *conn, const char *host,
                           int port, HttpTransportMode mode)
{
    if (g_wire_tap && g_wire_tap->on_connect)
        g_wire_tap->on_connect(conn, host, port, mode);
}

void http_wire_tap_request(const struct HttpConnection *conn, const char *method,
                           const char *path, const HttpRequestHeader *headers,
                           size_t n_headers, const char *body, size_t body_len)
{
    if (g_wire_tap && g_wire_tap->on_request)
        g_wire_tap->on_request(conn, method, path, headers, n_headers, body,
                               body_len);
}

void http_wire_tap_response_head(const struct HttpConnection *conn, int status,
                                 const char *status_text,
                                 const char *http_version,
                                 const char *content_type, int chunked,
                                 long long content_length)
{
    if (g_wire_tap && g_wire_tap->on_response_head)
        g_wire_tap->on_response_head(conn, status, status_text, http_version,
                                     content_type, chunked, content_length);
}

void http_wire_tap_response_trailers(const struct HttpConnection *conn)
{
    if (g_wire_tap && g_wire_tap->on_response_trailers)
        g_wire_tap->on_response_trailers(conn);
}

void http_wire_tap_response(const struct HttpConnection *conn, const char *body,
                            size_t body_len)
{
    if (g_wire_tap && g_wire_tap->on_response)
        g_wire_tap->on_response(conn, body, body_len);
}

void http_wire_tap_stream_event(const struct HttpConnection *conn,
                                const char *event, const char *data,
                                size_t data_len)
{
    if (g_wire_tap && g_wire_tap->on_stream_event)
        g_wire_tap->on_stream_event(conn, event, data, data_len);
}

void http_wire_tap_error(const struct HttpConnection *conn, const char *stage,
                         const char *detail)
{
    if (g_wire_tap && g_wire_tap->on_error)
        g_wire_tap->on_error(conn, stage, detail);
}

void http_wire_tap_error_status(const struct HttpConnection *conn,
                                const char *stage, const char *detail,
                                int http_status)
{
    /* The recorder reads the status off the connection's response
     * head (the wire answered — that IS the status); the plain
     * error hook carries the rest. Kept separate so a future tap
     * that wants the status as data has the seam. */
    (void)http_status;
    http_wire_tap_error(conn, stage, detail);
}

/* The UI's connect-walk notice channel (see transport.h). One
 * process-global slot, set around each round by the agent; a wire tap
 * cannot serve it because the debug recorder owns that slot when
 * armed. */
static HttpConnectNoticeFn g_connect_notice;
static void *g_connect_notice_ud;

void http_transport_set_connect_notice(HttpConnectNoticeFn fn, void *ud)
{
    g_connect_notice = fn;
    g_connect_notice_ud = ud;
}

void http_wire_tap_connect_retry(const struct HttpConnection *conn,
                                 const char *host, int port, int idx,
                                 int n_addrs, int family)
{
    if (g_wire_tap && g_wire_tap->on_connect_retry)
        g_wire_tap->on_connect_retry(conn, host, port, idx, n_addrs, family);
    if (g_connect_notice)
        g_connect_notice(g_connect_notice_ud, host, port, idx, n_addrs, family);
}

/* ---------------------------------------------------------------- */
/* Handshake budget arithmetic                                       */
/* ---------------------------------------------------------------- */

/* The handshake's remaining budget, measured from `t0` (a
 * http_monotonic_seconds() stamp the backend takes before its first TLS call):
 * the ms left, 0 when there is NO budget (budget_ms <= 0, the
 * `handshake_timeout = off` spelling — the wait is then the OS
 * default), or -1 when the budget is spent and the backend must fail.
 *
 * A sub-millisecond remainder must NOT truncate to 0: 0 means "no
 * deadline" to http_socket_wait_ready_ms, so a spent budget would read as
 * an unbounded wait. Report 1 ms and wake again instead — the same
 * guard http_socket_wait_ms carries for the connect walk. */
int http_handshake_left(double t0, int budget_ms)
{
    if (budget_ms <= 0)
        return 0;
    double left = (double)budget_ms - (http_monotonic_seconds() - t0) * 1000.0;
    if (left <= 0)
        return -1;
    int ms = (int)left;
    return ms > 0 ? ms : 1;
}

/* A spent handshake budget, named ONE way for every backend, so the
 * four handshake loops cannot spell the same failure four ways. The
 * caller's wrapper adds the "TLS handshake with <host> failed: "
 * prefix. Borrow-until-next-call (the backends read it immediately, in
 * the same single-threaded turn that spent the budget). */
const char *http_handshake_timeout_reason(int budget_ms)
{
    static char buf[64];
    snprintf(buf, sizeof(buf), "timed out after %d ms", budget_ms);
    return buf;
}

/* Address-family vocabulary shared by the walk's diagnostics. */
const char *http_family_name(int family)
{
    if ((family & (HTTP_FAMILY_V4 | HTTP_FAMILY_V6)) ==
        (HTTP_FAMILY_V4 | HTTP_FAMILY_V6))
        return "IPv4+IPv6";
    if (family & HTTP_FAMILY_V6)
        return "IPv6";
    if (family & HTTP_FAMILY_V4)
        return "IPv4";
    return "none";
}

/* Record a failure with its stage tag AND stamp the in-memory detail
 * (the always-set contract keeps running for the UI regardless of
 * recording). */
static void conn_fail(HttpConnection *conn, const char *stage,
                      HttpStatus status, const char *fmt, ...)
{
    if (conn) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(conn->err_detail, sizeof(conn->err_detail), fmt, ap);
        va_end(ap);
        conn->err = status;
    }
    char detail[HTTP_ERR_DETAIL_MAX];
    detail[0] = '\0';
    if (conn)
        snprintf(detail, sizeof(detail), "%s", conn->err_detail);
    http_wire_tap_error(conn, stage, detail);
}

/* ---------------------------------------------------------------- */
/* Connection lifecycle                                              */
/* ---------------------------------------------------------------- */

/* ONE handshake attempt — the whole handshake state machine, and the one
 * place that decides a step may do. http_connection_step comes through
 * here, so "one attempt per step" has one author and the step cannot
 * acquire a wait of its own.
 *
 * It owns three things the four backends used to own four copies of: the
 * budget verdict (http_handshake_left + the one
 * http_handshake_timeout_reason spelling), the context's creation (the
 * first attempt), and the phase exit. It owns NO waiting: the fd is
 * non-blocking, the backend's step reports the direction it needs, and
 * the caller's loop does the rest.
 *
 * On failure the phase leaves HANDSHAKE (or the deadline seam in
 * http_connection_wait_ms would keep reporting "budget spent" and a caller
 * that keeps stepping would never see the end) and the reason lands on
 * the connection, per the always-set contract. */
static HttpStatus conn_handshake_step(HttpConnection *conn)
{
    int budget = conn->handshake_timeout_ms;
    if (http_handshake_left(conn->hs_t0, budget) < 0) {
        conn->phase = HTTP_CONN_IDLE;
        conn_fail(conn, "tls", HTTP_ERR_TLS,
                  "TLS handshake with %s failed: %s", conn->tls_host,
                  http_handshake_timeout_reason(budget));
        return HTTP_ERR_TLS;
    }

    const char *err = NULL;
    if (!conn->tls_ctx) {
        /* First attempt: the context, on the socket the connect walk
         * left connected. */
        conn->tls_ctx = conn->tls->handshake_new(conn->fd, conn->tls_host,
                                                 &err);
        if (!conn->tls_ctx) {
            conn->phase = HTTP_CONN_IDLE;
            conn_fail(conn, "tls", HTTP_ERR_TLS,
                      "TLS handshake with %s failed: %s", conn->tls_host,
                      err ? err : "unknown TLS error");
            return HTTP_ERR_TLS;
        }
    }

    int want = 0; /* zeroed every attempt: see HttpTlsBackend.handshake_step */
    HttpSigpipeGuard sp;
    http_sigpipe_guard_enter(&sp);
    HttpTlsStep st = conn->tls->handshake_step(conn->tls_ctx, &want, &err);
    http_sigpipe_guard_leave(&sp, st == HTTP_TLS_STEP_ERR);
    if (st == HTTP_TLS_STEP_WANT) {
        conn->hs_want_write = want;
        return HTTP_PENDING;
    }
    if (st == HTTP_TLS_STEP_ERR) {
        conn->phase = HTTP_CONN_IDLE;
        conn_fail(conn, "tls", HTTP_ERR_TLS,
                  "TLS handshake with %s failed: %s", conn->tls_host,
                  err ? err : "unknown TLS error");
        return HTTP_ERR_TLS;
    }

    /* Done: the connection is usable, the connect event is on the wire
     * log, and a queued request drains in the SAME step chain. */
    http_wire_tap_connect(conn, conn->tls_host, conn->port, HTTP_TLS);
    conn->hs_want_write = 0;
    conn->phase = conn->req_len > 0 ? HTTP_CONN_SENDING : HTTP_CONN_IDLE;
    if (conn->phase == HTTP_CONN_SENDING)
        return http_socket_step_send(conn);
    return HTTP_OK;
}

/* The TLS-asked-but-no-backend guard, shared by the two connects: the
 * same status, the same detail text, the same pre-connection error
 * line (no conn to correlate to). Returns 1 when the caller must
 * fail. */
static int tls_backend_guard(HttpTransportMode mode, HttpConnectInfo *info)
{
    if (mode != HTTP_TLS || http_tls_backend())
        return 0;
    if (info) {
        info->status = HTTP_ERR_TLS;
        snprintf(info->detail, sizeof(info->detail),
                 "TLS requested but no TLS backend is compiled in "
                 "(configure with a TLS backend or use http://)");
    }
    http_wire_tap_error(NULL, "tls", info ? info->detail : "");
    return 1;
}

HttpConnection *http_connect_async_policy(const char *host, int port,
                                          HttpTransportMode mode,
                                          unsigned policy,
                                          HttpConnectInfo *info,
                                          HttpPool *pool)
{
    if (tls_backend_guard(mode, info))
        return NULL;
    /* The TLS handshake is a PHASE of the step machine (one attempt
     * per step, the direction the backend asks for): the connect walk
     * and the handshake both stay off the UI thread here. */
    HttpConnection *conn =
        http_socket_connect_async(pool, host, port, policy, info);
    if (!conn) {
        http_wire_tap_error(NULL, "connect", info ? info->detail : "");
        return NULL;
    }
    if (mode == HTTP_TLS) {
        conn->tls = http_tls_backend();
        /* tls_ctx is created by http_connection_step on completion. */
    }
    return conn;
}

HttpConnection *http_connect_async(const char *host, int port,
                                   HttpTransportMode mode,
                                   HttpConnectInfo *info)
{
    return http_connect_async_policy(host, port, mode, 0, info, NULL);
}

const char *http_connection_last_error(const HttpConnection *conn)
{
    return conn ? conn->err_detail : "";
}

HttpStatus http_connection_error_status(const HttpConnection *conn)
{
    if (!conn)
        return HTTP_ERR_SOCKET;
    return conn->err != HTTP_OK ? conn->err : HTTP_ERR_CLOSED;
}

HttpConnPhase http_connection_phase(const HttpConnection *conn)
{
    return conn ? (HttpConnPhase)conn->phase : HTTP_CONN_IDLE;
}

HttpSource http_connection_source(HttpConnection *conn)
{
    /* A connection's handle is always a socket: a descriptor on
     * POSIX, a Windows SOCKET (which WSAEventSelect binds). */
#ifdef _WIN32
    HttpSource i = { -1, 0, HTTP_SRC_SOCKET };
#else
    HttpSource i = { -1, 0, HTTP_SRC_FD };
#endif
    if (!conn || conn->fd < 0)
        return i;
    i.handle = (intptr_t)conn->fd;
    switch (conn->phase) {
    case HTTP_CONN_CONNECTING:
        i.flags = HTTP_IO_WRITE; /* writability = completion */
        break;
    case HTTP_CONN_HANDSHAKE:
        /* The backend's declared direction, and nothing else. A
         * connected socket is writable almost always, so a standing
         * WRITE here would busy-loop the runtime; READ is the safe
         * default a backend that reported nothing gets. */
        i.flags = conn->hs_want_write ? HTTP_IO_WRITE : HTTP_IO_READ;
        break;
    case HTTP_CONN_SENDING:
        /* Both: the server may start replying mid-send; the send
         * drains on writability. */
        i.flags = HTTP_IO_READ | HTTP_IO_WRITE;
        break;
    case HTTP_CONN_READING:
    case HTTP_CONN_IDLE:
    default:
        /* READING with a request on the wire: wait for the response.
         * IDLE after the connect completed with no request queued:
         * nothing to wait for — READ would busy-loop on EOF. */
        i.flags = conn->phase == HTTP_CONN_READING ? HTTP_IO_READ : 0;
        if (i.flags == 0)
            i.handle = -1;
        break;
    }
    return i;
}

HttpStatus http_connection_step(HttpConnection *conn)
{
    if (!conn || conn->fd < 0)
        return HTTP_ERR_SOCKET;

    switch (conn->phase) {
    case HTTP_CONN_CONNECTING:
    {
        /* Bounded address walk: the attempt at conn_addr_idx is
         * probed (1 = connected, 0 = in flight, -1 = failed). An
         * in-flight attempt that has burned the per-address budget
         * (a black-holed address: no RST, no SYN-ACK — an IPv6
         * address on an IPv4-only network) is abandoned for the next
         * one; the walk reports that with a tap notice, so the UI can
         * say something instead of going silent for a minute. */
        int w = http_socket_connect_walk(conn);
        if (w == 0)
            return HTTP_PENDING;
        if (w < 0) {
            char detail[HTTP_ERR_DETAIL_MAX];
            snprintf(detail, sizeof(detail), "%s",
                     conn->err_detail[0] ? conn->err_detail : "connect failed");
            /* The walk is over: leave CONNECTING, or the deadline seam
             * (http_connection_wait_ms) keeps reporting "budget spent" and
             * a caller that keeps stepping would never see the end. */
            conn->phase = HTTP_CONN_IDLE;
            conn_fail(conn, "connect", HTTP_ERR_SOCKET, "%s", detail);
            return HTTP_ERR_SOCKET;
        }
        /* Connect complete: the address walk's part is over (no probe
         * target), and the next phase takes over — the TLS handshake's
         * first attempt here, or the queued request's first drain. The
         * bare hostname (no port) is what the handshake uses: SNI/cert
         * verification. */
        conn->addr_len = 0;
        if (conn->tls) {
            conn->phase = HTTP_CONN_HANDSHAKE;
            conn->hs_t0 = http_monotonic_seconds();
            conn->hs_want_write = 0;
            return conn_handshake_step(conn);
        }
        http_wire_tap_connect(conn, conn->tls_host, conn->port,
                              HTTP_PLAIN);
        conn->phase = conn->req_len > 0 ? HTTP_CONN_SENDING : HTTP_CONN_IDLE;
        if (conn->phase == HTTP_CONN_SENDING)
            return http_socket_step_send(conn);
        return HTTP_OK;
    }
    case HTTP_CONN_HANDSHAKE:
        /* ONE attempt (see conn_handshake_step): PENDING means the loop
         * waits on the interest http_connection_source now declares, and
         * http_connection_wait_ms hands it the budget as a deadline. */
        return conn_handshake_step(conn);
    case HTTP_CONN_SENDING:
        return http_socket_step_send(conn);
    case HTTP_CONN_READING:
        return HTTP_OK; /* caller drives http_read_body */
    default:
        return HTTP_OK; /* IDLE: nothing in flight */
    }
}

/* The reuse verdict: the RESPONSE's, never a caller's guess. A
 * connection is reusable only when the body reached a real FRAMING
 * end (derived — http_socket_body_framing_end), nothing failed, the
 * response allowed it (reuse_ok, computed inline in parse_head), and
 * no bytes sit undelivered. Callers hand the connection back and this
 * decides; there is no boolean for a caller to get wrong. */
int http_connection_reusable(const HttpConnection *conn)
{
    if (!conn || conn->fd < 0 || conn->err != HTTP_OK)
        return 0;
    if (!http_socket_body_framing_end(conn))
        return 0;
    return conn->reuse_ok && conn->pending_len == 0 &&
           conn->scratch_len == 0;
}

/* ---------------------------------------------------------------- */
/* Connection allocation + keep-alive pool                           */
/* ---------------------------------------------------------------- */

long http_conn_seq;

long http_next_conn_id(void)
{
    return ++http_conn_seq;
}

void http_connection_close_channel(HttpConnection *conn)
{
    if (!conn)
        return;
    if (conn->tls_ctx && conn->tls && conn->tls->close) {
        /* The close is a write (a close_notify record), and the peer
         * may be gone: guarded with `failed` = 1 because the vtable's
         * close returns void. Nothing else can have posted SIGPIPE
         * while the mask is on, so the drain is exactly what keeps a
         * dead peer from killing us on the way out. */
        HttpSigpipeGuard sp;
        http_sigpipe_guard_enter(&sp);
        conn->tls->close(conn->tls_ctx);
        http_sigpipe_guard_leave(&sp, 1);
    }
    conn->tls_ctx = NULL;
    conn->tls = NULL;
    if (conn->fd >= 0)
        http_socket_shutdown(conn->fd);
    conn->fd = -1;
}

void http_connection_destroy_buffers(HttpConnection *conn)
{
    if (!conn)
        return;
    http_connection_close_channel(conn);
    http_inflate_free(conn->gz);
    conn->gz = NULL;
    free(conn->req_buf);
    conn->req_buf = NULL;
    conn->req_len = conn->req_off = conn->req_cap = 0;
    free(conn->head);
    conn->head = NULL;
    conn->head_len = conn->head_cap = 0;
}

/* Recycle a finished connection: close the channel, drop per-exchange
 * state, keep the request/head buffer capacities, and push the struct
 * onto the pool's free list. This is the memory-reuse seam for the
 * connection and its buffers. */
void http_connection_recycle(HttpPool *pool, HttpConnection *conn)
{
    if (!conn)
        return;
    http_connection_close_channel(conn);
    http_inflate_free(conn->gz);
    conn->gz = NULL;

    char *req_buf = conn->req_buf;
    size_t req_cap = conn->req_cap;
    char *head = conn->head;
    size_t head_cap = conn->head_cap;
    memset(conn, 0, sizeof(*conn));
    conn->fd = -1;
    conn->req_buf = req_buf;
    conn->req_cap = req_cap;
    conn->head = head;
    conn->head_cap = head_cap;
    conn->resp.content_len = -1;
    conn->phase = HTTP_CONN_IDLE;
    if (pool) {
        conn->free_next = pool->free_conns;
        pool->free_conns = conn;
    }
}

HttpConnection *http_connection_alloc(HttpPool *pool, const char *host,
                                      int port, unsigned policy)
{
    HttpConnection *conn = NULL;
    if (pool && pool->free_conns) {
        conn = pool->free_conns;
        pool->free_conns = conn->free_next;
        conn->free_next = NULL;
    } else {
        conn = GC_malloc(sizeof(*conn));
        if (!conn)
            return NULL;
    }
    conn->fd = -1;
    conn->port = port;
    conn->connect_policy = policy;
    conn->connect_timeout_ms =
        pool ? pool->connect_timeout_ms : HTTP_CONNECT_ATTEMPT_MS;
    conn->handshake_timeout_ms =
        pool ? pool->handshake_timeout_ms : HTTP_HANDSHAKE_TIMEOUT_MS;
    conn->keepalive = pool ? pool->keepalive : 0;
    conn->conn_id = http_next_conn_id();
    conn->xchg = 0;
    conn->phase = HTTP_CONN_IDLE;
    conn->resp.content_len = -1;
    conn->resp.status = 0;
    conn->resp.chunked = 0;
    conn->resp.content_type[0] = '\0';
    conn->err = HTTP_OK;
    conn->err_detail[0] = '\0';
    conn->req_len = conn->req_off = 0;
    conn->head_len = conn->scratch_len = conn->pending_len = 0;
    snprintf(conn->tls_host, sizeof(conn->tls_host), "%s", host ? host : "");
    return conn;
}

static int pool_key_matches(const HttpConnection *c, const char *host, int port,
                            HttpTransportMode mode, unsigned policy)
{
    if (c->port != port)
        return 0;
    if ((mode == HTTP_TLS) != (c->tls != NULL))
        return 0;
    if (c->connect_policy != policy)
        return 0;
    return strcmp(c->tls_host, host ? host : "") == 0;
}

static int pool_window_ms(const HttpPool *pool, const HttpConnection *conn)
{
    int ms = pool->keepalive_idle_ms;
    if (conn->ka_hint_s > 0) {
        int hint = conn->ka_hint_s * 1000 - HTTP_KEEPALIVE_HINT_MARGIN_MS;
        if (hint < ms)
            ms = hint > 0 ? hint : 0;
    }
    return ms;
}

void http_pool_init(HttpPool *pool, const HttpClientConfig *cfg)
{
    if (!pool)
        return;
    memset(pool, 0, sizeof(*pool));
    pool->connect_timeout_ms = (cfg && cfg->connect_timeout_ms > 0)
                                   ? cfg->connect_timeout_ms
                                   : HTTP_CONNECT_ATTEMPT_MS;
    if (!cfg || cfg->handshake_timeout_ms == 0)
        pool->handshake_timeout_ms = HTTP_HANDSHAKE_TIMEOUT_MS;
    else if (cfg->handshake_timeout_ms < 0)
        pool->handshake_timeout_ms = 0; /* off */
    else
        pool->handshake_timeout_ms = cfg->handshake_timeout_ms;
    pool->keepalive = cfg ? (cfg->keepalive != 0) : 0;
    pool->keepalive_idle_ms = (cfg && cfg->keepalive_idle_ms > 0)
                                  ? cfg->keepalive_idle_ms
                                  : HTTP_KEEPALIVE_IDLE_MS;
}

HttpConnection *http_pool_acquire(HttpPool *pool, const char *host, int port,
                                  HttpTransportMode mode, unsigned policy,
                                  HttpConnectInfo *info)
{
    if (info) {
        info->status = HTTP_OK;
        info->detail[0] = '\0';
    }
    if (pool && host && pool->keepalive) {
        double now = http_monotonic_seconds();
        for (int i = 0; i < HTTP_POOL_SLOTS; i++) {
            HttpConnection *c = pool->slots[i].conn;
            if (!c || !pool_key_matches(c, host, port, mode, policy))
                continue;
            double idle_ms = (now - pool->slots[i].idle_at) * 1000.0;
            if (idle_ms > (double)pool_window_ms(pool, c))
                continue; /* outside the window: leave it, evict later */
            /* Pop: IDLE, already handshaken, non-blocking, xchg keeps
             * counting; a stale one is repaired by the redial on the
             * first failed exchange. */
            pool->slots[i].conn = NULL;
            pool->slots[i].idle_at = 0;
            c->redial_ok = 1;
            return c;
        }
    }
    return http_connect_async_policy(host, port, mode, policy, info, pool);
}

void http_pool_release(HttpPool *pool, HttpConnection *conn)
{
    if (!conn)
        return;
    if (!pool) {
        http_connection_close(conn);
        return;
    }
    if (pool->keepalive && http_connection_reusable(conn)) {
        int same = -1, free_slot = -1, oldest = 0;
        for (int i = 0; i < HTTP_POOL_SLOTS; i++) {
            if (!pool->slots[i].conn) {
                if (free_slot < 0)
                    free_slot = i;
                continue;
            }
            if (pool_key_matches(
                    pool->slots[i].conn, conn->tls_host, conn->port,
                    conn->tls ? HTTP_TLS : HTTP_PLAIN,
                    conn->connect_policy)) {
                same = i; /* one idle conn per key: the older one goes */
                break;
            }
        }
        int target;
        if (same >= 0) {
            http_connection_recycle(pool, pool->slots[same].conn);
            target = same;
        } else if (free_slot >= 0) {
            target = free_slot;
        } else {
            for (int i = 1; i < HTTP_POOL_SLOTS; i++)
                if (pool->slots[i].idle_at < pool->slots[oldest].idle_at)
                    oldest = i;
            http_connection_recycle(pool, pool->slots[oldest].conn);
            target = oldest;
        }
        /* The verdict is derived, not the phase; IDLE is what an
         * acquired-but-not-yet-queued connection reports (interest
         * 0) until its next request flips it to SENDING. */
        conn->phase = HTTP_CONN_IDLE;
        pool->slots[target].conn = conn;
        pool->slots[target].idle_at = http_monotonic_seconds();
        return;
    }
    http_connection_recycle(pool, conn);
}

void http_pool_flush(HttpPool *pool)
{
    if (!pool)
        return;
    for (int i = 0; i < HTTP_POOL_SLOTS; i++) {
        if (pool->slots[i].conn) {
            http_connection_recycle(pool, pool->slots[i].conn);
            pool->slots[i].conn = NULL;
        }
        pool->slots[i].idle_at = 0;
    }
}

void http_pool_destroy(HttpPool *pool)
{
    if (!pool)
        return;
    http_pool_flush(pool);
    HttpConnection *c = pool->free_conns;
    while (c) {
        HttpConnection *next = c->free_next;
        http_connection_destroy_buffers(c);
        c->free_next = NULL;
        c = next;
    }
    pool->free_conns = NULL;
}

size_t http_response_headers_copy(const HttpConnection *conn,
                                  HttpResponseHeader *out, size_t cap)
{
    if (!conn || !out || cap == 0)
        return 0;
    size_t n = conn->resp_hdr_n < cap ? conn->resp_hdr_n : cap;
    memcpy(out, conn->resp_hdrs, n * sizeof(HttpResponseHeader));
    return n;
}

HttpStatus http_request_queue(HttpConnection *conn, const char *method,
                              const char *path,
                              const HttpRequestHeader *headers,
                              size_t n_headers, const char *body,
                              size_t body_len)
{
    if (!conn)
        return HTTP_ERR_PROTOCOL;
    /* One exchange at a time on one socket: a connection that is
     * neither fresh (CONNECTING/HANDSHAKE — the caller queues before
     * the dial completes and the step machine drains it in order) nor
     * idle-after-a-complete-exchange refuses a queue. An exchange
     * still in flight (SENDING, or READING with an unread body) would
     * interleave two exchanges on one wire. */
    if (conn->phase == HTTP_CONN_SENDING ||
        (conn->phase == HTTP_CONN_READING &&
         !http_socket_body_framing_end(conn))) {
        conn_fail(conn, "queue", HTTP_ERR_PROTOCOL,
                  "queue refused: an exchange is still in flight");
        return HTTP_ERR_PROTOCOL;
    }
    HttpStatus st = http_socket_request_queue(conn, method, path,
                                              headers, n_headers, body,
                                              body_len);
    if (st != HTTP_OK)
        return st;
    /* Correlation now, and only on success: the (conn, xchg) pair the
     * head/stream/error lines will carry exists for a request that
     * was actually queued. The event still carries the app's
     * constructed headers — serialization only copied them. */
    conn->xchg++;
    http_wire_tap_request(conn, method, path, headers, n_headers, body,
                          body_len);
    /* A CONNECTED socket is fed here, never by a readiness event. A
     * queue that leaves `SENDING` with the request still unsent tells
     * the loop to wait for writability — and on Windows that wait can
     * never end: WSAEventSelect's FD_WRITE is EDGE-triggered (the
     * socket's FIRST connect, or a send that hit WSAEWOULDBLOCK and
     * later succeeded), so a pooled socket that connected rounds ago
     * signals nothing, and nothing was sent so FD_READ cannot fire
     * either. The round then sat until its inactivity deadline aborted
     * it (`no response for 10000 ms`) — the first request after every
     * tool phase, i.e. the first one on a reused connection. POSIX's
     * level-triggered poll masked it: a writable socket is ready at
     * once. This is the rule for the step drive, so `PENDING` from here
     * means exactly what it means elsewhere: a real would-block (room is
     * a genuine event), or a stale-reuse redial in flight. A fresh dial
     * is not drained: its phase is CONNECTING/HANDSHAKE and the step
     * machine owns it. */
    if (conn->phase == HTTP_CONN_SENDING)
        st = http_connection_step(conn);
    return st;
}

void http_connection_close(HttpConnection *conn)
{
    if (!conn)
        return;
    http_connection_destroy_buffers(conn);
}

const HttpResponse *http_response(const HttpConnection *conn)
{
    return conn ? &conn->resp : NULL;
}

/* Case-insensitive ASCII name equality (no strcasecmp: the house style
 * hand-rolls it, chat_app.c's precedent, so no platform shim is
 * needed). */
static int hdr_name_eq(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        char ca = *a;
        char cb = *b;
        if (ca >= 'A' && ca <= 'Z')
            ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z')
            cb = (char)(cb - 'A' + 'a');
        if (ca != cb)
            return 0;
    }
    return *a == *b;
}

const char *http_response_header(const HttpConnection *conn, const char *name)
{
    if (!conn || !name)
        return NULL;
    for (size_t i = 0; i < conn->resp_hdr_n; i++)
        if (hdr_name_eq(conn->resp_hdrs[i].name, name))
            return conn->resp_hdrs[i].value;
    return NULL;
}

/* ---------------------------------------------------------------- */
/* The content-decoded exchange (the decoder rides below http_read_body) */
/* ---------------------------------------------------------------- */

/* Classify and stamp an inflater reason (the always-set contract): OOM maps to
 * ERR_NOMEM; everything else is a protocol violation — the peer answered with
 * something this build refuses to decode. Borrowed statics from the module. */
static void gz_stamp_error(HttpConnection *conn, const char *why)
{
    conn->err = strcmp(why ? why : "", HTTP_INFLATE_E_OOM) == 0
                    ? HTTP_ERR_NOMEM
                    : HTTP_ERR_PROTOCOL;
    snprintf(conn->err_detail, sizeof(conn->err_detail), "%s",
             why ? why : "content decode failed");
    http_wire_tap_error(conn, "body", conn->err_detail);
}

/* Compressed bytes handed to the inflater per feed. */
#define HTTP_INFLATE_SLICE 64u

/* One read step of an ARMED (gzip- or deflate-encoded) exchange. The untouched inner reader
 * keeps every framing verdict correct — Content-Length counts COMPRESSED octets,
 * chunked de-chunks — and here its returned bytes are wire bytes: they are fed
 * to the decoder, and the caller receives decoded output. Decoded bytes the
 * decoder holds between calls stay held (the caller's buffer pace never bounds
 * them); finish() runs once at the framing end and verifies the stream ended
 * where it should. The same vocabulary as http_read_body: >0 data, 0 complete,
 * -1 error (stamped + tapped), -2 would-block (only when nothing was produced).
 */
static long gz_exchange(HttpConnection *conn, char *buf, size_t buf_len)
{
    size_t prod = 0; /* decoded bytes handed over THIS call */
    const char *ier = NULL;
    for (;;) {
        long d = http_inflate_drain(conn->gz, (uint8_t *)buf + prod,
                                    buf_len - prod, &ier);
        if (d < 0) {
            gz_stamp_error(conn, ier);
            return -1;
        }
        if (d > 0) {
            prod += (size_t)d;
            if (prod == buf_len)
                return (long)prod;
            continue; /* drain again: the decoder may hold more */
        }
        /* Nothing held over: either verified-complete or input-needed. */
        if (conn->gz_end_checked)
            return (long)prod;
        if (conn->gz_stage_off < conn->gz_stage_len) {
            /* A small slice bounds what one feed can decode to about
             * 66 KB (DEFLATE expands at most 1032:1). */
            size_t slice = conn->gz_stage_len - conn->gz_stage_off;
            if (slice > HTTP_INFLATE_SLICE)
                slice = HTTP_INFLATE_SLICE;
            if (http_inflate_feed(conn->gz,
                                  conn->gz_stage + conn->gz_stage_off, slice,
                                  &ier)) {
                gz_stamp_error(conn, ier);
                return -1;
            }
            conn->gz_stage_off += slice;
            continue;
        }
        long n = http_socket_read_body(conn, (char *)conn->gz_stage,
                                       sizeof(conn->gz_stage));
        if (n == HTTP_READ_WOULD_BLOCK)
            return prod > 0 ? (long)prod : HTTP_READ_WOULD_BLOCK;
        if (n < 0)
            return -1; /* the inner stamped and tapped its own reason */
        if (n == 0) {
            /* Framing end: verify the stream ONCE, then hand over whatever
             * remains (a re-entry after this returns 0 forever — the
             * exchange is complete). */
            if (http_inflate_finish(conn->gz, &ier)) {
                gz_stamp_error(conn, ier);
                return -1;
            }
            conn->gz_end_checked = 1;
            continue;
        }
        conn->gz_stage_len = (size_t)n;
        conn->gz_stage_off = 0;
        /* loop: feed the staged bytes slice by slice */
    }
}

long http_read_body(HttpConnection *conn, char *buf, size_t buf_len)
{
    if (!conn || !buf || buf_len == 0)
        return -1;
    if (conn->gz)
        return gz_exchange(conn, buf, buf_len);
    long n = http_socket_read_body(conn, buf, buf_len);
    /* A head parsed INSIDE this call can arm the gzip decoder and leave
     * the compressed body bytes pending in scratch. Re-drive the wrapper
     * here so WOULD-BLOCK only ever means "nothing buffered, wait for the
     * fd": the event loop may never see another FD_READ (the head parse
     * already consumed every byte from the socket). */
    if (n == HTTP_READ_WOULD_BLOCK && conn->gz)
        return gz_exchange(conn, buf, buf_len);
    return n;
}

HttpStatus http_connection_read_head(HttpConnection *conn)
{
    return http_socket_head_step(conn);
}

int http_connection_fd(HttpConnection *conn)
{
    return http_socket_fd(conn);
}

int http_connection_wait_ms(const HttpConnection *conn)
{
    return http_socket_wait_ms(conn);
}

int http_socket_source_kind(void)
{
#ifdef _WIN32
    return HTTP_SRC_SOCKET;
#else
    return HTTP_SRC_FD;
#endif
}

#ifdef _WIN32
/* The mixed-set poll slice: a Windows wait set holding both sockets and
 * waitable handles cannot be waited on in one call, so the sockets get
 * the select and the handles are polled between slices (≤ 20 wakeups/s,
 * only while a background job is live). */
#define HTTP_SRC_MIXED_SLICE_MS 50

/* The set-size bound: the source pool is 32 (nacre's TUI_IO_SOURCE_MAX),
 * and WaitForMultipleObjects refuses more than 64. */
#define HTTP_SRC_WAIT_MAX 64

/* select() over the socket sources of `set`: 0 = ready, 1 = timed out
 * (or interrupted, which the caller re-loops), -1 = error / nothing to
 * wait on. */
static int wait_sockets_w32(const HttpSource *const *set, size_t n,
                            int timeout_ms)
{
    fd_set r, w, e;
    FD_ZERO(&r);
    FD_ZERO(&w);
    FD_ZERO(&e);
    int has_r = 0, has_w = 0;
    for (size_t i = 0; i < n; i++) {
        if (set[i]->handle < 0 || set[i]->flags == 0)
            continue;
        if (set[i]->flags & HTTP_IO_READ) {
            FD_SET((SOCKET)set[i]->handle, &r);
            has_r = 1;
        }
        if (set[i]->flags & HTTP_IO_WRITE) {
            FD_SET((SOCKET)set[i]->handle, &w);
            /* A failed non-blocking connect is signalled in
             * EXCEPT_FD on Winsock, not in the write set: a refused /
             * black-holed connect would otherwise wait for the budget
             * instead of waking the step that names the failure. */
            FD_SET((SOCKET)set[i]->handle, &e);
            has_w = 1;
        }
    }
    if (!has_r && !has_w)
        return -1;
    struct timeval tv;
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    int rc = select(0, has_r ? &r : NULL, has_w ? &w : NULL,
                    has_w ? &e : NULL, &tv);
    if (rc > 0)
        return 0;
    if (rc == 0)
        return 1;
    /* A WSAEINTR (a console event, a signal) is a spurious wake: report
     * it as a timeout and let the caller's loop come back. */
    return WSAGetLastError() == WSAEINTR ? 1 : -1;
}
#endif

/* Blocking wait for the first ready source in `set`, up to `timeout_ms`:
 * 0 = a source is ready, 1 = timeout, -1 = error / nothing to wait on.
 * Every kind is handled — a POSIX fd, a Windows SOCKET, a Windows
 * HANDLE (a job's auto-reset event).  This is the ONE readiness wait for
 * the BLOCKING drives (ask mode's turn pump, a tool's direct-call pump,
 * a one-shot fetch); the event-driven path never reaches it (nacre owns
 * that wait).  A timeout is a normal answer, not a failure: the caller
 * loops and re-checks its deadline, which is what keeps a silent peer
 * (and a silent child) bounded. */
int http_source_wait_any(const HttpSource *set, size_t n, int timeout_ms)
{
    if (!set || n == 0 || timeout_ms < 0)
        return -1;

#ifdef _WIN32
    /* A Windows set can hold SOCKETs and waitable HANDLEs at once, and
     * NO single call waits on both (select takes no events,
     * WaitForMultipleObjects takes no sockets).  All-sockets and
     * all-handles get one call each; a MIXED set gives the sockets a
     * slice of select and polls the handles between slices — the
     * streaming path keeps its immediate wakeups, and a job's event
     * (which only needs "the child must not block") is serviced at
     * ≤ HTTP_SRC_MIXED_SLICE_MS. */
    if (n > HTTP_SRC_WAIT_MAX)
        return -1;
    HANDLE hs[HTTP_SRC_WAIT_MAX];
    const HttpSource *socks[HTTP_SRC_WAIT_MAX];
    size_t nh = 0, ns = 0;
    for (size_t i = 0; i < n; i++) {
        if (set[i].handle < 0 || set[i].flags == 0)
            continue;
        if (set[i].kind == HTTP_SRC_HANDLE)
            hs[nh++] = (HANDLE)set[i].handle;
        else
            socks[ns++] = &set[i];
    }
    if (nh == 0 && ns == 0)
        return -1;
    if (nh == 0)
        return wait_sockets_w32(socks, ns, timeout_ms);
    if (ns == 0) {
        DWORD w = WaitForMultipleObjects((DWORD)nh, hs, FALSE,
                                         (DWORD)timeout_ms);
        if (w == WAIT_TIMEOUT)
            return 1;
        return w == WAIT_FAILED ? -1 : 0;
    }
    int left = timeout_ms;
    for (;;) {
        int slice = left < HTTP_SRC_MIXED_SLICE_MS ? left : HTTP_SRC_MIXED_SLICE_MS;
        int rc = wait_sockets_w32(socks, ns, slice);
        if (rc == 0)
            return 0;
        if (rc < 0)
            return -1;
        DWORD w = WaitForMultipleObjects((DWORD)nh, hs, FALSE, 0);
        if (w != WAIT_TIMEOUT)
            return w == WAIT_FAILED ? -1 : 0;
        if (left <= slice)
            return 1; /* the budget is spent */
        left -= slice;
    }
#else
    /* POSIX: every kind is a pollable descriptor, so the set is native
     * and the wait is exact (the pool is 32 sources, far under
     * FD_SETSIZE). The sets and the timeout are rebuilt on every EINTR
     * retry: select(2) leaves both in an unspecified state when a
     * signal interrupts it, so reusing them could drop a descriptor or
     * shorten the budget. */
    double end = http_monotonic_seconds() + (double)timeout_ms / 1000.0;
    for (;;) {
        fd_set r, w;
        FD_ZERO(&r);
        FD_ZERO(&w);
        int maxfd = -1;
        int any = 0;
        for (size_t i = 0; i < n; i++) {
            if (set[i].handle < 0 || set[i].flags == 0)
                continue;
            int fd = (int)set[i].handle;
            if (set[i].flags & HTTP_IO_READ)
                FD_SET(fd, &r);
            if (set[i].flags & HTTP_IO_WRITE)
                FD_SET(fd, &w);
            if (fd > maxfd)
                maxfd = fd;
            any = 1;
        }
        if (!any)
            return -1;
        int left = http_until_ms(end);
        struct timeval tv;
        tv.tv_sec = left / 1000;
        tv.tv_usec = (left % 1000) * 1000;
        int rc = select(maxfd + 1, &r, &w, NULL, &tv);
        if (rc > 0)
            return 0;
        if (rc == 0)
            return 1;
        if (errno != EINTR)
            return -1;
        if (http_until_ms(end) == 0)
            return 1; /* the budget ran out while the signal landed */
    }
#endif
}

/* Nothing to wait on: handle -1, no interest. The kind is irrelevant
 * with no handle (nacre and http_source_wait_any both skip the entry). */
HttpSource http_source_none(void)
{
    HttpSource s = { -1, 0, HTTP_SRC_FD };
    return s;
}

static void drive_sleep_ms(int ms)
{
    if (ms <= 0)
        return;
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
#endif
}

void http_drive_run(const HttpDrive *d)
{
    if (!d || !d->step)
        return;
    for (;;) {
        if (!d->step(d->ctx))
            return;
        int wait = d->wait_ms ? d->wait_ms(d->ctx) : -1;
        if (wait == 0)
            continue; /* due now: step again */
        HttpSource set[HTTP_DRIVE_WAIT_SOURCES];
        size_t n = 0;
        if (d->fill)
            n = d->fill(d->ctx, set, HTTP_DRIVE_WAIT_SOURCES);
        if (n > 0) {
            int to = wait > 0 ? wait : HTTP_DRIVE_IDLE_CAP_MS;
            if (to > HTTP_DRIVE_IDLE_CAP_MS)
                to = HTTP_DRIVE_IDLE_CAP_MS;
            http_source_wait_any(set, n, to);
        } else {
            int ms = wait > 0 && wait < HTTP_DRIVE_POLL_MS ? wait
                                                           : HTTP_DRIVE_POLL_MS;
            drive_sleep_ms(ms);
        }
        if (d->after_wait)
            d->after_wait(d->ctx);
    }
}
