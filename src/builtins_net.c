/* builtins_net.c - the `net` module: TCP and TLS connections
 *
 * Connections are generic LISP_HANDLE objects ({ type, ptr }) whose close
 * function closes the socket, frees TLS state and the connection struct.
 * `:timeout` is a budget in milliseconds for the whole call; 0 polls on
 * reads. Network failures signal `network-error` with a kind keyword in
 * error-data (:dns, :socket, :tls, :timeout, :closed, :protocol).
 */

#include "builtins_internal.h"
#include "handle_wait.h"
#include "ditty/dns.h"
#include "ditty/net.h"
#include "ditty/tls.h"
#include "ditty_clock.h"
#include "http_idna.h"
#include "utf8.h"

#include <stdarg.h>

#define NET_DEFAULT_TIMEOUT_MS 30000
#define NET_DEFAULT_MAX_READ   65536
#define NET_HOST_MAX           256
#define NET_LINE_MAX           (64u * 1024u)
#define NET_BUF_SIZE           (64u * 1024u)
#define NET_ERR_MAX            320
#define NET_CONNECTION_TYPE    "net-connection"

typedef struct NetConn
{
    intptr_t sock;           /* -1 when closed */
    DittyTls *tls;           /* non-NULL once TLS is active */
    DittyTlsConfig *tls_cfg; /* owned (:ca) or borrowed (interpreter default) */
    int tls_cfg_owned;
    int is_tls;
    int eof;
    char host[NET_HOST_MAX];         /* encoded host from connect */
    char server_name[NET_HOST_MAX];  /* default SNI / verification name */
    unsigned char buf[NET_BUF_SIZE]; /* shared read buffer */
    size_t buf_len, buf_off;
    unsigned read_interest; /* socket interest for the read path (TLS may want write) */
    char *line;             /* partial line kept across read-line timeouts */
    size_t line_len, line_cap;
} NetConn;

/* ---- Errors and argument helpers ---- */

static _Noreturn LispObject *net_raise(Lisp *L, const char *kind,
                                       const char *message)
{
    lisp_raise_typed_data(L, sym_network_error, message,
                          lisp_make_keyword(L, kind));
}

static _Noreturn LispObject *net_raisef(Lisp *L, const char *kind,
                                        const char *fmt, ...)
{
    char message[NET_ERR_MAX];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(message, sizeof(message), fmt, ap);
    va_end(ap);
    lisp_raise_typed_data(L, sym_network_error, message,
                          lisp_make_keyword(L, kind));
}

static int kw_is(LispObject *obj, const char *name)
{
    return obj && LISP_TYPE(obj) == LISP_KEYWORD &&
           strcmp(LISP_SYM_VAL(obj)->name, name) == 0;
}

static const char *need_string(Lisp *L, LispObject *obj, const char *message)
{
    if (LISP_TYPE(obj) != LISP_STRING)
        lisp_raise_typed(L, sym_type_error, message);
    return LISP_STR_VAL(obj);
}

static long long need_int(Lisp *L, LispObject *obj, const char *message)
{
    if (LISP_TYPE(obj) != LISP_INTEGER)
        lisp_raise_typed(L, sym_type_error, message);
    return LISP_INT_VAL(obj);
}

static long long parse_timeout(Lisp *L, LispObject *obj)
{
    long long ms = need_int(L, obj, "net: :timeout must be an integer");
    if (ms < 0 || ms > INT_MAX)
        lisp_raise_typed(L, sym_program_error,
                         "net: :timeout must be between 0 and 2147483647 ms");
    return ms;
}

static double deadline_after_ms(long long timeout_ms)
{
    return ditty_monotonic_seconds() + (double)timeout_ms / 1000.0;
}

/* Encode a host or server name to its ASCII (A-label) form; a bracketed
 * IPv6 literal has its brackets stripped and is passed through. */
static int encode_host_name(const char *host, char *out, size_t cap)
{
    if (!host || !host[0])
        return -1;
    size_t len = strlen(host);
    if (len >= 2 && host[0] == '[' && host[len - 1] == ']' &&
        memchr(host + 1, ':', len - 2) != NULL) {
        if (len - 2 >= cap)
            return -1;
        memcpy(out, host + 1, len - 2);
        out[len - 2] = '\0';
        return 0;
    }
    return http_idna_host(host, len, out, cap);
}

/* ---- Connection helpers ---- */

static int is_net_connection(LispObject *obj)
{
    return obj && LISP_TYPE(obj) == LISP_HANDLE &&
           LISP_HANDLE_TYPE(obj) != NULL &&
           strcmp(LISP_HANDLE_TYPE(obj), NET_CONNECTION_TYPE) == 0;
}

static NetConn *require_connection(Lisp *L, LispObject *obj, const char *who)
{
    if (!is_net_connection(obj)) {
        char msg[160];
        snprintf(msg, sizeof(msg), "%s requires a net connection", who);
        lisp_raise_typed(L, sym_type_error, msg);
    }
    if (LISP_HANDLE_PTR(obj) == NULL) {
        char msg[192];
        snprintf(msg, sizeof(msg), "%s: connection is closed", who);
        net_raise(L, ":closed", msg);
    }
    return (NetConn *)LISP_HANDLE_PTR(obj);
}

/* Finalizer / close hook: plain C only, no GC allocation and no Lisp. */
static void net_conn_close(void *ptr)
{
    NetConn *c = ptr;
    if (!c)
        return;
    if (c->tls) {
        ditty_tls_free(c->tls);
        c->tls = NULL;
    }
    if (c->sock >= 0) {
        ditty_net_close(c->sock);
        c->sock = -1;
    }
    if (c->tls_cfg_owned && c->tls_cfg)
        ditty_tls_config_free(c->tls_cfg);
    c->tls_cfg = NULL;
    c->tls_cfg_owned = 0;
    free(c->line);
    c->line = NULL;
    free(c);
}

/* Wait interface: buffered data, decrypted TLS plaintext, EOF or the socket
 * itself makes the connection ready for reading. */
static int net_conn_poll_ready(void *ptr)
{
    NetConn *c = ptr;
    if (!c)
        return 0;
    if (c->buf_off < c->buf_len)
        return 1;
    if (c->eof)
        return 1;
    if (c->tls && ditty_tls_pending(c->tls))
        return 1;
    return 0;
}

static intptr_t net_conn_poll_source(void *ptr, unsigned *interest)
{
    NetConn *c = ptr;
    if (!c || c->sock < 0) {
        if (interest)
            *interest = 0;
        return -1;
    }
    if (interest)
        *interest = c->read_interest ? c->read_interest : DITTY_IO_READ;
    return c->sock;
}

static int net_conn_poll_wait_ms(void *ptr)
{
    (void)ptr;
    return -1; /* net operations carry their own timeout budgets */
}

static const LispHandlePoll net_conn_poll = {
    net_conn_poll_ready,
    net_conn_poll_source,
    net_conn_poll_wait_ms,
};

/* Wait for socket interest until DEADLINE. 1 = ready, 0 = deadline expired,
 * -1 = wait error, -2 = interrupted (flag cleared). */
static int wait_socket_until(Lisp *L, intptr_t sock, unsigned interest,
                             double deadline)
{
    for (;;) {
        if (L->interrupted) {
            L->interrupted = 0;
            return -2;
        }
        int ms = ditty_until_ms(deadline);
        if (ms <= 0)
            return 0;
        int r = ditty_net_wait(sock, interest, ms);
        if (r == 1)
            return 1;
        if (r < 0)
            return -1;
        /* 0 = timeout or interrupted; loop re-checks the flag/deadline. */
    }
}

/* One non-blocking read attempt. 1 = data in *got, 0 = EOF, -2 = would block
 * on *interest, -1 = error (err and kind set). */
static int conn_read_once(NetConn *c, void *buf, size_t cap, size_t *got,
                          unsigned *interest, char *err, size_t errcap,
                          const char **kind)
{
    *got = 0;
    *interest = DITTY_IO_READ;
    if (c->tls) {
        size_t n = 0;
        DittyTlsStatus st = ditty_tls_read(c->tls, buf, cap, &n);
        if (st == DITTY_TLS_OK) {
            *got = n;
            return n > 0 ? 1 : 0;
        }
        if (st == DITTY_TLS_WANT_READ || st == DITTY_TLS_WANT_WRITE) {
            *interest = st == DITTY_TLS_WANT_WRITE ? DITTY_IO_WRITE
                                                   : DITTY_IO_READ;
            return -2;
        }
        if (st == DITTY_TLS_CLOSED)
            return 0;
        const char *e = ditty_tls_error(c->tls);
        snprintf(err, errcap, "%s", e && *e ? e : "TLS read failed");
        *kind = e && strstr(e, "close_notify") ? ":closed" : ":tls";
        return -1;
    }
    char neterr[96] = "";
    long n = ditty_net_recv(c->sock, buf, cap, neterr, sizeof(neterr));
    if (n == DITTY_IO_WOULD_BLOCK)
        return -2;
    if (n < 0) {
        snprintf(err, errcap, "%s", neterr[0] ? neterr : "socket read failed");
        *kind = ":socket";
        return -1;
    }
    if (n == 0)
        return 0;
    *got = (size_t)n;
    return 1;
}

/* One non-blocking write attempt. 1 = wrote *done bytes, -2 = would block on
 * *interest, -1 = error (err and kind set). */
static int conn_write_once(NetConn *c, const void *buf, size_t len,
                           size_t *done, unsigned *interest, char *err,
                           size_t errcap, const char **kind)
{
    *done = 0;
    *interest = DITTY_IO_WRITE;
    if (c->tls) {
        size_t n = 0;
        DittyTlsStatus st = ditty_tls_write(c->tls, buf, len, &n);
        if (st == DITTY_TLS_OK) {
            *done = n;
            return n > 0 ? 1 : -2;
        }
        if (st == DITTY_TLS_WANT_READ || st == DITTY_TLS_WANT_WRITE) {
            *interest = st == DITTY_TLS_WANT_READ ? DITTY_IO_READ
                                                  : DITTY_IO_WRITE;
            return -2;
        }
        const char *e = ditty_tls_error(c->tls);
        snprintf(err, errcap, "%s", e && *e ? e : "TLS write failed");
        *kind = st == DITTY_TLS_CLOSED ? ":closed" : ":tls";
        return -1;
    }
    char neterr[96] = "";
    long n = ditty_net_send(c->sock, buf, len, neterr, sizeof(neterr));
    if (n == DITTY_IO_WOULD_BLOCK)
        return -2;
    if (n <= 0) {
        snprintf(err, errcap, "%s", neterr[0] ? neterr : "socket write failed");
        *kind = ":socket";
        return -1;
    }
    *done = (size_t)n;
    return 1;
}

/* Fill the shared read buffer. 1 = data ready, 0 = EOF, -1 = error,
 * -2 = timeout, -3 = interrupted (flag cleared). */
static int conn_fill_buf(Lisp *L, NetConn *c, double deadline, char *err,
                         size_t errcap, const char **kind)
{
    if (c->buf_off < c->buf_len)
        return 1;
    if (c->eof)
        return 0;
    c->buf_off = c->buf_len = 0;
    for (;;) {
        if (L->interrupted) {
            L->interrupted = 0;
            return -3;
        }
        size_t got = 0;
        unsigned interest = DITTY_IO_READ;
        int r = conn_read_once(c, c->buf, sizeof(c->buf), &got, &interest,
                               err, errcap, kind);
        if (r == 1) {
            c->buf_off = 0;
            c->buf_len = got;
            c->read_interest = DITTY_IO_READ;
            return 1;
        }
        if (r == 0) {
            c->eof = 1;
            c->read_interest = DITTY_IO_READ;
            return 0;
        }
        if (r == -1)
            return -1;
        c->read_interest = interest;
        int w = wait_socket_until(L, c->sock, interest, deadline);
        if (w == -2)
            return -3;
        if (w == -1) {
            snprintf(err, errcap, "wait failed");
            *kind = ":socket";
            return -1;
        }
        if (w == 0)
            return -2;
    }
}

/* Drive a non-blocking TLS handshake. 0 = done, -1 = error (err/kind set),
 * -2 = interrupted (flag cleared). */
static int tls_handshake_until(Lisp *L, DittyTls *tls, intptr_t sock,
                               double deadline, char *err, size_t errcap,
                               const char **kind)
{
    for (;;) {
        if (L->interrupted) {
            L->interrupted = 0;
            return -2;
        }
        DittyTlsStatus st = ditty_tls_handshake(tls);
        if (st == DITTY_TLS_OK)
            return 0;
        if (st == DITTY_TLS_WANT_READ || st == DITTY_TLS_WANT_WRITE) {
            unsigned interest = st == DITTY_TLS_WANT_WRITE ? DITTY_IO_WRITE
                                                           : DITTY_IO_READ;
            int w = wait_socket_until(L, sock, interest, deadline);
            if (w == -2)
                return -2;
            if (w == -1) {
                snprintf(err, errcap, "wait failed");
                *kind = ":socket";
                return -1;
            }
            if (w == 0) {
                snprintf(err, errcap, "TLS handshake timed out");
                *kind = ":timeout";
                return -1;
            }
            continue;
        }
        if (st == DITTY_TLS_CLOSED) {
            snprintf(err, errcap, "connection closed during TLS handshake");
            *kind = ":closed";
            return -1;
        }
        const char *e = ditty_tls_error(tls);
        snprintf(err, errcap, "%s", e && *e ? e : "TLS handshake failed");
        *kind = ":tls";
        return -1;
    }
}

/* Choose a TLS config: a fresh owned one from :ca PEM, the connection's
 * retained :ca config, or the interpreter's default (borrowed). */
static DittyTlsConfig *connect_tls_config(Lisp *L, const char *ca_pem,
                                          int *owned_out, char *err,
                                          size_t errcap)
{
    *owned_out = 0;
    if (ca_pem) {
        DittyTlsConfig *cfg = ditty_tls_config_new_pem(ca_pem, err, errcap);
        if (cfg)
            *owned_out = 1;
        return cfg;
    }
    return lisp_tls_config(L, err, errcap);
}

/* ---- net:connect ---- */

static LispObject *builtin_net_connect(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    if (args == NIL)
        return lisp_raise_typed(L, sym_program_error,
                                "net:connect requires a host and port");
    LispObject *host_obj = lisp_car(args);
    const char *host_in =
        need_string(L, host_obj, "net:connect: host must be a string");
    LispObject *rest = lisp_cdr(args);
    if (rest == NIL || LISP_TYPE(rest) != LISP_CONS)
        return lisp_raise_typed(L, sym_program_error,
                                "net:connect requires a host and port");
    long long port =
        need_int(L, lisp_car(rest), "net:connect: port must be an integer");
    if (port < 1 || port > 65535)
        return lisp_raise_typed(L, sym_program_error,
                                "net:connect: port must be between 1 and 65535");

    int use_tls = 0, public_only = 0;
    long long timeout_ms = NET_DEFAULT_TIMEOUT_MS;
    const char *server_name_in = NULL;
    const char *ca_pem = NULL;
    rest = lisp_cdr(rest);
    while (rest != NIL && LISP_TYPE(rest) == LISP_CONS) {
        LispObject *kw = lisp_car(rest);
        LispObject *value_cell = lisp_cdr(rest);
        if (value_cell == NIL || LISP_TYPE(value_cell) != LISP_CONS)
            return lisp_raise_typed(L, sym_program_error,
                                    "net:connect: missing value for keyword argument");
        LispObject *value = lisp_car(value_cell);
        if (kw_is(kw, ":tls")) {
            use_tls = lisp_is_truthy(value);
        } else if (kw_is(kw, ":public-only")) {
            public_only = lisp_is_truthy(value);
        } else if (kw_is(kw, ":server-name")) {
            if (value == NIL)
                server_name_in = NULL;
            else
                server_name_in =
                    need_string(L, value, "net:connect: :server-name must be a string");
        } else if (kw_is(kw, ":ca")) {
            if (value == NIL)
                ca_pem = NULL;
            else
                ca_pem = need_string(L, value, "net:connect: :ca must be a PEM string");
        } else if (kw_is(kw, ":timeout")) {
            timeout_ms = parse_timeout(L, value);
        } else {
            return lisp_raise_typed(L, sym_program_error,
                                    "net:connect: unknown keyword argument");
        }
        rest = lisp_cdr(value_cell);
    }
    if (rest != NIL)
        return lisp_raise_typed(L, sym_program_error,
                                "net:connect: malformed keyword arguments");

    if (use_tls && ditty_tls_backend() == NULL)
        return net_raise(L, ":tls", "TLS support is not compiled in");

    /* The host's policy floor cannot be relaxed by the script. */
    if (L->net_policy & LISP_NET_PUBLIC_ONLY)
        public_only = 1;

    char host[NET_HOST_MAX];
    if (encode_host_name(host_in, host, sizeof(host)) != 0)
        return net_raisef(L, ":dns", "DNS: %s: invalid host name", host_in);
    char server_name[NET_HOST_MAX];
    if (server_name_in) {
        if (encode_host_name(server_name_in, server_name, sizeof(server_name)) != 0)
            return net_raise(L, ":tls", "net:connect: invalid :server-name");
    } else {
        snprintf(server_name, sizeof(server_name), "%s", host);
    }

    DittyAddr addrs[DITTY_DNS_CACHE_MAX_ADDRS];
    char err[NET_ERR_MAX] = "";
    int n = ditty_dns_resolve(lisp_dns(L), host, (int)port, addrs,
                              DITTY_DNS_CACHE_MAX_ADDRS, err, sizeof(err));
    if (n <= 0)
        return net_raise(L, ":dns", err[0] ? err : "DNS resolution failed");
    if (public_only) {
        n = ditty_net_keep_public(addrs, n);
        if (n == 0)
            return net_raisef(L, ":socket", "non-public address refused for %s",
                              host);
    }

    double deadline = deadline_after_ms(timeout_ms);
    DittyDial dial;
    ditty_dial_start(&dial, addrs, n, timeout_ms > 0 ? (int)timeout_ms : 1);
    intptr_t sock = -1;
    for (;;) {
        if (L->interrupted) {
            L->interrupted = 0;
            ditty_dial_close(&dial);
            lisp_raise_error(L, "Interrupted");
        }
        int st = ditty_dial_step(&dial);
        if (st == 1) {
            sock = ditty_dial_take(&dial);
            break;
        }
        if (st < 0) {
            snprintf(err, sizeof(err), "%s",
                     dial.error[0] ? dial.error : "connect failed");
            ditty_dial_close(&dial);
            return net_raisef(L, ":socket", "connect %s: %s", host, err);
        }
        int overall = ditty_until_ms(deadline);
        if (overall <= 0) {
            ditty_dial_close(&dial);
            return net_raisef(L, ":timeout",
                              "connect to %s timed out after %lld ms", host,
                              timeout_ms);
        }
        int attempt = ditty_dial_wait_ms(&dial);
        int ms = (attempt > 0 && attempt < overall) ? attempt : overall;
        if (ms <= 0)
            ms = 1;
        double wait_t = ditty_monotonic_seconds() + (double)ms / 1000.0;
        int w = wait_socket_until(L, dial.sock, DITTY_IO_WRITE, wait_t);
        if (w == -2) {
            ditty_dial_close(&dial);
            lisp_raise_error(L, "Interrupted");
        }
        if (w == -1) {
            ditty_dial_close(&dial);
            return net_raisef(L, ":socket", "connect to %s: wait failed", host);
        }
        /* w == 0: the attempt or overall deadline expired; step again. */
    }

    DittyTls *tls = NULL;
    DittyTlsConfig *cfg = NULL;
    int cfg_owned = 0;
    if (use_tls) {
        cfg = connect_tls_config(L, ca_pem, &cfg_owned, err, sizeof(err));
        if (!cfg) {
            ditty_net_close(sock);
            return net_raise(L, ":tls", err[0] ? err : "TLS configuration failed");
        }
        tls = ditty_tls_new(cfg, sock, server_name, err, sizeof(err));
        if (!tls) {
            if (cfg_owned)
                ditty_tls_config_free(cfg);
            ditty_net_close(sock);
            return net_raise(L, ":tls", err[0] ? err : "TLS setup failed");
        }
        const char *kind = ":tls";
        int hs = tls_handshake_until(L, tls, sock, deadline, err, sizeof(err),
                                     &kind);
        if (hs != 0) {
            ditty_tls_free(tls);
            if (cfg_owned)
                ditty_tls_config_free(cfg);
            ditty_net_close(sock);
            if (hs == -2)
                lisp_raise_error(L, "Interrupted");
            return net_raise(L, kind ? kind : ":tls",
                             err[0] ? err : "TLS handshake failed");
        }
    } else if (ca_pem) {
        /* Validate and retain the extra anchors for a later net:start-tls. */
        cfg = ditty_tls_config_new_pem(ca_pem, err, sizeof(err));
        if (!cfg) {
            ditty_net_close(sock);
            return net_raise(L, ":tls", err[0] ? err : "cannot parse CA PEM text");
        }
        cfg_owned = 1;
    }

    NetConn *c = calloc(1, sizeof(*c));
    if (!c) {
        if (tls)
            ditty_tls_free(tls);
        if (cfg_owned && cfg)
            ditty_tls_config_free(cfg);
        ditty_net_close(sock);
        lisp_raise_error(L, "out of memory");
    }
    c->sock = sock;
    c->tls = tls;
    c->tls_cfg = cfg;
    c->tls_cfg_owned = cfg_owned;
    c->is_tls = use_tls;
    c->read_interest = DITTY_IO_READ;
    snprintf(c->host, sizeof(c->host), "%s", host);
    snprintf(c->server_name, sizeof(c->server_name), "%s", server_name);
    return lisp_make_handle_poll(L, NET_CONNECTION_TYPE, c, net_conn_close,
                                 &net_conn_poll);
}

/* ---- net:write ---- */

static LispObject *builtin_net_write(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    if (args == NIL)
        return lisp_raise_typed(L, sym_program_error,
                                "net:write requires a connection and data");
    LispObject *handle = lisp_car(args);
    NetConn *c = require_connection(L, handle, "net:write");
    LispObject *rest = lisp_cdr(args);
    if (rest == NIL || LISP_TYPE(rest) != LISP_CONS)
        return lisp_raise_typed(L, sym_program_error, "net:write requires data");
    LispObject *data = lisp_car(rest);
    const unsigned char *bytes;
    size_t len;
    if (LISP_TYPE(data) == LISP_STRING) {
        const char *s = LISP_STR_VAL(data);
        bytes = (const unsigned char *)s;
        len = strlen(s);
    } else if (LISP_TYPE(data) == LISP_BYTEVECTOR) {
        bytes = LISP_BYTEVECTOR_DATA(data);
        len = LISP_BYTEVECTOR_LEN(data);
    } else {
        return lisp_raise_typed(L, sym_type_error,
                                "net:write: data must be a string or bytevector");
    }

    long long timeout_ms = NET_DEFAULT_TIMEOUT_MS;
    rest = lisp_cdr(rest);
    while (rest != NIL && LISP_TYPE(rest) == LISP_CONS) {
        LispObject *kw = lisp_car(rest);
        LispObject *value_cell = lisp_cdr(rest);
        if (value_cell == NIL || LISP_TYPE(value_cell) != LISP_CONS)
            return lisp_raise_typed(L, sym_program_error,
                                    "net:write: missing value for keyword argument");
        if (kw_is(kw, ":timeout"))
            timeout_ms = parse_timeout(L, lisp_car(value_cell));
        else
            return lisp_raise_typed(L, sym_program_error,
                                    "net:write: unknown keyword argument");
        rest = lisp_cdr(value_cell);
    }
    if (rest != NIL)
        return lisp_raise_typed(L, sym_program_error,
                                "net:write: malformed keyword arguments");

    if (len == 0)
        return lisp_make_integer(0);

    double deadline = deadline_after_ms(timeout_ms);
    size_t off = 0;
    char err[NET_ERR_MAX];
    while (off < len) {
        if (L->interrupted) {
            L->interrupted = 0;
            lisp_handle_close(handle);
            lisp_raise_error(L, "Interrupted");
        }
        size_t done = 0;
        unsigned interest = DITTY_IO_WRITE;
        const char *kind = ":socket";
        int r = conn_write_once(c, bytes + off, len - off, &done, &interest,
                                err, sizeof(err), &kind);
        if (r == 1) {
            off += done;
            continue;
        }
        if (r == -1) {
            lisp_handle_close(handle);
            return net_raise(L, kind ? kind : ":socket",
                             err[0] ? err : "write failed");
        }
        int w = wait_socket_until(L, c->sock, interest, deadline);
        if (w == -2) {
            lisp_handle_close(handle);
            lisp_raise_error(L, "Interrupted");
        }
        if (w == -1) {
            lisp_handle_close(handle);
            net_raise(L, ":socket", "net:write: socket wait failed");
        }
        if (w == 0) {
            /* A partial write cannot be abandoned safely (especially TLS):
             * the connection is closed and the timeout is signaled. */
            lisp_handle_close(handle);
            return net_raisef(L, ":timeout",
                              "net:write timed out after %lld ms; connection closed",
                              timeout_ms);
        }
    }
    return lisp_make_integer((long long)off);
}

/* ---- net:read ---- */

static LispObject *builtin_net_read(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    if (args == NIL)
        return lisp_raise_typed(L, sym_program_error,
                                "net:read requires a connection");
    LispObject *handle = lisp_car(args);
    NetConn *c = require_connection(L, handle, "net:read");
    long long max = NET_DEFAULT_MAX_READ;
    long long timeout_ms = NET_DEFAULT_TIMEOUT_MS;
    LispObject *rest = lisp_cdr(args);
    while (rest != NIL && LISP_TYPE(rest) == LISP_CONS) {
        LispObject *kw = lisp_car(rest);
        LispObject *value_cell = lisp_cdr(rest);
        if (value_cell == NIL || LISP_TYPE(value_cell) != LISP_CONS)
            return lisp_raise_typed(L, sym_program_error,
                                    "net:read: missing value for keyword argument");
        LispObject *value = lisp_car(value_cell);
        if (kw_is(kw, ":max")) {
            max = need_int(L, value, "net:read: :max must be an integer");
            if (max <= 0)
                return lisp_raise_typed(L, sym_program_error,
                                        "net:read: :max must be positive");
        } else if (kw_is(kw, ":timeout")) {
            timeout_ms = parse_timeout(L, value);
        } else {
            return lisp_raise_typed(L, sym_program_error,
                                    "net:read: unknown keyword argument");
        }
        rest = lisp_cdr(value_cell);
    }
    if (rest != NIL)
        return lisp_raise_typed(L, sym_program_error,
                                "net:read: malformed keyword arguments");

    double deadline = deadline_after_ms(timeout_ms);
    if (c->buf_off >= c->buf_len) {
        char err[NET_ERR_MAX];
        const char *kind = ":socket";
        int r = conn_fill_buf(L, c, deadline, err, sizeof(err), &kind);
        if (r == 0)
            return NIL;
        if (r == -1) {
            lisp_handle_close(handle);
            return net_raise(L, kind ? kind : ":socket",
                             err[0] ? err : "read failed");
        }
        if (r == -2)
            return lisp_intern(L, "timeout");
        if (r == -3)
            return lisp_raise_error(L, "Interrupted");
    }

    size_t avail = c->buf_len - c->buf_off;
    size_t take = avail;
    if ((unsigned long long)max < (unsigned long long)take)
        take = (size_t)max;
    LispObject *bv = lisp_make_bytevector(take);
    if (take > 0)
        memcpy(LISP_BYTEVECTOR_DATA(bv), c->buf + c->buf_off, take);
    c->buf_off += take;
    if (c->buf_off == c->buf_len)
        c->buf_off = c->buf_len = 0;
    return bv;
}

/* ---- net:read-line ---- */

static int line_append(NetConn *c, unsigned char ch)
{
    if (c->line_len >= NET_LINE_MAX)
        return 1; /* line too long */
    if (c->line_len >= c->line_cap) {
        size_t cap = c->line_cap ? c->line_cap : 256;
        while (cap <= c->line_len)
            cap *= 2;
        if (cap > NET_LINE_MAX)
            cap = NET_LINE_MAX;
        char *nb = realloc(c->line, cap);
        if (!nb)
            return -1;
        c->line = nb;
        c->line_cap = cap;
    }
    c->line[c->line_len++] = (char)ch;
    return 0;
}

static LispObject *finish_line(Lisp *L, NetConn *c)
{
    (void)L;
    size_t n = c->line_len;
    if (n > 0 && c->line[n - 1] == '\r')
        n--;
    char *out = GC_malloc(n * 3 + 1);
    utf8_sanitize((const unsigned char *)c->line, n, out);
    c->line_len = 0;
    return lisp_make_string(out);
}

static LispObject *builtin_net_read_line(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    if (args == NIL)
        return lisp_raise_typed(L, sym_program_error,
                                "net:read-line requires a connection");
    LispObject *handle = lisp_car(args);
    NetConn *c = require_connection(L, handle, "net:read-line");
    long long timeout_ms = NET_DEFAULT_TIMEOUT_MS;
    LispObject *rest = lisp_cdr(args);
    while (rest != NIL && LISP_TYPE(rest) == LISP_CONS) {
        LispObject *kw = lisp_car(rest);
        LispObject *value_cell = lisp_cdr(rest);
        if (value_cell == NIL || LISP_TYPE(value_cell) != LISP_CONS)
            return lisp_raise_typed(L, sym_program_error,
                                    "net:read-line: missing value for keyword argument");
        if (kw_is(kw, ":timeout"))
            timeout_ms = parse_timeout(L, lisp_car(value_cell));
        else
            return lisp_raise_typed(L, sym_program_error,
                                    "net:read-line: unknown keyword argument");
        rest = lisp_cdr(value_cell);
    }
    if (rest != NIL)
        return lisp_raise_typed(L, sym_program_error,
                                "net:read-line: malformed keyword arguments");

    double deadline = deadline_after_ms(timeout_ms);
    for (;;) {
        if (c->buf_off < c->buf_len) {
            while (c->buf_off < c->buf_len) {
                unsigned char ch = c->buf[c->buf_off++];
                if (ch == '\n')
                    return finish_line(L, c);
                int ap = line_append(c, ch);
                if (ap != 0) {
                    lisp_handle_close(handle);
                    if (ap > 0)
                        return net_raise(L, ":protocol",
                                         "net:read-line: line exceeds 64 KiB; connection closed");
                    lisp_raise_error(L, "out of memory");
                }
            }
            c->buf_off = c->buf_len = 0;
            continue;
        }
        if (c->eof) {
            if (c->line_len == 0)
                return NIL;
            return finish_line(L, c);
        }
        char err[NET_ERR_MAX];
        const char *kind = ":socket";
        int r = conn_fill_buf(L, c, deadline, err, sizeof(err), &kind);
        if (r == 1)
            continue;
        if (r == 0) {
            if (c->line_len == 0)
                return NIL;
            return finish_line(L, c);
        }
        if (r == -1) {
            lisp_handle_close(handle);
            return net_raise(L, kind ? kind : ":socket",
                             err[0] ? err : "read failed");
        }
        if (r == -2)
            return lisp_intern(L, "timeout");
        if (r == -3)
            return lisp_raise_error(L, "Interrupted");
    }
}

/* ---- net:start-tls ---- */

static LispObject *builtin_net_start_tls(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    if (args == NIL)
        return lisp_raise_typed(L, sym_program_error,
                                "net:start-tls requires a connection");
    LispObject *handle = lisp_car(args);
    NetConn *c = require_connection(L, handle, "net:start-tls");
    long long timeout_ms = NET_DEFAULT_TIMEOUT_MS;
    const char *server_name_in = NULL;
    const char *ca_pem = NULL;
    LispObject *rest = lisp_cdr(args);
    while (rest != NIL && LISP_TYPE(rest) == LISP_CONS) {
        LispObject *kw = lisp_car(rest);
        LispObject *value_cell = lisp_cdr(rest);
        if (value_cell == NIL || LISP_TYPE(value_cell) != LISP_CONS)
            return lisp_raise_typed(L, sym_program_error,
                                    "net:start-tls: missing value for keyword argument");
        LispObject *value = lisp_car(value_cell);
        if (kw_is(kw, ":timeout")) {
            timeout_ms = parse_timeout(L, value);
        } else if (kw_is(kw, ":server-name")) {
            if (value == NIL)
                server_name_in = NULL;
            else
                server_name_in =
                    need_string(L, value, "net:start-tls: :server-name must be a string");
        } else if (kw_is(kw, ":ca")) {
            if (value == NIL)
                ca_pem = NULL;
            else
                ca_pem = need_string(L, value, "net:start-tls: :ca must be a PEM string");
        } else {
            return lisp_raise_typed(L, sym_program_error,
                                    "net:start-tls: unknown keyword argument");
        }
        rest = lisp_cdr(value_cell);
    }
    if (rest != NIL)
        return lisp_raise_typed(L, sym_program_error,
                                "net:start-tls: malformed keyword arguments");

    if (c->is_tls)
        return net_raise(L, ":protocol", "net:start-tls: connection is already TLS");
    if (ditty_tls_backend() == NULL)
        return net_raise(L, ":tls", "TLS support is not compiled in");
    if (c->buf_off < c->buf_len || c->line_len > 0)
        return net_raise(L, ":protocol",
                         "net:start-tls: plaintext is still buffered; read it first");
    if (L->interrupted) {
        L->interrupted = 0;
        lisp_raise_error(L, "Interrupted");
    }
    int pending = ditty_net_wait(c->sock, DITTY_IO_READ, 0);
    if (pending == 1)
        return net_raise(L, ":protocol",
                         "net:start-tls: plaintext data is pending; refusing to start TLS");
    if (pending < 0)
        return net_raise(L, ":socket", "net:start-tls: socket wait failed");

    char server_name[NET_HOST_MAX];
    if (server_name_in) {
        if (encode_host_name(server_name_in, server_name, sizeof(server_name)) != 0)
            return net_raise(L, ":tls", "net:start-tls: invalid :server-name");
    } else {
        snprintf(server_name, sizeof(server_name), "%s", c->server_name);
    }

    char err[NET_ERR_MAX] = "";
    DittyTlsConfig *cfg = NULL;
    int candidate_owned = 0;
    if (ca_pem) {
        cfg = ditty_tls_config_new_pem(ca_pem, err, sizeof(err));
        if (!cfg)
            return net_raise(L, ":tls", err[0] ? err : "cannot parse CA PEM text");
        candidate_owned = 1;
    } else if (c->tls_cfg) {
        cfg = c->tls_cfg;
    } else {
        cfg = lisp_tls_config(L, err, sizeof(err));
        if (!cfg)
            return net_raise(L, ":tls", err[0] ? err : "TLS configuration failed");
    }

    DittyTls *tls = ditty_tls_new(cfg, c->sock, server_name, err, sizeof(err));
    if (!tls) {
        if (candidate_owned)
            ditty_tls_config_free(cfg);
        return net_raise(L, ":tls", err[0] ? err : "TLS setup failed");
    }

    double deadline = deadline_after_ms(timeout_ms);
    const char *kind = ":tls";
    int hs = tls_handshake_until(L, tls, c->sock, deadline, err, sizeof(err),
                                 &kind);
    if (hs != 0) {
        ditty_tls_free(tls);
        if (candidate_owned)
            ditty_tls_config_free(cfg);
        /* A started handshake may have put bytes on the wire: the connection
         * can no longer be used as plaintext. */
        lisp_handle_close(handle);
        if (hs == -2)
            lisp_raise_error(L, "Interrupted");
        return net_raise(L, kind ? kind : ":tls",
                         err[0] ? err : "TLS handshake failed");
    }

    if (candidate_owned) {
        if (c->tls_cfg_owned && c->tls_cfg)
            ditty_tls_config_free(c->tls_cfg);
        c->tls_cfg = cfg;
        c->tls_cfg_owned = 1;
    }
    c->tls = tls;
    c->is_tls = 1;
    snprintf(c->server_name, sizeof(c->server_name), "%s", server_name);
    return handle;
}

/* ---- net:wait ---- */

static LispObject *builtin_net_wait(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    if (args == NIL)
        return lisp_raise_typed(L, sym_program_error,
                                "net:wait requires a list of handles");
    LispObject *handles = lisp_car(args);
    long long timeout_ms = -1;
    LispObject *rest = lisp_cdr(args);
    if (rest != NIL && LISP_TYPE(rest) == LISP_CONS) {
        LispObject *value = lisp_car(rest);
        if (value != NIL) {
            if (LISP_TYPE(value) != LISP_INTEGER)
                return lisp_raise_typed(L, sym_type_error,
                                        "net:wait: timeout must be a non-negative integer, or nil");
            timeout_ms = LISP_INT_VAL(value);
            if (timeout_ms < 0)
                return lisp_raise_typed(L, sym_program_error,
                                        "net:wait: timeout cannot be negative");
        }
        rest = lisp_cdr(rest);
    }
    if (rest != NIL)
        return lisp_raise_typed(L, sym_program_error,
                                "net:wait takes at most 2 arguments");
    return lisp_wait_handles(L, handles, timeout_ms, "net:wait");
}

/* ---- net:close / net:connection? / net:tls-backend ---- */

static LispObject *builtin_net_close(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("net:close");
    LispObject *handle = lisp_car(args);
    if (!is_net_connection(handle))
        return lisp_raise_typed(L, sym_type_error,
                                "net:close requires a net connection");
    lisp_handle_close(handle);
    return NIL;
}

static LispObject *builtin_net_connection_question(Lisp *L, LispObject *args,
                                                   Environment *env)
{
    (void)env;
    CHECK_ARGS_1("net:connection?");
    return is_net_connection(lisp_car(args)) ? LISP_TRUE : NIL;
}

static LispObject *builtin_net_tls_backend(Lisp *L, LispObject *args,
                                           Environment *env)
{
    (void)L;
    (void)args;
    (void)env;
    const char *backend = ditty_tls_backend();
    return backend ? lisp_make_string(backend) : NIL;
}

/* ---- Per-interpreter default TLS config + module registration ---- */

static void tls_config_destroy(void *cfg)
{
    ditty_tls_config_free((DittyTlsConfig *)cfg);
}

struct DittyTlsConfig *lisp_tls_config(Lisp *L, char *err, size_t errcap)
{
    if (!L) {
        if (err && errcap)
            snprintf(err, errcap, "no interpreter");
        return NULL;
    }
    if (!L->tls_config) {
        L->tls_config = ditty_tls_config_new(NULL, err, errcap);
        if (L->tls_config)
            L->tls_config_destroy = tls_config_destroy;
    }
    return L->tls_config;
}

static const LispExport net_exports[] = {
    { "connect", builtin_net_connect,
      "Connect to a host and port; returns a net connection handle." },
    { "write", builtin_net_write,
      "Write a string or bytevector to a connection; returns bytes written." },
    { "read", builtin_net_read,
      "Read up to :max bytes; returns a bytevector, 'timeout, or nil at EOF." },
    { "read-line", builtin_net_read_line,
      "Read a CR/LF-stripped line; returns a string, 'timeout, or nil at EOF." },
    { "wait", builtin_net_wait,
      "Wait until any handle is ready; returns the ready handles or nil on timeout." },
    { "start-tls", builtin_net_start_tls,
      "Upgrade a plain connection to TLS; signals if plaintext is buffered." },
    { "close", builtin_net_close, "Close a net connection." },
    { "connection?", builtin_net_connection_question,
      "Return #t when the value is a net connection handle." },
    { "tls-backend", builtin_net_tls_backend,
      "Return the TLS backend name (\"mbedtls\") or nil when built without TLS." },
    { NULL, NULL, NULL },
};

void lisp_register_net(Lisp *L, unsigned policy)
{
    if (!L)
        return;
    L->net_policy |= policy & LISP_NET_PUBLIC_ONLY;
    L->wait_handles = lisp_wait_handles;
    lisp_define_module(L, "net", net_exports);
}
