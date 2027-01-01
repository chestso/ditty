/* builtins_http.c - the `http` module: HTTP(S) requests and streaming
 *
 * http:request drives the async request engine to a terminal status with
 * no Lisp callbacks; http:open/http:response/http:read/http:close pull
 * body chunks through a handle. Network failures signal `network-error`
 * with a kind keyword in error-data (:dns, :socket, :tls, :timeout,
 * :closed, :protocol). A 404 or 500 is an ordinary result, not an error.
 */

#include "builtins_internal.h"
#include "handle_wait.h"
#include "ditty/http.h"
#include "ditty/dns.h"
#include "ditty/tls.h"
#include "ditty/net.h"
#include "ditty_clock.h"
#include "utf8.h"
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#define HTTP_LISP_DEFAULT_TIMEOUT_MS 30000
#define HTTP_LISP_STREAM_TYPE        "http-stream"

/* The public policy bit in lisp.h and the transport's must be the same bit:
 * the host floor is OR-ed straight into HttpRequestOptions.connect_policy. */
_Static_assert(LISP_NET_PUBLIC_ONLY == HTTP_CONNECT_POLICY_PUBLIC_ONLY,
               "LISP_NET_PUBLIC_ONLY must match HTTP_CONNECT_POLICY_PUBLIC_ONLY");

/* ---------------------------------------------------------------- */
/* Per-interpreter HTTP client                                      */
/* ---------------------------------------------------------------- */

static void http_client_destroy(void *client)
{
    http_client_free((HttpClient *)client);
}

struct HttpClient *lisp_http_client(Lisp *L)
{
    if (!L)
        return NULL;
    if (!L->http_client) {
        HttpClientConfig cfg;
        memset(&cfg, 0, sizeof(cfg));
        cfg.resolve = ditty_dns_resolve;
        cfg.resolve_ud = lisp_dns(L);
        char err[HTTP_ERR_DETAIL_MAX] = "";
        cfg.tls = lisp_tls_config(L, err, sizeof(err));
        /* Keep-alive stays off: the C layer will not replay a POST on a
         * stale pooled connection. */
        cfg.keepalive = 0;
        L->http_client = http_client_new(&cfg);
        if (L->http_client)
            L->http_client_destroy = http_client_destroy;
    }
    return L->http_client;
}

/* ---------------------------------------------------------------- */
/* Errors and argument helpers                                      */
/* ---------------------------------------------------------------- */

static const char *status_kind(HttpStatus st)
{
    switch (st) {
    case HTTP_ERR_DNS:
        return ":dns";
    case HTTP_ERR_TLS:
        return ":tls";
    case HTTP_ERR_TIMEOUT:
        return ":timeout";
    case HTTP_ERR_CLOSED:
        return ":closed";
    case HTTP_ERR_SOCKET:
    case HTTP_ERR_SEND:
        return ":socket";
    case HTTP_ERR_CANCELLED:
        return ":cancelled";
    case HTTP_ERR_ABORTED:
        return ":aborted";
    case HTTP_ERR_BAD_URL:
        return ":url";
    case HTTP_ERR_BODY_LIMIT:
        return ":body-limit";
    case HTTP_ERR_TOO_MANY_REDIRECTS:
    case HTTP_ERR_BAD_REDIRECT:
        return ":redirect";
    default:
        return ":protocol";
    }
}

static _Noreturn LispObject *raise_status(Lisp *L, HttpStatus st,
                                          const char *detail)
{
    if (st == HTTP_ERR_NOMEM)
        lisp_raise_error(L, "out of memory");
    const char *msg =
        (detail && detail[0]) ? detail : "HTTP request failed";
    lisp_raise_typed_data(L, sym_network_error, msg,
                          lisp_make_keyword(L, status_kind(st)));
}

static _Noreturn LispObject *raise_program(Lisp *L, const char *who,
                                           const char *what)
{
    char msg[256];
    snprintf(msg, sizeof(msg), "%s: %s", who, what);
    lisp_raise_typed(L, sym_program_error, msg);
}

static _Noreturn LispObject *raise_type(Lisp *L, const char *who,
                                        const char *what)
{
    char msg[256];
    snprintf(msg, sizeof(msg), "%s: %s", who, what);
    lisp_raise_typed(L, sym_type_error, msg);
}

static int kw_is(LispObject *obj, const char *name)
{
    return obj && LISP_TYPE(obj) == LISP_KEYWORD &&
           strcmp(LISP_SYM_VAL(obj)->name, name) == 0;
}

static int name_eq_ci(const char *a, const char *b)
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

static const char *need_string(Lisp *L, LispObject *obj, const char *who,
                               const char *what)
{
    if (LISP_TYPE(obj) != LISP_STRING)
        raise_type(L, who, what);
    return LISP_STR_VAL(obj);
}

static long long need_int(Lisp *L, LispObject *obj, const char *who,
                          const char *what)
{
    if (LISP_TYPE(obj) != LISP_INTEGER)
        raise_type(L, who, what);
    return LISP_INT_VAL(obj);
}

/* Lossy UTF-8 string from arbitrary bytes (invalid bytes and NUL become
 * U+FFFD). */
static LispObject *sanitize_bytes(Lisp *L, const char *data, size_t len)
{
    if (len > (SIZE_MAX - 1) / 3)
        return lisp_raise_error(L, "out of memory");
    char *out = GC_malloc(len * 3 + 1);
    utf8_sanitize((const unsigned char *)(data ? data : ""), len, out);
    return lisp_make_string(out);
}

static LispObject *sanitize_cstr(Lisp *L, const char *s)
{
    return sanitize_bytes(L, s ? s : "", s ? strlen(s) : 0);
}

/* ---------------------------------------------------------------- */
/* Options                                                          */
/* ---------------------------------------------------------------- */

typedef struct HttpOptions
{
    const char *url;
    const char *method;
    const char *body;
    size_t body_len;
    LispObject *headers_list;
    LispObject *secret_list;
    int binary;
    long long timeout_ms;
    long long max_redirects;
    int max_redirects_set;
    unsigned long long max_body;
    int max_body_set;
    int public_only;
    LispObject *output;
    int has_output;
} HttpOptions;

static void validate_output(Lisp *L, LispObject *value, const char *who)
{
    if (LISP_TYPE(value) == LISP_FILE_STREAM) {
        if (LISP_FILE_FP(value) == NULL)
            lisp_raise_typed(L, sym_stream_error,
                             "http: :output stream is closed");
        return;
    }
    if (LISP_TYPE(value) == LISP_STRING_PORT) {
        if (!LISP_STRING_PORT_IS_OUTPUT(value))
            raise_type(L, who, ":output must be an open output stream");
        return;
    }
    raise_type(L, who, ":output must be an open output stream");
}

static void parse_http_options(Lisp *L, LispObject *rest, int streaming,
                               HttpOptions *o, const char *who)
{
    o->method = "GET";
    o->timeout_ms = HTTP_LISP_DEFAULT_TIMEOUT_MS;
    o->headers_list = NIL;
    o->secret_list = NIL;
    while (rest != NIL && LISP_TYPE(rest) == LISP_CONS) {
        LispObject *kw = lisp_car(rest);
        LispObject *value_cell = lisp_cdr(rest);
        if (value_cell == NIL || LISP_TYPE(value_cell) != LISP_CONS)
            raise_program(L, who, "missing value for keyword argument");
        LispObject *value = lisp_car(value_cell);
        if (kw_is(kw, ":method")) {
            o->method = need_string(L, value, who,
                                    ":method must be a string");
        } else if (kw_is(kw, ":headers")) {
            o->headers_list = value;
        } else if (kw_is(kw, ":body")) {
            if (value == NIL) {
                o->body = NULL;
                o->body_len = 0;
            } else if (LISP_TYPE(value) == LISP_STRING) {
                o->body = LISP_STR_VAL(value);
                o->body_len = strlen(o->body);
            } else if (LISP_TYPE(value) == LISP_BYTEVECTOR) {
                o->body = (const char *)LISP_BYTEVECTOR_DATA(value);
                o->body_len = LISP_BYTEVECTOR_LEN(value);
            } else {
                raise_type(L, who, ":body must be a string or bytevector");
            }
        } else if (kw_is(kw, ":binary")) {
            o->binary = lisp_is_truthy(value);
        } else if (kw_is(kw, ":timeout")) {
            long long ms = need_int(L, value, who,
                                    ":timeout must be an integer");
            if (ms < 0 || ms > INT_MAX)
                raise_program(L, who,
                              ":timeout must be between 0 and 2147483647 ms");
            o->timeout_ms = ms;
        } else if (kw_is(kw, ":max-redirects")) {
            long long n = need_int(L, value, who,
                                   ":max-redirects must be an integer");
            if (n < 0 || n > INT_MAX)
                raise_program(L, who,
                              ":max-redirects must be a non-negative integer");
            o->max_redirects = n;
            o->max_redirects_set = 1;
        } else if (!streaming && kw_is(kw, ":max-body")) {
            /* nil removes the cap; a positive integer caps at that many
             * bytes. Omitted keeps the 4 MiB default. (0 cannot express a
             * zero cap: the C layer reads body_max 0 as "default".) */
            if (value == NIL) {
                o->max_body = HTTP_BODY_MAX_UNCAPPED;
            } else {
                long long n = need_int(L, value, who,
                                       ":max-body must be an integer or nil");
                if (n <= 0 ||
                    (unsigned long long)n > (unsigned long long)SIZE_MAX)
                    raise_program(L, who,
                                  ":max-body must be a positive integer or nil");
                o->max_body = (unsigned long long)n;
            }
            o->max_body_set = 1;
        } else if (kw_is(kw, ":public-only")) {
            o->public_only = lisp_is_truthy(value);
        } else if (kw_is(kw, ":secret-headers")) {
            o->secret_list = value;
        } else if (!streaming && kw_is(kw, ":output")) {
            if (value == NIL) {
                o->output = NIL;
                o->has_output = 0;
            } else {
                validate_output(L, value, who);
                o->output = value;
                o->has_output = 1;
            }
        } else {
            raise_program(L, who, "unknown keyword argument");
        }
        rest = lisp_cdr(value_cell);
    }
    if (rest != NIL)
        raise_program(L, who, "malformed keyword arguments");
}

static int header_is_secret(LispObject *secret_list, const char *name)
{
    for (LispObject *p = secret_list; p != NIL && LISP_TYPE(p) == LISP_CONS;
         p = lisp_cdr(p)) {
        LispObject *item = lisp_car(p);
        if (LISP_TYPE(item) == LISP_STRING &&
            name_eq_ci(LISP_STR_VAL(item), name))
            return 1;
    }
    return 0;
}

static void build_headers(Lisp *L, const HttpOptions *o,
                          HttpRequestHeader **out_arr, size_t *out_n,
                          const char *who)
{
    size_t count = 0;
    for (LispObject *p = o->headers_list; p != NIL;
         p = lisp_cdr(p)) {
        if (LISP_TYPE(p) != LISP_CONS)
            raise_type(L, who,
                       ":headers must be a list of (name . value) string pairs");
        LispObject *pair = lisp_car(p);
        if (pair == NIL || LISP_TYPE(pair) != LISP_CONS)
            raise_type(L, who,
                       ":headers must be a list of (name . value) string pairs");
        LispObject *name = lisp_car(pair);
        LispObject *value = lisp_cdr(pair);
        if (LISP_TYPE(name) != LISP_STRING ||
            LISP_TYPE(value) != LISP_STRING)
            raise_type(L, who,
                       ":headers must be a list of (name . value) string pairs");
        count++;
    }
    for (LispObject *p = o->secret_list; p != NIL;
         p = lisp_cdr(p)) {
        if (LISP_TYPE(p) != LISP_CONS ||
            LISP_TYPE(lisp_car(p)) != LISP_STRING)
            raise_type(L, who, ":secret-headers must be a list of strings");
    }
    *out_arr = NULL;
    *out_n = 0;
    if (count == 0)
        return;

    HttpRequestHeader *arr = GC_malloc(sizeof(*arr) * count);
    size_t i = 0;
    for (LispObject *p = o->headers_list; p != NIL && i < count;
         p = lisp_cdr(p)) {
        LispObject *pair = lisp_car(p);
        const char *name = LISP_STR_VAL(lisp_car(pair));
        arr[i].name = name;
        arr[i].value = LISP_STR_VAL(lisp_cdr(pair));
        arr[i].secret = header_is_secret(o->secret_list, name);
        i++;
    }
    *out_arr = arr;
    *out_n = count;
}

static int default_max_redirects(const HttpOptions *o)
{
    int get_or_head = strcmp(o->method, "GET") == 0 ||
                      strcmp(o->method, "HEAD") == 0;
    return (get_or_head && o->body_len == 0) ? 5 : 0;
}

static void fill_request_options(Lisp *L, HttpRequestOptions *ro,
                                 const HttpOptions *o,
                                 const HttpRequestHeader *headers,
                                 size_t n_headers, int streaming)
{
    memset(ro, 0, sizeof(*ro));
    ro->method = o->method;
    ro->url = o->url;
    ro->headers = headers;
    ro->n_headers = n_headers;
    ro->body = o->body;
    ro->body_len = o->body_len;
    if (o->max_body_set)
        ro->body_max = (size_t)o->max_body;
    ro->body_truncate = 0;
    ro->timeout_ms = (int)o->timeout_ms;
    /* The host's policy floor cannot be relaxed by the script. */
    ro->connect_policy =
        (o->public_only ? HTTP_CONNECT_POLICY_PUBLIC_ONLY : 0) |
        L->net_policy;
    ro->max_redirects = o->max_redirects_set ? (int)o->max_redirects
                                             : default_max_redirects(o);
    ro->stream = streaming;
    ro->body_out = NULL;
}

/* ---------------------------------------------------------------- */
/* Blocking drive with interrupt checks                             */
/* ---------------------------------------------------------------- */

/* Wait for the request's next step. Returns -1 (with the flag cleared) when
 * the interpreter was interrupted. */
static int request_wait_once(Lisp *L, HttpRequest *req)
{
    if (L->interrupted) {
        L->interrupted = 0;
        return -1;
    }
    int ms = http_request_wait_ms(req);
    if (ms == 0)
        return 0;
    /* Short slices keep Ctrl-C responsive on platforms where the console
     * handler runs on another thread and cannot interrupt the wait. */
    if (ms < 0 || ms > 100)
        ms = 100;
    HttpSource src;
    if (http_request_source(req, &src))
        ditty_net_wait(src.handle, src.flags, ms);
    else
        ditty_net_wait(-1, 0, ms < 10 ? ms : 10);
    if (L->interrupted) {
        L->interrupted = 0;
        return -1;
    }
    return 0;
}

/* Wait for the request's next step, capped by DEADLINE (monotonic seconds;
 * negative = no deadline). Returns 0 when a step is due now, 1 after waiting,
 * -1 when the deadline expired first, -2 when interrupted (flag cleared). */
static int request_wait_until(Lisp *L, HttpRequest *req, double deadline)
{
    if (L->interrupted) {
        L->interrupted = 0;
        return -2;
    }
    int ms = http_request_wait_ms(req);
    if (ms == 0)
        return 0;
    if (ms < 0 || ms > 100)
        ms = 100;
    if (deadline >= 0.0) {
        int rem = ditty_until_ms(deadline);
        if (rem <= 0)
            return -1;
        if (rem < ms)
            ms = rem;
    }
    HttpSource src;
    if (http_request_source(req, &src))
        ditty_net_wait(src.handle, src.flags, ms);
    else
        ditty_net_wait(-1, 0, ms < 10 ? ms : 10);
    if (L->interrupted) {
        L->interrupted = 0;
        return -2;
    }
    return 1;
}

/* Parse the optional :timeout keyword on http:response/http:read. Returns -1
 * when omitted (blocking), otherwise 0..INT_MAX milliseconds. */
static long long parse_stream_timeout(Lisp *L, LispObject *rest,
                                      const char *who)
{
    long long timeout_ms = -1;
    while (rest != NIL && LISP_TYPE(rest) == LISP_CONS) {
        LispObject *kw = lisp_car(rest);
        LispObject *value_cell = lisp_cdr(rest);
        if (value_cell == NIL || LISP_TYPE(value_cell) != LISP_CONS)
            raise_program(L, who, "missing value for keyword argument");
        LispObject *value = lisp_car(value_cell);
        if (kw_is(kw, ":timeout")) {
            long long ms = need_int(L, value, who,
                                    ":timeout must be an integer");
            if (ms < 0 || ms > INT_MAX)
                raise_program(L, who,
                              ":timeout must be between 0 and 2147483647 ms");
            timeout_ms = ms;
        } else {
            raise_program(L, who, "unknown keyword argument");
        }
        rest = lisp_cdr(value_cell);
    }
    if (rest != NIL)
        raise_program(L, who, "malformed keyword arguments");
    return timeout_ms;
}

/* ---------------------------------------------------------------- */
/* Response / body conversion                                       */
/* ---------------------------------------------------------------- */

static LispObject *headers_to_alist(Lisp *L, const HttpRequest *req)
{
    LispObject *list = NIL;
    LispObject *tail = NULL;
    size_t n = http_request_header_count(req);
    for (size_t i = 0; i < n; i++) {
        const char *name = NULL;
        const char *value = NULL;
        if (!http_request_header_at(req, i, &name, &value))
            continue;
        /* Header names are case-insensitive; normalize to lowercase so
         * callers can look them up with alist-get without guessing the
         * server's spelling. */
        size_t nlen = strlen(name);
        char *lower = GC_malloc(nlen + 1);
        for (size_t k = 0; k < nlen; k++) {
            char c = name[k];
            lower[k] = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
        }
        lower[nlen] = '\0';
        LispObject *nstr = sanitize_bytes(L, lower, nlen);
        LispObject *vstr = sanitize_cstr(L, value);
        LIST_APPEND(list, tail, lisp_make_cons(nstr, vstr));
    }
    return list;
}

static LispObject *build_result(Lisp *L, const HttpRequest *req, int with_body,
                                LispObject *body)
{
    LispObject *result = NIL;
    LispObject *tail = NULL;
    LispObject *pair;

    pair = lisp_make_cons(lisp_intern(L, "status"),
                          lisp_make_integer(http_request_http_status(req)));
    LIST_APPEND(result, tail, pair);

    pair = lisp_make_cons(lisp_intern(L, "headers"),
                          headers_to_alist(L, req));
    LIST_APPEND(result, tail, pair);

    pair = lisp_make_cons(lisp_intern(L, "url"),
                          sanitize_cstr(L, http_request_final_url(req)));
    LIST_APPEND(result, tail, pair);

    if (with_body) {
        pair = lisp_make_cons(lisp_intern(L, "body"), body);
        LIST_APPEND(result, tail, pair);
    }
    return result;
}

/* ---------------------------------------------------------------- */
/* http:request                                                     */
/* ---------------------------------------------------------------- */

/* Output sink for :output (kept in a GC-scanned struct because it holds a
 * LispObject * for output string ports). */
typedef struct OutputSink
{
    int kind; /* 0 = FILE stream, 1 = output string port */
    FILE *fp;
    LispObject *port;
    int failed;
} OutputSink;

static size_t count_utf8_chars(const char *data, size_t len)
{
    size_t count = 0;
    size_t i = 0;
    const unsigned char *p = (const unsigned char *)data;
    while (i < len) {
        unsigned char c = p[i];
        size_t seq = 1;
        if (c >= 0xC2 && c <= 0xDF)
            seq = 2;
        else if (c >= 0xE0 && c <= 0xEF)
            seq = 3;
        else if (c >= 0xF0 && c <= 0xF4)
            seq = 4;
        if (i + seq > len)
            seq = 1;
        i += seq;
        count++;
    }
    return count;
}

/* On Windows, switch the output stream to binary mode so the body bytes
 * written by :output are never CRLF-translated (same rule as write-bytes). */
static void output_set_binary(FILE *file)
{
#ifdef _WIN32
    _setmode(_fileno(file), _O_BINARY);
#else
    (void)file;
#endif
}

static int output_write(OutputSink *sink, const char *data, size_t len)
{
    if (len == 0)
        return 0;
    if (sink->kind == 0) {
        if (fwrite(data, 1, len, sink->fp) != len) {
            sink->failed = 1;
            return -1;
        }
        return 0;
    }
    if (lisp_string_port_write(sink->port, data, len,
                               count_utf8_chars(data, len)) != 0) {
        sink->failed = 1;
        return -1;
    }
    return 0;
}

static int output_on_body(void *ud, HttpRequest *req, const char *data,
                          size_t len)
{
    (void)req;
    return output_write((OutputSink *)ud, data, len) == 0 ? 0 : 1;
}

static LispObject *builtin_http_request(Lisp *L, LispObject *args,
                                        Environment *env)
{
    (void)env;
    if (args == NIL)
        return raise_program(L, "http:request", "requires a URL");
    LispObject *url_obj = lisp_car(args);
    const char *url = need_string(L, url_obj, "http:request",
                                  "URL must be a string");

    HttpOptions o;
    memset(&o, 0, sizeof(o));
    o.url = url;
    parse_http_options(L, lisp_cdr(args), 0, &o, "http:request");

    int output_active = o.has_output && o.output != NIL;
    OutputSink *sink = NULL;
    if (output_active) {
        sink = GC_malloc(sizeof(*sink));
        memset(sink, 0, sizeof(*sink));
        if (LISP_TYPE(o.output) == LISP_FILE_STREAM) {
            sink->kind = 0;
            sink->fp = LISP_FILE_FP(o.output);
            output_set_binary(sink->fp);
        } else {
            sink->kind = 1;
            sink->port = o.output;
        }
    }

    HttpRequestHeader *headers = NULL;
    size_t n_headers = 0;
    build_headers(L, &o, &headers, &n_headers, "http:request");

    HttpClient *client = lisp_http_client(L);
    if (!client)
        return lisp_raise_error(L, "out of memory");

    HttpRequestOptions ro;
    fill_request_options(L, &ro, &o, headers, n_headers, output_active);
    HttpCallbacks cb;
    memset(&cb, 0, sizeof(cb));
    if (output_active) {
        cb.userdata = sink;
        cb.on_body = output_on_body;
    }

    HttpRequest *req = http_request_start(client, &ro, &cb);
    if (!req)
        return lisp_raise_error(L, "out of memory");

    HttpStatus st = HTTP_PENDING;
    for (;;) {
        if (L->interrupted) {
            L->interrupted = 0;
            http_request_free(req);
            lisp_check_interrupt(L);
        }
        st = http_request_step(req);
        if (st != HTTP_PENDING)
            break;
        if (request_wait_once(L, req) < 0) {
            http_request_free(req);
            lisp_check_interrupt(L);
        }
    }

    if (output_active) {
        if (sink->failed) {
            http_request_free(req);
            return lisp_raise_typed(L, sym_stream_error,
                                    "http:request: output stream write failed");
        }
        if (sink->kind == 0 && fflush(sink->fp) != 0) {
            http_request_free(req);
            return lisp_raise_typed(L, sym_stream_error,
                                    "http:request: output stream flush failed");
        }
    }

    if (st != HTTP_OK) {
        char detail[HTTP_ERR_DETAIL_MAX];
        snprintf(detail, sizeof(detail), "%s", http_request_error(req));
        http_request_free(req);
        raise_status(L, st, detail);
    }

    LispObject *body = NIL;
    if (!output_active) {
        const HttpBuf *buf = http_request_body(req);
        size_t len = buf ? buf->len : 0;
        const char *data = (buf && buf->p) ? buf->p : "";
        if (o.binary) {
            LispObject *bv = lisp_make_bytevector(len);
            if (len > 0)
                memcpy(LISP_BYTEVECTOR_DATA(bv), data, len);
            body = bv;
        } else {
            body = sanitize_bytes(L, data, len);
        }
    }

    LispObject *result = build_result(L, req, 1, body);
    http_request_free(req);
    return result;
}

/* ---------------------------------------------------------------- */
/* Streaming: http:open / http:response / http:read / http:close    */
/* ---------------------------------------------------------------- */

typedef struct HttpStream
{
    HttpRequest *req;
    HttpBuf pending; /* body bytes received from on_body, not yet returned */
    int binary;
    int done;
    int oom;
    HttpStatus final_status;
    char final_detail[HTTP_ERR_DETAIL_MAX];
} HttpStream;

static void http_stream_close(void *ptr)
{
    HttpStream *s = ptr;
    if (!s)
        return;
    if (s->req) {
        http_request_free(s->req); /* cancels silently if still in flight */
        s->req = NULL;
    }
    http_buf_free(&s->pending);
    free(s);
}

static int stream_on_body(void *ud, HttpRequest *req, const char *data,
                          size_t len)
{
    (void)req;
    HttpStream *s = ud;
    http_buf_add(&s->pending, data, len);
    if (!http_buf_ok(&s->pending)) {
        s->oom = 1;
        return 1; /* abort -> HTTP_ERR_ABORTED; we report out of memory */
    }
    return 0;
}

static void stream_on_done(void *ud, HttpRequest *req, HttpStatus status,
                           const char *detail)
{
    (void)req;
    HttpStream *s = ud;
    s->done = 1;
    s->final_status = status;
    snprintf(s->final_detail, sizeof(s->final_detail), "%s",
             detail ? detail : "");
}

static int is_http_stream(LispObject *obj)
{
    return obj && LISP_TYPE(obj) == LISP_HANDLE &&
           LISP_HANDLE_TYPE(obj) != NULL &&
           strcmp(LISP_HANDLE_TYPE(obj), HTTP_LISP_STREAM_TYPE) == 0;
}

static HttpStream *require_stream(Lisp *L, LispObject *obj, const char *who)
{
    if (!is_http_stream(obj))
        raise_type(L, who, "requires an http stream");
    if (LISP_HANDLE_PTR(obj) == NULL) {
        char msg[192];
        snprintf(msg, sizeof(msg), "%s: stream is closed", who);
        lisp_raise_typed_data(L, sym_network_error, msg,
                              lisp_make_keyword(L, ":closed"));
    }
    return (HttpStream *)LISP_HANDLE_PTR(obj);
}

static _Noreturn LispObject *stream_raise(Lisp *L, HttpStream *s)
{
    if (s->oom)
        lisp_raise_error(L, "out of memory");
    raise_status(L, s->final_status, s->final_detail);
}

/* Wait interface: buffered body bytes (at a UTF-8 boundary for text),
 * a finished request, a step due now, or the request's socket. */
static int http_stream_poll_ready(void *ptr)
{
    HttpStream *s = ptr;
    if (!s)
        return 0;
    if (s->done)
        return 1;
    if (s->pending.len > 0) {
        if (s->binary)
            return 1;
        if (utf8_complete_prefix((const unsigned char *)s->pending.p,
                                 s->pending.len) > 0)
            return 1;
    }
    if (s->req && http_request_wait_ms(s->req) == 0)
        return 1;
    return 0;
}

static intptr_t http_stream_poll_source(void *ptr, unsigned *interest)
{
    HttpStream *s = ptr;
    if (!s || !s->req) {
        if (interest)
            *interest = 0;
        return -1;
    }
    HttpSource src;
    if (!http_request_source(s->req, &src) || src.handle < 0 || !src.flags) {
        if (interest)
            *interest = 0;
        return -1;
    }
    if (interest)
        *interest = src.flags;
    return src.handle;
}

static int http_stream_poll_wait_ms(void *ptr)
{
    HttpStream *s = ptr;
    if (!s || !s->req || s->done)
        return -1;
    return http_request_wait_ms(s->req);
}

static const LispHandlePoll http_stream_poll = {
    http_stream_poll_ready,
    http_stream_poll_source,
    http_stream_poll_wait_ms,
};

static LispObject *builtin_http_open(Lisp *L, LispObject *args,
                                     Environment *env)
{
    (void)env;
    if (args == NIL)
        return raise_program(L, "http:open", "requires a URL");
    LispObject *url_obj = lisp_car(args);
    const char *url = need_string(L, url_obj, "http:open",
                                  "URL must be a string");

    HttpOptions o;
    memset(&o, 0, sizeof(o));
    o.url = url;
    parse_http_options(L, lisp_cdr(args), 1, &o, "http:open");

    HttpRequestHeader *headers = NULL;
    size_t n_headers = 0;
    build_headers(L, &o, &headers, &n_headers, "http:open");

    HttpClient *client = lisp_http_client(L);
    if (!client)
        return lisp_raise_error(L, "out of memory");

    HttpStream *s = calloc(1, sizeof(*s));
    if (!s)
        return lisp_raise_error(L, "out of memory");
    s->binary = o.binary;

    HttpRequestOptions ro;
    fill_request_options(L, &ro, &o, headers, n_headers, 1);
    HttpCallbacks cb;
    memset(&cb, 0, sizeof(cb));
    cb.userdata = s;
    cb.on_body = stream_on_body;
    cb.on_done = stream_on_done;

    HttpRequest *req = http_request_start(client, &ro, &cb);
    if (!req) {
        free(s);
        return lisp_raise_error(L, "out of memory");
    }
    s->req = req;

    /* Immediate validation failures are stored on the request by start()
     * and normally surface on the first step; raise them here so bad URLs
     * and options fail at http:open. */
    HttpStatus early = http_request_status(req);
    if (early != HTTP_PENDING) {
        char detail[HTTP_ERR_DETAIL_MAX];
        snprintf(detail, sizeof(detail), "%s", http_request_error(req));
        http_request_free(req);
        free(s);
        raise_status(L, early, detail);
    }
    return lisp_make_handle_poll(L, HTTP_LISP_STREAM_TYPE, s, http_stream_close,
                                 &http_stream_poll);
}

static LispObject *builtin_http_response(Lisp *L, LispObject *args,
                                         Environment *env)
{
    (void)env;
    if (args == NIL)
        raise_program(L, "http:response", "requires an http stream");
    LispObject *handle = lisp_car(args);
    HttpStream *s = require_stream(L, handle, "http:response");
    long long timeout_ms =
        parse_stream_timeout(L, lisp_cdr(args), "http:response");
    double deadline =
        timeout_ms >= 0
            ? ditty_monotonic_seconds() + (double)timeout_ms / 1000.0
            : -1.0;

    /* A cancel wins over a head that arrived before it. */
    if (s->done && s->final_status == HTTP_ERR_CANCELLED)
        stream_raise(L, s);

    for (;;) {
        if (http_request_head(s->req) != NULL)
            break;
        if (s->done)
            stream_raise(L, s);
        if (L->interrupted) {
            L->interrupted = 0;
            lisp_check_interrupt(L);
        }
        HttpStatus st = http_request_step(s->req);
        if (http_request_head(s->req) != NULL)
            break;
        if (st != HTTP_PENDING) {
            if (!s->done) {
                s->done = 1;
                s->final_status = st;
                snprintf(s->final_detail, sizeof(s->final_detail), "%s",
                         http_request_error(s->req));
            }
            if (s->final_status != HTTP_OK)
                stream_raise(L, s);
            raise_status(L, HTTP_ERR_PROTOCOL,
                         "http:response: response has no head");
        }
        if (s->done)
            continue;
        if (timeout_ms == 0)
            return lisp_intern(L, "timeout");
        int w = request_wait_until(L, s->req, deadline);
        if (w == -2)
            lisp_check_interrupt(L);
        if (w == -1)
            return lisp_intern(L, "timeout");
    }
    return build_result(L, s->req, 0, NIL);
}

/* Drop CUT bytes from the front of the pending buffer. */
static void consume_pending(HttpStream *s, size_t cut)
{
    size_t rem = s->pending.len - cut;
    if (rem > 0 && cut > 0)
        memmove(s->pending.p, s->pending.p + cut, rem);
    s->pending.len = rem;
    if (s->pending.p)
        s->pending.p[rem] = '\0';
}

static LispObject *take_pending_bytes(Lisp *L, HttpStream *s)
{
    (void)L;
    size_t len = s->pending.len;
    LispObject *bv = lisp_make_bytevector(len);
    if (len > 0)
        memcpy(LISP_BYTEVECTOR_DATA(bv), s->pending.p, len);
    http_buf_reset(&s->pending);
    return bv;
}

static LispObject *builtin_http_read(Lisp *L, LispObject *args,
                                     Environment *env)
{
    (void)env;
    if (args == NIL)
        raise_program(L, "http:read", "requires an http stream");
    LispObject *handle = lisp_car(args);
    HttpStream *s = require_stream(L, handle, "http:read");
    long long timeout_ms = parse_stream_timeout(L, lisp_cdr(args), "http:read");
    double deadline =
        timeout_ms >= 0
            ? ditty_monotonic_seconds() + (double)timeout_ms / 1000.0
            : -1.0;

    for (;;) {
        if (s->pending.len > 0) {
            if (s->binary)
                return take_pending_bytes(L, s);
            size_t cut = utf8_complete_prefix(
                (const unsigned char *)s->pending.p, s->pending.len);
            if (cut > 0) {
                LispObject *str =
                    sanitize_bytes(L, s->pending.p, cut);
                consume_pending(s, cut);
                return str;
            }
            /* Only a trailing incomplete character is pending: wait for
             * the rest (or for the end of the stream). */
        }
        if (s->done) {
            if (s->pending.len > 0) {
                /* Success at a character boundary, or a terminal error with
                 * bytes already received: deliver them once, then report the
                 * end/error on the next call. */
                LispObject *str =
                    sanitize_bytes(L, s->pending.p, s->pending.len);
                http_buf_reset(&s->pending);
                return str;
            }
            if (s->final_status != HTTP_OK || s->oom)
                stream_raise(L, s);
            return NIL;
        }
        if (L->interrupted) {
            L->interrupted = 0;
            lisp_check_interrupt(L);
        }
        HttpStatus st = http_request_step(s->req);
        if (st != HTTP_PENDING) {
            if (!s->done) {
                s->done = 1;
                s->final_status = st;
                snprintf(s->final_detail, sizeof(s->final_detail), "%s",
                         http_request_error(s->req));
            }
            continue;
        }
        /* A step that buffered a complete chunk or finished the stream must
         * be delivered before the timeout is considered. */
        if (s->done)
            continue;
        if (s->pending.len > 0 &&
            (s->binary ||
             utf8_complete_prefix((const unsigned char *)s->pending.p,
                                  s->pending.len) > 0))
            continue;
        if (timeout_ms == 0)
            return lisp_intern(L, "timeout");
        int w = request_wait_until(L, s->req, deadline);
        if (w == -2)
            lisp_check_interrupt(L);
        if (w == -1)
            return lisp_intern(L, "timeout");
    }
}

static LispObject *builtin_http_close(Lisp *L, LispObject *args,
                                      Environment *env)
{
    (void)env;
    CHECK_ARGS_1("http:close");
    LispObject *handle = lisp_car(args);
    if (!is_http_stream(handle))
        raise_type(L, "http:close", "requires an http stream");
    lisp_handle_close(handle);
    return NIL;
}

static LispObject *builtin_http_cancel(Lisp *L, LispObject *args,
                                       Environment *env)
{
    (void)env;
    CHECK_ARGS_1("http:cancel");
    LispObject *handle = lisp_car(args);
    HttpStream *s = require_stream(L, handle, "http:cancel");
    if (s->done)
        return NIL; /* already terminal: never overwrite the outcome */
    if (s->req)
        http_request_cancel(s->req); /* silent: releases the connection */
    s->done = 1;
    s->final_status = HTTP_ERR_CANCELLED;
    snprintf(s->final_detail, sizeof(s->final_detail), "cancelled");
    return NIL;
}

/* ---------------------------------------------------------------- */
/* Module registration                                              */
/* ---------------------------------------------------------------- */

static const LispExport http_exports[] = {
    { "request", builtin_http_request,
      "Perform an HTTP(S) request and return an alist with status, headers, url and body." },
    { "open", builtin_http_open,
      "Start a streaming HTTP(S) request; returns an http stream handle." },
    { "response", builtin_http_response,
      "Block until a stream's status and headers are ready; returns an alist." },
    { "read", builtin_http_read,
      "Return the next body chunk from an http stream, or nil at end." },
    { "close", builtin_http_close, "Close an http stream." },
    { "cancel", builtin_http_cancel,
      "Cancel an in-flight stream; later reads signal network-error :cancelled." },
    { NULL, NULL, NULL },
};

void lisp_register_http(Lisp *L, unsigned policy)
{
    if (!L)
        return;
    L->net_policy |= policy & LISP_NET_PUBLIC_ONLY;
    L->wait_handles = lisp_wait_handles;
    lisp_define_module(L, "http", http_exports);
}
