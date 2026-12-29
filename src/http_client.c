/* http_client.c - HttpClient + callback-driven HttpRequest engine
 *
 * This is the ditty port of nevermore's request/exchange engine, reshaped
 * for callbacks and embedded use:
 *
 *   - no global state: each HttpClient owns a fixed-size keep-alive pool
 *     and a free list of request objects whose growable buffers are
 *     reused across requests;
 *   - the request is a non-blocking state machine driven by step();
 *     source() and wait_ms() are the event-loop contract (the asyncio
 *     seam), and callbacks fire only from step()/run();
 *   - redirects, bounded header retention, bounded body cap, inactivity
 *     timeout, cross-origin secret-header stripping and decompression
 *     are all kept from the original.
 */

#include "../include/ditty/http.h"
#include "http_internal.h"
#include "http_url.h"
#include "http_clock.h"
#include "ditty_version.h"

#include <gc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef DITTY_VERSION
#define DITTY_VERSION "unknown"
#endif
#define HTTP_USER_AGENT "ditty/" DITTY_VERSION

/* Body reads per step(): 16 x 4 KiB, so one fast peer cannot starve the
 * caller's loop. */
#define HTTP_STEP_MAX_READS 16

/* ---------------------------------------------------------------- */
/* Client                                                            */
/* ---------------------------------------------------------------- */

struct HttpClient
{
    HttpPool pool;
    HttpRequest *all_requests;
    HttpRequest *free_requests;
};

struct HttpRequest
{
    HttpClient *client;
    HttpRequest *next_all;
    HttpRequest *next_free;
    int on_free_list;

    HttpConnection *conn;
    HttpCallbacks cb;

    int active;        /* 1 until terminal (or cancelled) */
    HttpStatus status; /* HTTP_PENDING until terminal; a non-PENDING value
                        * while active is an immediate failure queued for
                        * the first step. */
    char err_detail[HTTP_ERR_DETAIL_MAX];

    /* Request shape + redirect state (buffers keep capacity on reuse). */
    char method[16];
    HttpBuf path;
    HttpBuf cur_url;
    HttpBuf url_tmp;
    HttpBuf hdr_store;
    HttpRequestHeader req_hdrs[HTTP_REQUEST_HEADERS_MAX];
    size_t n_req_hdrs;
    char host[256];
    int port;
    HttpTransportMode mode;
    unsigned connect_policy;
    int max_redirects;
    int redirects;
    int timeout_ms;
    double deadline;
    uint64_t seen_progress;
    int due_now; /* step() stopped on its read budget */
    int sent;
    int head_done;

    /* Body sink. NULL means streaming-only (callbacks only); otherwise
     * points at own_body or the caller's body_out buffer. */
    size_t body_max; /* 0 = uncapped internally */
    int body_truncate;
    HttpBuf own_body;
    HttpBuf *body;
    char read_buf[4096];

    int body_truncated;

    /* Snapshot of the response, retained after the connection is gone. */
    int head_ready;
    int http_status;
    int http_minor;
    long long content_length;
    int resp_chunked;
    char content_type[HTTP_RESPONSE_HEADER_VALUE_MAX];
    HttpResponseHeader hdrs[HTTP_RESPONSE_HEADERS_MAX];
    size_t n_hdrs;
    HttpHead head;
};

HttpClient *http_client_new(const HttpClientConfig *cfg)
{
    HttpClient *c = GC_malloc(sizeof(*c));
    if (!c)
        return NULL;
    http_pool_init(&c->pool, cfg);
    c->all_requests = NULL;
    c->free_requests = NULL;
    return c;
}

static void request_free_buffers(HttpRequest *req)
{
    if (!req)
        return;
    http_buf_free(&req->path);
    http_buf_free(&req->cur_url);
    http_buf_free(&req->url_tmp);
    http_buf_free(&req->hdr_store);
    http_buf_free(&req->own_body);
}

void http_request_cancel(HttpRequest *req)
{
    if (!req)
        return;
    if (!req->active)
        return;
    if (req->conn) {
        http_pool_release(&req->client->pool, req->conn);
        req->conn = NULL;
    }
    req->active = 0;
    req->status = HTTP_ERR_CANCELLED;
    snprintf(req->err_detail, sizeof(req->err_detail), "cancelled");
    req->deadline = 0;
    memset(&req->cb, 0, sizeof(req->cb));
}

void http_request_free(HttpRequest *req)
{
    if (!req || req->on_free_list)
        return;
    if (req->active)
        http_request_cancel(req);
    memset(&req->cb, 0, sizeof(req->cb));
    req->body = NULL;
    req->on_free_list = 1;
    req->next_free = req->client->free_requests;
    req->client->free_requests = req;
}

void http_client_free(HttpClient *client)
{
    if (!client)
        return;
    for (HttpRequest *r = client->all_requests; r; r = r->next_all) {
        if (r->active)
            http_request_cancel(r);
        request_free_buffers(r);
    }
    client->all_requests = NULL;
    client->free_requests = NULL;
    http_pool_destroy(&client->pool);
}

void http_client_close_idle(HttpClient *client)
{
    if (!client)
        return;
    http_pool_flush(&client->pool);
}

const char *http_tls_backend_name(void)
{
    const HttpTlsBackend *b = http_tls_backend();
    return b ? b->name : NULL;
}

/* ---------------------------------------------------------------- */
/* Request header builder                                            */
/* ---------------------------------------------------------------- */

static size_t fmt_sub_len(const char *fmt, const char *s)
{
    size_t n = 0;
    for (const char *p = fmt; *p; p++) {
        if (p[0] == '%' && p[1] == 's') {
            n += strlen(s);
            p++;
        } else {
            n++;
        }
    }
    return n;
}

static void append_extra_headers(HttpRequestHeader *hdrs, size_t *nh,
                                 const HttpRequestHeader *extra, size_t n_extra)
{
    if (!extra)
        return;
    if (n_extra > HTTP_EXTRA_HEADERS_MAX)
        n_extra = HTTP_EXTRA_HEADERS_MAX;
    for (size_t i = 0; i < n_extra; i++) {
        if (!extra[i].name || !extra[i].value || !*extra[i].value)
            continue;
        hdrs[*nh].name = extra[i].name;
        hdrs[*nh].value = extra[i].value;
        hdrs[*nh].secret = extra[i].secret;
        (*nh)++;
    }
}

int http_request_headers_build(HttpRequestHeaders *hs,
                               const HttpRequestHeaderOpts *opts)
{
    if (!hs || !opts)
        return -1;
    hs->n = 0;
    hs->auth = NULL;
    if (opts->json_content_type) {
        hs->hdrs[hs->n].name = "Content-Type";
        hs->hdrs[hs->n].value = "application/json";
        hs->hdrs[hs->n].secret = 0;
        hs->n++;
    }
    if (opts->auth_header && opts->api_key && *opts->api_key) {
        size_t need = fmt_sub_len(opts->auth_header, opts->api_key);
        char *auth = malloc(need + 1);
        if (!auth)
            return -1;
        snprintf(auth, need + 1, opts->auth_header, opts->api_key);
        hs->auth = auth;
        hs->hdrs[hs->n].name = "Authorization";
        hs->hdrs[hs->n].value = auth;
        hs->hdrs[hs->n].secret = 1;
        hs->n++;
    }
    append_extra_headers(hs->hdrs, &hs->n, opts->extra, opts->n_extra);
    hs->hdrs[hs->n].name = "User-Agent";
    hs->hdrs[hs->n].value =
        opts->user_agent ? opts->user_agent : HTTP_USER_AGENT;
    hs->hdrs[hs->n].secret = 0;
    hs->n++;
    return 0;
}

void http_request_headers_free(HttpRequestHeaders *hs)
{
    if (!hs)
        return;
    free(hs->auth);
    memset(hs, 0, sizeof(*hs));
}

/* ---------------------------------------------------------------- */
/* Request lifecycle                                                 */
/* ---------------------------------------------------------------- */

static const HttpRequestHeader *request_headers(const HttpRequest *req)
{
    return req->req_hdrs;
}

static HttpRequest *request_alloc(HttpClient *client)
{
    HttpRequest *req;
    if (client->free_requests) {
        req = client->free_requests;
        client->free_requests = req->next_free;
        req->next_free = NULL;
        req->on_free_list = 0;
    } else {
        req = GC_malloc(sizeof(*req));
        if (!req)
            return NULL;
        req->next_all = client->all_requests;
        client->all_requests = req;
    }
    req->client = client;
    return req;
}

/* Reset everything except the growable buffers (their capacities are the
 * memory-reuse payload) and the list links. */
static void request_reset(HttpRequest *req)
{
    HttpBuf path = req->path;
    HttpBuf cur_url = req->cur_url;
    HttpBuf url_tmp = req->url_tmp;
    HttpBuf hdr_store = req->hdr_store;
    HttpBuf own_body = req->own_body;
    HttpClient *client = req->client;
    HttpRequest *next_all = req->next_all;
    HttpRequest *next_free = req->next_free;
    int on_free_list = req->on_free_list;

    memset(req, 0, sizeof(*req));
    req->client = client;
    req->next_all = next_all;
    req->next_free = next_free;
    req->on_free_list = on_free_list;
    req->path = path;
    req->cur_url = cur_url;
    req->url_tmp = url_tmp;
    req->hdr_store = hdr_store;
    req->own_body = own_body;
    http_buf_reset(&req->path);
    http_buf_reset(&req->cur_url);
    http_buf_reset(&req->url_tmp);
    http_buf_reset(&req->hdr_store);
    http_buf_reset(&req->own_body);
    req->status = HTTP_PENDING;
    req->active = 1;
    req->http_status = 0;
    req->http_minor = 1;
    req->content_length = -1;
}

/* Owned copies of the request headers into the reusable arena: the
 * caller may drop its header array the moment start() returns, and a
 * redirect needs the set again later. */
static int copy_request_headers(HttpRequest *req,
                                const HttpRequestHeader *src, size_t n)
{
    req->n_req_hdrs = 0;
    if (!src || n == 0)
        return 0;
    if (n > HTTP_REQUEST_HEADERS_MAX)
        n = HTTP_REQUEST_HEADERS_MAX;
    size_t total = 0;
    for (size_t i = 0; i < n; i++) {
        const char *nm = src[i].name ? src[i].name : "";
        const char *v = src[i].value ? src[i].value : "";
        size_t ln = strlen(nm), lv = strlen(v);
        if (ln > SIZE_MAX - total - 2 || lv > SIZE_MAX - total - ln - 2)
            return -1;
        total += ln + 1 + lv + 1;
    }
    http_buf_reset(&req->hdr_store);
    if (http_buf_grow(&req->hdr_store, total) != 0)
        return -1;
    for (size_t i = 0; i < n; i++) {
        const char *nm = src[i].name ? src[i].name : "";
        const char *v = src[i].value ? src[i].value : "";
        size_t ln = strlen(nm), lv = strlen(v);
        char *name_dst = req->hdr_store.p + req->hdr_store.len;
        http_buf_add(&req->hdr_store, nm, ln + 1);
        char *val_dst = req->hdr_store.p + req->hdr_store.len;
        http_buf_add(&req->hdr_store, v, lv + 1);
        if (!http_buf_ok(&req->hdr_store))
            return -1;
        req->req_hdrs[req->n_req_hdrs].name = name_dst;
        req->req_hdrs[req->n_req_hdrs].value = val_dst;
        req->req_hdrs[req->n_req_hdrs].secret = src[i].secret;
        req->n_req_hdrs++;
    }
    return 0;
}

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

static void snapshot_response(HttpRequest *req, const HttpConnection *conn)
{
    const HttpResponse *resp = http_response(conn);
    if (!resp)
        return;
    req->http_status = resp->status;
    req->http_minor = resp->http_minor;
    req->content_length = resp->content_len;
    req->resp_chunked = resp->chunked;
    snprintf(req->content_type, sizeof(req->content_type), "%s",
             resp->content_type);
    req->n_hdrs = http_response_headers_copy(conn, req->hdrs,
                                             HTTP_RESPONSE_HEADERS_MAX);
    req->head.status = req->http_status;
    req->head.http_minor = req->http_minor;
    req->head.content_length = req->content_length;
    req->head.chunked = req->resp_chunked;
    req->head.content_type = req->content_type[0] ? req->content_type : NULL;
    req->head.headers = req->hdrs;
    req->head.n_headers = req->n_hdrs;
    req->head_ready = 1;
}

/* Terminal failure. The on_done callback is the last thing touched on
 * `req`; a callback may free the request (step() captures the status
 * locally before returning). */
static HttpStatus request_fail(HttpRequest *req, HttpStatus status,
                               const char *detail)
{
    char msg[HTTP_ERR_DETAIL_MAX];
    snprintf(msg, sizeof(msg), "%s",
             detail && *detail ? detail : "request failed");
    req->status = status;
    snprintf(req->err_detail, sizeof(req->err_detail), "%s", msg);
    if (req->conn) {
        http_pool_release(&req->client->pool, req->conn);
        req->conn = NULL;
    }
    req->active = 0;
    req->deadline = 0;
    HttpCallbacks cb = req->cb;
    memset(&req->cb, 0, sizeof(req->cb));
    if (cb.on_done)
        cb.on_done(cb.userdata, req, status, msg);
    return status;
}

static HttpStatus request_complete(HttpRequest *req)
{
    if (req->conn)
        snapshot_response(req, req->conn);
    if (req->conn) {
        http_pool_release(&req->client->pool, req->conn);
        req->conn = NULL;
    }
    req->active = 0;
    req->status = HTTP_OK;
    req->deadline = 0;
    req->err_detail[0] = '\0';
    HttpCallbacks cb = req->cb;
    memset(&req->cb, 0, sizeof(req->cb));
    if (cb.on_done)
        cb.on_done(cb.userdata, req, HTTP_OK, "");
    return HTTP_OK;
}

HttpRequest *http_request_start(HttpClient *client,
                                const HttpRequestOptions *opts,
                                const HttpCallbacks *callbacks)
{
    if (!client || !opts || !opts->url)
        return NULL;
    HttpRequest *req = request_alloc(client);
    if (!req)
        return NULL;
    request_reset(req);
    if (callbacks)
        req->cb = *callbacks;

    const char *method = opts->method ? opts->method : "GET";
    if (!*method || strlen(method) >= sizeof(req->method)) {
        req->status = HTTP_ERR_PROTOCOL;
        snprintf(req->err_detail, sizeof(req->err_detail), "invalid method");
        return req;
    }
    memcpy(req->method, method, strlen(method) + 1);

    if ((opts->body_len > 0 && !opts->body)) {
        req->status = HTTP_ERR_PROTOCOL;
        snprintf(req->err_detail, sizeof(req->err_detail), "missing body");
        return req;
    }
    if (opts->max_redirects > 0 &&
        ((strcmp(req->method, "GET") != 0 &&
          strcmp(req->method, "HEAD") != 0) ||
         (opts->body && opts->body_len > 0))) {
        req->status = HTTP_ERR_PROTOCOL;
        snprintf(req->err_detail, sizeof(req->err_detail),
                 "redirects require GET or HEAD without a body");
        return req;
    }

    char host[256];
    int port = 0;
    HttpTransportMode mode = HTTP_PLAIN;
    const char *path = NULL;
    if (http_url_split(opts->url, host, sizeof(host), &port, &mode,
                       &path) != 0) {
        req->status = HTTP_ERR_BAD_URL;
        snprintf(req->err_detail, sizeof(req->err_detail), "invalid URL");
        return req;
    }
    snprintf(req->host, sizeof(req->host), "%s", host);
    req->port = port;
    req->mode = mode;
    req->connect_policy = opts->connect_policy;
    req->max_redirects = opts->max_redirects > 0 ? opts->max_redirects : 0;
    req->timeout_ms = opts->timeout_ms > 0 ? opts->timeout_ms : 0;

    if (!path || !*path)
        path = "/";
    http_buf_puts(&req->path, path);
    http_buf_puts(&req->cur_url, opts->url);
    if (!http_buf_ok(&req->path) || !http_buf_ok(&req->cur_url) ||
        copy_request_headers(req, opts->headers, opts->n_headers) != 0) {
        req->status = HTTP_ERR_NOMEM;
        snprintf(req->err_detail, sizeof(req->err_detail), "out of memory");
        return req;
    }

    req->body_max = opts->body_max == 0
                        ? HTTP_DEFAULT_BODY_MAX
                        : (opts->body_max == HTTP_BODY_MAX_UNCAPPED
                               ? 0
                               : opts->body_max);
    req->body_truncate = opts->body_truncate != 0;
    if (opts->body_out) {
        req->body = opts->body_out;
        http_buf_reset(req->body);
    } else if (opts->stream) {
        req->body = NULL;
    } else {
        req->body = &req->own_body;
        http_buf_reset(&req->own_body);
    }

    HttpConnectInfo ci;
    HttpConnection *conn = http_pool_acquire(&client->pool, req->host,
                                             req->port, req->mode,
                                             req->connect_policy, &ci);
    if (!conn) {
        req->status = ci.status != HTTP_OK ? ci.status : HTTP_ERR_SOCKET;
        snprintf(req->err_detail, sizeof(req->err_detail), "%s",
                 ci.detail[0] ? ci.detail : "connect failed");
        return req;
    }
    req->conn = conn;
    HttpStatus qs = http_request_queue(conn, req->method, req->path.p,
                                       request_headers(req), req->n_req_hdrs,
                                       opts->body, opts->body_len);
    if (qs != HTTP_OK && qs != HTTP_PENDING) {
        HttpStatus fst = http_connection_error_status(conn);
        const char *e = http_connection_last_error(conn);
        snprintf(req->err_detail, sizeof(req->err_detail), "%s",
                 e && *e ? e : "request failed");
        http_pool_release(&client->pool, conn);
        req->conn = NULL;
        req->status = fst != HTTP_OK ? fst : HTTP_ERR_SEND;
        return req;
    }
    return req;
}

/* ---------------------------------------------------------------- */
/* Step / async drive                                                */
/* ---------------------------------------------------------------- */

static HttpStatus request_fail_timeout(HttpRequest *req)
{
    char msg[64];
    snprintf(msg, sizeof(msg), "request timed out after %d ms",
             req->timeout_ms);
    return request_fail(req, HTTP_ERR_TIMEOUT, msg);
}

static HttpStatus request_follow_redirect(HttpRequest *req, const char *loc)
{
    if (req->redirects >= req->max_redirects) {
        char msg[96];
        snprintf(msg, sizeof(msg), "too many redirects (limit %d)",
                 req->max_redirects);
        return request_fail(req, HTTP_ERR_TOO_MANY_REDIRECTS, msg);
    }
    if (http_url_resolve(req->cur_url.p, loc, &req->url_tmp) != 0) {
        char msg[HTTP_ERR_DETAIL_MAX];
        snprintf(msg, sizeof(msg), "invalid redirect location: %.160s", loc);
        return request_fail(req, HTTP_ERR_BAD_REDIRECT, msg);
    }
    char nh[256];
    int np = 0;
    HttpTransportMode nmode = HTTP_PLAIN;
    const char *npath = NULL;
    if (http_url_split(req->url_tmp.p, nh, sizeof(nh), &np, &nmode,
                       &npath) != 0) {
        char msg[HTTP_ERR_DETAIL_MAX];
        snprintf(msg, sizeof(msg), "invalid redirect location: %.160s", loc);
        return request_fail(req, HTTP_ERR_BAD_REDIRECT, msg);
    }
    if (!npath || !*npath)
        npath = "/";
    http_buf_reset(&req->path);
    http_buf_puts(&req->path, npath);
    if (!http_buf_ok(&req->path))
        return request_fail(req, HTTP_ERR_NOMEM, "out of memory");

    int cross = nmode != req->mode || np != req->port ||
                strcmp(nh, req->host) != 0;
    http_buf_reset(&req->cur_url);
    http_buf_add(&req->cur_url, req->url_tmp.p ? req->url_tmp.p : "",
                 req->url_tmp.len);
    if (!http_buf_ok(&req->cur_url))
        return request_fail(req, HTTP_ERR_NOMEM, "out of memory");
    snprintf(req->host, sizeof(req->host), "%s", nh);
    req->port = np;
    req->mode = nmode;
    if (cross && req->n_req_hdrs > 0) {
        size_t kept = 0;
        for (size_t i = 0; i < req->n_req_hdrs; i++)
            if (!req->req_hdrs[i].secret)
                req->req_hdrs[kept++] = req->req_hdrs[i];
        req->n_req_hdrs = kept;
    }

    /* The unread hop body is not reusable: release recycles it. */
    http_pool_release(&req->client->pool, req->conn);
    req->conn = NULL;
    if (req->body)
        http_buf_reset(req->body);
    req->body_truncated = 0;
    req->sent = 0;
    req->head_done = 0;
    req->head_ready = 0;
    req->http_status = 0;
    req->n_hdrs = 0;
    req->deadline = 0;

    HttpConnectInfo ci;
    HttpConnection *conn = http_pool_acquire(&req->client->pool, req->host,
                                             req->port, req->mode,
                                             req->connect_policy, &ci);
    if (!conn) {
        req->status = ci.status != HTTP_OK ? ci.status : HTTP_ERR_SOCKET;
        snprintf(req->err_detail, sizeof(req->err_detail), "%s",
                 ci.detail[0] ? ci.detail : "connect failed");
        return request_fail(req, req->status, req->err_detail);
    }
    req->conn = conn;
    HttpStatus qs = http_request_queue(conn, req->method, req->path.p,
                                       request_headers(req), req->n_req_hdrs,
                                       NULL, 0);
    if (qs != HTTP_OK && qs != HTTP_PENDING) {
        HttpStatus fst = http_connection_error_status(conn);
        const char *e = http_connection_last_error(conn);
        snprintf(req->err_detail, sizeof(req->err_detail), "%s",
                 e && *e ? e : "request failed");
        http_pool_release(&req->client->pool, conn);
        req->conn = NULL;
        return request_fail(req, fst != HTTP_OK ? fst : HTTP_ERR_SEND,
                            req->err_detail);
    }
    req->redirects++;
    return HTTP_PENDING;
}

static HttpStatus request_advance(HttpRequest *req)
{
    if (req->status != HTTP_PENDING)
        return request_fail(req, req->status, req->err_detail);
    HttpConnection *conn = req->conn;
    if (!conn)
        return request_fail(req, HTTP_ERR_PROTOCOL, "no connection");

    HttpStatus ts = http_connection_step(conn);
    if (ts == HTTP_PENDING)
        return HTTP_PENDING;
    if (ts != HTTP_OK) {
        const char *e = http_connection_last_error(conn);
        char detail[HTTP_ERR_DETAIL_MAX];
        snprintf(detail, sizeof(detail), "%s", e && *e ? e : "request failed");
        return request_fail(req, ts, detail);
    }
    /* Response head: parsed before the body so redirects never expose an
     * intermediate response to the callbacks. */
    if (!req->head_done) {
        HttpStatus hs = http_connection_read_head(conn);
        if (hs == HTTP_PENDING)
            return HTTP_PENDING;
        if (hs != HTTP_OK) {
            const char *e = http_connection_last_error(conn);
            char detail[HTTP_ERR_DETAIL_MAX];
            snprintf(detail, sizeof(detail), "%s",
                     e && *e ? e : "request failed");
            return request_fail(req, hs, detail);
        }
        const HttpResponse *resp = http_response(conn);
        int st = resp ? resp->status : 0;
        int is_redirect = st == 301 || st == 302 || st == 303 ||
                          st == 307 || st == 308;
        const char *loc = http_response_header(conn, "location");
        if (req->max_redirects > 0 && is_redirect && loc && *loc)
            return request_follow_redirect(req, loc);
        snapshot_response(req, conn);
        req->head_done = 1;
        if (req->cb.on_headers) {
            HttpCallbacks cb = req->cb;
            cb.on_headers(cb.userdata, req, &req->head);
        }
    }

    for (int reads = 0;; reads++) {
        if (reads == HTTP_STEP_MAX_READS) {
            req->due_now = 1;
            return HTTP_PENDING;
        }
        int collecting = req->body != NULL;
        size_t want;
        char *dst;
        if (collecting) {
            size_t room = sizeof(req->read_buf);
            if (req->body_max && req->body->len <= req->body_max) {
                size_t cap_room = req->body_max + 1 - req->body->len;
                if (cap_room < room)
                    room = cap_room;
            }
            want = room;
            if (http_buf_grow(req->body, want) != 0)
                return request_fail(req, HTTP_ERR_NOMEM, "out of memory");
            dst = req->body->p + req->body->len;
        } else {
            want = sizeof(req->read_buf);
            dst = req->read_buf;
        }
        long n = http_read_body(conn, dst, want);
        if (n == HTTP_READ_WOULD_BLOCK)
            return HTTP_PENDING;
        if (n < 0) {
            HttpStatus est = http_connection_error_status(conn);
            const char *e = http_connection_last_error(conn);
            char detail[HTTP_ERR_DETAIL_MAX];
            snprintf(detail, sizeof(detail), "%s",
                     e && *e ? e : "read failed");
            return request_fail(req, est, detail);
        }
        if (n == 0)
            return request_complete(req);

        if (collecting) {
            req->body->len += (size_t)n;
            req->body->p[req->body->len] = '\0';
        }
        if (req->cb.on_body) {
            const char *chunk = collecting ? dst : req->read_buf;
            int abort = req->cb.on_body(req->cb.userdata, req, chunk,
                                        (size_t)n);
            if (abort)
                return request_fail(req, HTTP_ERR_ABORTED,
                                    "aborted by callback");
        }
        if (collecting && req->body_max && req->body->len > req->body_max) {
            req->body->len = req->body_max;
            req->body->p[req->body->len] = '\0';
            if (req->body_truncate) {
                req->body_truncated = 1;
                return request_complete(req);
            }
            return request_fail(req, HTTP_ERR_BODY_LIMIT,
                                "response body exceeds the cap");
        }
    }
}

/* Inactivity budget: armed once the request is going on the wire and
 * pushed forward only when bytes actually move. */
static HttpStatus request_check_idle(HttpRequest *req)
{
    HttpConnection *conn = req->conn;
    if (req->timeout_ms <= 0 || !conn)
        return HTTP_PENDING;
    HttpConnPhase phase = http_connection_phase(conn);
    if (phase != HTTP_CONN_SENDING && phase != HTTP_CONN_READING)
        return HTTP_PENDING;
    uint64_t progress = http_connection_progress(conn);
    double now = http_monotonic_seconds();
    if (req->deadline <= 0 || progress != req->seen_progress) {
        req->seen_progress = progress;
        req->deadline = now + (double)req->timeout_ms / 1000.0;
    } else if (now >= req->deadline) {
        return request_fail_timeout(req);
    }
    return HTTP_PENDING;
}

HttpStatus http_request_step(HttpRequest *req)
{
    if (!req)
        return HTTP_ERR_PROTOCOL;
    if (!req->active)
        return req->status;
    req->due_now = 0;
    HttpStatus st = request_advance(req);
    if (st != HTTP_PENDING)
        return st; /* on_done may have freed req: do not touch it */
    return request_check_idle(req);
}

int http_request_source(const HttpRequest *req, HttpSource *out)
{
    if (out)
        *out = http_source_none();
    if (!req || !out || !req->active || req->status != HTTP_PENDING ||
        !req->conn)
        return 0;
    HttpSource s = http_connection_source(req->conn);
    if (s.handle < 0 || s.flags == 0)
        return 0;
    *out = s;
    return 1;
}

int http_request_wait_ms(const HttpRequest *req)
{
    if (!req || !req->active)
        return -1;
    if (req->status != HTTP_PENDING)
        return 0;
    if (!req->conn || req->due_now)
        return 0;
    int ms = http_connection_wait_ms(req->conn);
    if (req->timeout_ms > 0 && req->deadline > 0) {
        int left = http_until_ms(req->deadline);
        if (ms < 0 || left < ms)
            ms = left;
    }
    return ms;
}

typedef struct RunCtx
{
    HttpRequest *req;
    HttpStatus status;
} RunCtx;

static int run_step(void *vp)
{
    RunCtx *c = vp;
    c->status = http_request_step(c->req);
    return c->status == HTTP_PENDING;
}

static size_t run_fill(const void *vp, HttpSource *out, size_t cap)
{
    const RunCtx *c = vp;
    if (!cap)
        return 0;
    HttpSource src;
    if (!http_request_source(c->req, &src))
        return 0;
    out[0] = src;
    return 1;
}

static int run_wait_ms(const void *vp)
{
    const RunCtx *c = vp;
    return http_request_wait_ms(c->req);
}

HttpStatus http_request_run(HttpRequest *req)
{
    if (!req)
        return HTTP_ERR_PROTOCOL;
    RunCtx c = { req, HTTP_PENDING };
    HttpDrive d = { &c, run_step, run_fill, run_wait_ms, NULL };
    http_drive_run(&d);
    return c.status;
}

/* ---------------------------------------------------------------- */
/* Result accessors                                                  */
/* ---------------------------------------------------------------- */

HttpStatus http_request_status(const HttpRequest *req)
{
    return req ? req->status : HTTP_ERR_PROTOCOL;
}

const char *http_request_error(const HttpRequest *req)
{
    return req ? req->err_detail : "";
}

int http_request_http_status(const HttpRequest *req)
{
    return req ? req->http_status : 0;
}

const HttpHead *http_request_head(const HttpRequest *req)
{
    return req && req->head_ready ? &req->head : NULL;
}

const char *http_request_header(const HttpRequest *req, const char *name)
{
    if (!req || !name)
        return NULL;
    for (size_t i = 0; i < req->n_hdrs; i++)
        if (hdr_name_eq(req->hdrs[i].name, name))
            return req->hdrs[i].value;
    return NULL;
}

const HttpBuf *http_request_body(const HttpRequest *req)
{
    if (!req)
        return NULL;
    return req->body ? req->body : &req->own_body;
}

int http_request_body_truncated(const HttpRequest *req)
{
    return req ? req->body_truncated : 0;
}

const char *http_request_final_url(const HttpRequest *req)
{
    return req && req->cur_url.p ? req->cur_url.p : "";
}

/* Quiet unused helper in builds where no warnings? (kept for symmetry) */
