/* http_transport.c - connection lifecycle, keep-alive pool, step machine
 *
 * Hand-rolled HTTP/1.1 over BSD sockets / Winsock; TLS goes through
 * libditty's TLS client. Request serialization and HTTP/1.1 + chunked
 * response framing live in http_socket.c.
 */

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h> /* snprintf — connect/step diagnostics */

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

/* The one clock: the handshake budget's t0 stamps and the
 * remaining-budget arithmetic. After the platform headers —
 * ditty_clock.h pulls <windows.h> on Windows, and winsock2.h must
 * come first. */
#include "ditty_clock.h"

/* Shared connection layout; this file needs field access. */
#include "http_connection.h"

/* ---------------------------------------------------------------- */

/* ---------------------------------------------------------------- */
/* Handshake budget arithmetic                                       */
/* ---------------------------------------------------------------- */

/* The handshake's remaining budget, measured from `t0` (a
 * ditty_monotonic_seconds() stamp the backend takes before its first TLS call):
 * the ms left, 0 when there is NO budget (budget_ms <= 0, the
 * `handshake_timeout = off` spelling — the wait is then the OS
 * default), or -1 when the budget is spent and the backend must fail.
 *
 * A sub-millisecond remainder must NOT truncate to 0: 0 means "no
 * deadline" to the wait seam, so a spent budget would read as an
 * unbounded wait. Report 1 ms and wake again instead — the same guard
 * http_socket_wait_ms carries for the connect walk. */
int http_handshake_left(double t0, int budget_ms)
{
    if (budget_ms <= 0)
        return 0;
    double left = (double)budget_ms - (ditty_monotonic_seconds() - t0) * 1000.0;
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

/* Record a failure and stamp the in-memory detail. */
static void conn_fail(HttpConnection *conn, HttpStatus status, const char *fmt,
                      ...)
{
    if (conn) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(conn->err_detail, sizeof(conn->err_detail), fmt, ap);
        va_end(ap);
        conn->err = status;
    }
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
    char err[160] = "";
    const char *why = NULL;
    if (http_handshake_left(conn->hs_t0, conn->handshake_timeout_ms) < 0) {
        why = http_handshake_timeout_reason(conn->handshake_timeout_ms);
    } else if (!conn->tls) {
        DittyTlsConfig *cfg = conn->tls_config;
        if (!cfg && conn->pool) {
            if (!conn->pool->default_tls)
                conn->pool->default_tls =
                    ditty_tls_config_new(NULL, err, sizeof(err));
            cfg = conn->pool->default_tls;
        }
        if (!cfg) {
            why = err[0] ? err : "missing TLS config";
        } else {
            conn->tls = ditty_tls_new(cfg, conn->fd, conn->tls_host, err,
                                      sizeof(err));
            if (!conn->tls)
                why = err[0] ? err : "TLS setup failed";
        }
    }
    if (!why) {
        DittyTlsStatus st = ditty_tls_handshake(conn->tls);
        if (st == DITTY_TLS_WANT_READ || st == DITTY_TLS_WANT_WRITE) {
            conn->want = st == DITTY_TLS_WANT_WRITE ? HTTP_IO_WRITE
                                                    : HTTP_IO_READ;
            return HTTP_PENDING;
        }
        if (st != DITTY_TLS_OK)
            why = *ditty_tls_error(conn->tls) ? ditty_tls_error(conn->tls)
                                              : "connection closed";
    }
    if (why) {
        conn->phase = HTTP_CONN_IDLE;
        conn_fail(conn, HTTP_ERR_TLS, "TLS handshake with %s failed: %s",
                  conn->tls_host, why);
        return HTTP_ERR_TLS;
    }
    conn->phase = conn->req.len > 0 ? HTTP_CONN_SENDING : HTTP_CONN_IDLE;
    if (conn->phase == HTTP_CONN_SENDING)
        return http_socket_step_send(conn);
    return HTTP_OK;
}

/* The TLS-asked-but-no-backend guard: the same status and the same
 * detail text. Returns 1 when the caller must fail. */
static int tls_backend_guard(HttpTransportMode mode, HttpConnectInfo *info)
{
    if (mode != HTTP_TLS || ditty_tls_backend())
        return 0;
    if (info) {
        info->status = HTTP_ERR_TLS;
        snprintf(info->detail, sizeof(info->detail),
                 "TLS requested but no TLS backend is compiled in "
                 "(configure with a TLS backend or use http://)");
    }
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
    if (!conn)
        return NULL;
    conn->use_tls = mode == HTTP_TLS;
    return conn;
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
    HttpSource s = http_source_none();
#ifdef _WIN32
    s.kind = HTTP_SRC_SOCKET;
#endif
    if (!conn)
        return s;
    switch (conn->phase) {
    case HTTP_CONN_CONNECTING:
        s.handle = conn->dial.n ? conn->dial.sock : -1;
        s.flags = HTTP_IO_WRITE;
        break;
    case HTTP_CONN_HANDSHAKE:
    case HTTP_CONN_SENDING:
    case HTTP_CONN_READING:
        s.handle = conn->fd;
        s.flags = conn->want;
        break;
    default:
        break;
    }
    if (s.handle < 0 || !s.flags) {
        s.handle = -1;
        s.flags = 0;
    }
    return s;
}

static HttpStatus conn_resolve_step(HttpConnection *conn)
{
    DittyAddr addrs[16];
    char err[HTTP_ERR_DETAIL_MAX] = "";
    conn->resolve_asked = 1;
    int n = conn->resolve(conn->resolve_ud, conn->tls_host, conn->port, addrs,
                          16, err, sizeof(err));
    if (n == 0) {
        if ((ditty_monotonic_seconds() - conn->resolve_t0) * 1000.0 <
            HTTP_RESOLVE_TIMEOUT_MS)
            return HTTP_PENDING;
        snprintf(err, sizeof(err), "DNS: %s: timed out", conn->tls_host);
        n = -1;
    }
    if (n > 16)
        n = 16;
    HttpStatus fail_status = HTTP_ERR_DNS;
    if (n > 0 && (conn->connect_policy & HTTP_CONNECT_POLICY_PUBLIC_ONLY)) {
        n = ditty_net_keep_public(addrs, n);
        if (n == 0) {
            snprintf(err, sizeof(err), "non-public address refused for %s",
                     conn->tls_host);
            n = -1;
            fail_status = HTTP_ERR_SOCKET;
        }
    }
    if (n < 0) {
        conn->phase = HTTP_CONN_IDLE;
        conn_fail(conn, fail_status, "%s", err);
        return fail_status;
    }
    ditty_dial_start(&conn->dial, addrs, n, conn->connect_timeout_ms);
    conn->phase = HTTP_CONN_CONNECTING;
    return HTTP_PENDING; /* wait_ms is 0: the next step opens the socket */
}

HttpStatus http_connection_step(HttpConnection *conn)
{
    if (!conn || (conn->fd < 0 && conn->phase != HTTP_CONN_CONNECTING &&
                  conn->phase != HTTP_CONN_RESOLVING))
        return HTTP_ERR_SOCKET;

    switch (conn->phase) {
    case HTTP_CONN_RESOLVING:
        return conn_resolve_step(conn);
    case HTTP_CONN_CONNECTING:
    {
        int w = ditty_dial_step(&conn->dial);
        if (w == 0)
            return HTTP_PENDING;
        if (w < 0) {
            conn->phase = HTTP_CONN_IDLE;
            conn_fail(conn, HTTP_ERR_SOCKET, "connect %s: %s", conn->tls_host,
                      conn->dial.error);
            return HTTP_ERR_SOCKET;
        }
        conn->fd = (int)ditty_dial_take(&conn->dial);
        if (conn->use_tls) {
            conn->phase = HTTP_CONN_HANDSHAKE;
            conn->hs_t0 = ditty_monotonic_seconds();
            return conn_handshake_step(conn);
        }
        conn->phase = conn->req.len > 0 ? HTTP_CONN_SENDING : HTTP_CONN_IDLE;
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

void http_connection_close_channel(HttpConnection *conn)
{
    if (!conn)
        return;
    ditty_tls_free(conn->tls);
    conn->tls = NULL;
    ditty_dial_close(&conn->dial);
    ditty_net_close(conn->fd);
    conn->fd = -1;
}

void http_connection_destroy_buffers(HttpConnection *conn)
{
    if (!conn)
        return;
    http_connection_close_channel(conn);
    http_inflate_free(conn->gz);
    conn->gz = NULL;
    http_buf_free(&conn->req);
    http_buf_free(&conn->head);
    http_buf_free(&conn->hdrs);
    http_buf_free(&conn->trailer);
    conn->req_off = 0;
}

/* Recycle a finished connection: close the channel, drop per-exchange
 * state, keep the request/head buffer capacities, and push the struct
 * onto the pool's free list. This is the memory-reuse seam for the
 * connection and its buffers. */
void http_connection_recycle(HttpPool *pool, HttpConnection *conn)
{
    if (!conn)
        return;
    if (!pool) {
        http_connection_destroy_buffers(conn);
        free(conn);
        return;
    }
    http_connection_close_channel(conn);
    http_inflate_free(conn->gz);
    conn->gz = NULL;

    HttpBuf req = conn->req;
    HttpBuf head = conn->head;
    HttpBuf hdrs = conn->hdrs;
    HttpBuf trailer = conn->trailer;
    memset(conn, 0, sizeof(*conn));
    conn->pool = pool;
    conn->fd = -1;
    conn->req = req;
    http_buf_reset(&conn->req);
    conn->head = head;
    http_buf_reset(&conn->head);
    conn->hdrs = hdrs;
    http_buf_reset(&conn->hdrs);
    conn->trailer = trailer;
    http_buf_reset(&conn->trailer);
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
        conn = calloc(1, sizeof(*conn));
        if (!conn)
            return NULL;
    }
    conn->pool = pool;
    conn->fd = -1;
    conn->port = port;
    conn->connect_policy = policy;
    conn->connect_timeout_ms =
        pool ? pool->connect_timeout_ms : HTTP_CONNECT_ATTEMPT_MS;
    conn->handshake_timeout_ms =
        pool ? pool->handshake_timeout_ms : HTTP_HANDSHAKE_TIMEOUT_MS;
    conn->keepalive = pool ? pool->keepalive : 0;
    conn->tls_config = pool ? pool->tls_config : NULL;
    conn->resolve = pool && pool->resolve ? pool->resolve : ditty_net_resolve;
    conn->resolve_ud = pool ? pool->resolve_ud : NULL;
    conn->phase = HTTP_CONN_IDLE;
    conn->resp.content_len = -1;
    conn->resp.status = 0;
    conn->resp.chunked = 0;
    conn->err = HTTP_OK;
    conn->err_detail[0] = '\0';
    http_buf_reset(&conn->req);
    http_buf_reset(&conn->head);
    http_buf_reset(&conn->hdrs);
    http_buf_reset(&conn->trailer);
    conn->n_hdrs = 0;
    conn->req_off = 0;
    conn->scratch_len = conn->pending_len = 0;
    snprintf(conn->tls_host, sizeof(conn->tls_host), "%s", host ? host : "");
    return conn;
}

static int pool_key_matches(const HttpConnection *c, const char *host, int port,
                            HttpTransportMode mode, unsigned policy)
{
    if (c->port != port)
        return 0;
    if ((mode == HTTP_TLS) != (c->use_tls != 0))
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
    pool->tls_config = cfg ? cfg->tls : NULL;
    pool->resolve = (cfg && cfg->resolve) ? cfg->resolve : ditty_net_resolve;
    pool->resolve_ud = cfg ? cfg->resolve_ud : NULL;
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
        double now = ditty_monotonic_seconds();
        for (int i = 0; i < HTTP_POOL_SLOTS; i++) {
            HttpConnection *c = pool->slots[i].conn;
            if (!c || !pool_key_matches(c, host, port, mode, policy))
                continue;
            double idle_ms = (now - pool->slots[i].idle_at) * 1000.0;
            if (idle_ms > (double)pool_window_ms(pool, c))
                continue; /* outside the window: leave it, evict later */
            /* Pop: IDLE, already handshaken, non-blocking; a stale one
             * is repaired by the redial on the first failed exchange. */
            pool->slots[i].conn = NULL;
            pool->slots[i].idle_at = 0;
            c->pool = pool;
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
                    conn->use_tls ? HTTP_TLS : HTTP_PLAIN,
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
        pool->slots[target].idle_at = ditty_monotonic_seconds();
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
        free(c);
        c = next;
    }
    pool->free_conns = NULL;
    if (pool->default_tls) {
        ditty_tls_config_free(pool->default_tls);
        pool->default_tls = NULL;
    }
}

HttpStatus http_request_queue(HttpConnection *conn, const char *method,
                              const char *path, const HttpBuf *headers,
                              int strip_secret, const char *body,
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
        conn_fail(conn, HTTP_ERR_PROTOCOL,
                  "queue refused: an exchange is still in flight");
        return HTTP_ERR_PROTOCOL;
    }
    HttpStatus st = http_socket_request_queue(conn, method, path, headers,
                                              strip_secret, body, body_len);
    if (st != HTTP_OK)
        return st;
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
    free(conn);
}

uint64_t http_connection_progress(const HttpConnection *conn)
{
    return conn ? conn->progress : 0;
}

const HttpResponse *http_response(const HttpConnection *conn)
{
    return conn ? &conn->resp : NULL;
}

/* Case-insensitive ASCII name equality. */
int http_name_eq(const char *a, const char *b)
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

const char *http_header_find(const HttpBuf *h, const char *name)
{
    const char *p = h->p;
    const char *end = p ? p + h->len : NULL;
    while (p && p < end) {
        const char *value = p + strlen(p) + 1;
        if (http_name_eq(p, name))
            return value;
        p = value + strlen(value) + 1;
    }
    return NULL;
}

const char *http_response_header(const HttpConnection *conn, const char *name)
{
    if (!conn || !name)
        return NULL;
    return http_header_find(&conn->hdrs, name);
}

const HttpBuf *http_response_headers(const HttpConnection *conn, size_t *n)
{
    if (n)
        *n = conn ? conn->n_hdrs : 0;
    return conn ? &conn->hdrs : NULL;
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

int http_connection_wait_ms(const HttpConnection *conn)
{
    return http_socket_wait_ms(conn);
}

/* Nothing to wait on: handle -1, no interest. The kind is irrelevant
 * with no handle. */
HttpSource http_source_none(void)
{
    HttpSource s = { -1, 0, HTTP_SRC_FD };
    return s;
}
