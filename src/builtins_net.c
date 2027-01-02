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

/* Connect state machine. A connection is born DIALING and reaches
 * CONNECTED through an optional TLS handshake; TERMINAL is a tombstone
 * whose latched error every operation reports until net:close (or GC)
 * frees it. net:wait steps it: source/wait_ms follow the dial or the
 * handshake, ready is 1 for a terminal handle. */
typedef enum
{
    NET_CONN_DIALING,
    NET_CONN_HANDSHAKE,
    NET_CONN_CONNECTED,
    NET_CONN_TERMINAL,
} NetConnState;

typedef struct NetConn
{
    NetConnState state;
    DittyDial dial;          /* owns its socket while DIALING */
    intptr_t sock;           /* taken from the dial on connect; -1 until then */
    DittyTls *tls;           /* non-NULL once TLS is active or handshaking */
    DittyTlsConfig *tls_cfg; /* owned (:ca) or borrowed (interpreter default) */
    int tls_cfg_owned;
    int is_tls;            /* TLS requested (:tls) or active (start-tls) */
    unsigned hs_interest;  /* DITTY_IO_* the handshake last wanted */
    double deadline;       /* monotonic connect/handshake budget; 0 = none */
    long long timeout_ms;  /* for timeout messages */
    char err[NET_ERR_MAX]; /* latched terminal failure message */
    const char *err_kind;  /* latched terminal kind keyword, e.g. ":socket" */
    int eof;
    char host[NET_HOST_MAX];         /* encoded host from connect */
    char server_name[NET_HOST_MAX];  /* default SNI / verification name */
    unsigned char buf[NET_BUF_SIZE]; /* shared read buffer */
    size_t buf_len, buf_off;
    unsigned read_interest; /* socket interest for the read path (TLS may want write) */
    char *line;             /* partial line kept across read-line timeouts */
    size_t line_len, line_cap;
    /* Cooperative write state: present while a net:write-step sequence is
     * pending. The bytes are copied so the Lisp string/bytevector can be
     * collected while the fiber is suspended. Plain malloc-owned (NetConn
     * is invisible to Boehm GC). */
    unsigned char *wbuf;   /* owned copy of the remaining payload */
    size_t wlen;           /* total bytes of the current write */
    size_t woff;           /* bytes accepted so far */
    unsigned winterest;    /* DITTY_IO_* conn_write_once last asked for */
    double wdeadline;      /* monotonic write deadline */
    long long wtimeout_ms; /* for the timeout message */
    int wactive;           /* 1 while a step sequence is pending */
} NetConn;

/* Free any cooperative write state; safe on a clean connection. */
static void conn_write_clear(NetConn *c)
{
    if (!c)
        return;
    free(c->wbuf);
    c->wbuf = NULL;
    c->wlen = 0;
    c->woff = 0;
    c->winterest = 0;
    c->wdeadline = 0.0;
    c->wtimeout_ms = 0;
    c->wactive = 0;
}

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
    conn_write_clear(c);
    ditty_dial_close(&c->dial); /* closes dial.sock while DIALING */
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

/* ---- Connect state machine (dial walk + TLS handshake) ---- */

/* Milliseconds left before the connect/handshake budget, 0 when due, -1
 * when the connection has no budget (async :timeout 0). */
static int conn_deadline_left(const NetConn *c)
{
    if (c->deadline <= 0)
        return -1;
    return ditty_until_ms(c->deadline);
}

/* Latch a terminal failure: close the socket, free TLS state, keep the
 * handle (a tombstone until net:close / GC). Always returns -1. */
static int conn_fail(NetConn *c, const char *kind, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(c->err, sizeof(c->err), fmt, ap);
    va_end(ap);
    c->err_kind = kind;
    conn_write_clear(c);
    ditty_dial_close(&c->dial);
    if (c->tls) {
        ditty_tls_free(c->tls);
        c->tls = NULL;
    }
    if (c->sock >= 0) {
        ditty_net_close(c->sock);
        c->sock = -1;
    }
    c->state = NET_CONN_TERMINAL;
    return -1;
}

/* Advance the connect without blocking: one dial step or one TLS handshake
 * flight. 1 = connected, 0 = still in flight, -1 = terminal failure latched. */
static int conn_connect_step(NetConn *c)
{
    for (;;) {
        if (c->state == NET_CONN_CONNECTED)
            return 1;
        if (c->state == NET_CONN_TERMINAL)
            return -1;
        if (c->state == NET_CONN_DIALING) {
            int st = ditty_dial_step(&c->dial);
            if (st < 0) {
                return conn_fail(c, ":socket", "connect %s: %s", c->host,
                                 c->dial.error[0] ? c->dial.error
                                                  : "connect failed");
            }
            if (st == 0) {
                if (conn_deadline_left(c) == 0)
                    return conn_fail(c, ":timeout",
                                     "connect to %s timed out after %lld ms",
                                     c->host, c->timeout_ms);
                return 0;
            }
            c->sock = ditty_dial_take(&c->dial);
            if (!c->is_tls) {
                c->state = NET_CONN_CONNECTED;
                return 1;
            }
            char err[NET_ERR_MAX] = "";
            c->tls = ditty_tls_new(c->tls_cfg, c->sock, c->server_name, err,
                                   sizeof(err));
            if (!c->tls)
                return conn_fail(c, ":tls", "%s",
                                 err[0] ? err : "TLS setup failed");
            c->state = NET_CONN_HANDSHAKE;
            continue;
        }
        /* NET_CONN_HANDSHAKE: one attempt per step. */
        if (!c->tls)
            return conn_fail(c, ":tls", "TLS state is missing");
        DittyTlsStatus st = ditty_tls_handshake(c->tls);
        if (st == DITTY_TLS_OK) {
            c->state = NET_CONN_CONNECTED;
            return 1;
        }
        if (st == DITTY_TLS_WANT_READ || st == DITTY_TLS_WANT_WRITE) {
            c->hs_interest = st == DITTY_TLS_WANT_WRITE ? DITTY_IO_WRITE
                                                        : DITTY_IO_READ;
            if (conn_deadline_left(c) == 0)
                return conn_fail(c, ":timeout", "TLS handshake timed out");
            return 0;
        }
        if (st == DITTY_TLS_CLOSED)
            return conn_fail(c, ":closed",
                             "connection closed during TLS handshake");
        const char *e = ditty_tls_error(c->tls);
        return conn_fail(c, ":tls", "%s", e && *e ? e : "TLS handshake failed");
    }
}

/* Milliseconds until the connect needs stepping: the current attempt's or
 * handshake's budget, or -1 when it is purely interest-driven. */
static int conn_wait_ms(const NetConn *c)
{
    if (c->state == NET_CONN_DIALING) {
        int ms = ditty_dial_wait_ms(&c->dial);
        int left = conn_deadline_left(c);
        if (left >= 0 && (ms < 0 || left < ms))
            ms = left;
        return ms;
    }
    if (c->state == NET_CONN_HANDSHAKE)
        return conn_deadline_left(c);
    return -1;
}

/* The socket the connect is waiting on and its DITTY_IO_* interest. */
static intptr_t conn_wait_source(const NetConn *c, unsigned *interest)
{
    if (c->state == NET_CONN_DIALING) {
        if (interest)
            *interest = DITTY_IO_WRITE;
        return c->dial.n ? c->dial.sock : -1;
    }
    if (c->state == NET_CONN_HANDSHAKE) {
        if (interest)
            *interest = c->hs_interest ? c->hs_interest : DITTY_IO_READ;
        return c->sock;
    }
    if (interest)
        *interest = 0;
    return -1;
}

/* Milliseconds until the pending write deadline, -1 when no write is
 * pending. 0 means the deadline is due. */
static int conn_write_deadline_ms(const NetConn *c)
{
    if (!c->wactive || c->wdeadline <= 0)
        return -1;
    return ditty_until_ms(c->wdeadline);
}

/* Wait interface: a terminal handle is ready (a waiter wakes to collect
 * the error), a connecting handle reports the dial socket / handshake
 * interest, and a connected one buffered data, TLS plaintext, EOF or its
 * socket. While a cooperative write is pending the handle means writable
 * (or the write deadline due), never readable. */
static int net_conn_poll_ready(void *ptr)
{
    NetConn *c = ptr;
    if (!c)
        return 0;
    if (c->state == NET_CONN_TERMINAL)
        return 1;
    if (c->state != NET_CONN_CONNECTED)
        return 0;
    if (c->wactive)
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
    if (!c) {
        if (interest)
            *interest = 0;
        return -1;
    }
    if (c->state == NET_CONN_DIALING || c->state == NET_CONN_HANDSHAKE)
        return conn_wait_source(c, interest);
    if (c->state == NET_CONN_TERMINAL || c->sock < 0) {
        if (interest)
            *interest = 0;
        return -1;
    }
    if (interest) {
        if (c->wactive)
            *interest = c->winterest ? c->winterest : DITTY_IO_WRITE;
        else
            *interest = c->read_interest ? c->read_interest : DITTY_IO_READ;
    }
    return c->sock;
}

static int net_conn_poll_wait_ms(void *ptr)
{
    NetConn *c = ptr;
    if (!c)
        return -1;
    if (c->state == NET_CONN_DIALING || c->state == NET_CONN_HANDSHAKE) {
        int ms = conn_wait_ms(c);
        int wleft = conn_write_deadline_ms(c);
        if (wleft >= 0 && (ms < 0 || wleft < ms))
            ms = wleft;
        return ms;
    }
    if (c->state == NET_CONN_CONNECTED)
        return conn_write_deadline_ms(c);
    return -1; /* terminal handles are ready(); no deadline */
}

static const LispHandlePoll net_conn_poll = {
    net_conn_poll_ready,
    net_conn_poll_source,
    net_conn_poll_wait_ms,
};

/* Wait for socket interest until DEADLINE. 1 = ready, 0 = deadline expired,
 * -1 = wait error, -2 = interrupted (flag left set for lisp_check_interrupt). */
static int wait_socket_until(Lisp *L, intptr_t sock, unsigned interest,
                             double deadline)
{
    for (;;) {
        if (L->interrupted)
            return -2;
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

/* Drive a pending connect within DEADLINE (monotonic seconds; a due deadline
 * allows one step). 1 = connected, 0 = the budget expired, -1 = terminal
 * failure (message and kind copied out), -2 = interrupted (flag still set).
 * Never blocks past DEADLINE; an async connect is never driven here by
 * net:wait -- only operations call this. */
static int conn_connect_until(Lisp *L, NetConn *c, double deadline, char *err,
                              size_t errcap, const char **kind)
{
    for (;;) {
        int st = conn_connect_step(c);
        if (st == 1)
            return 1;
        if (st < 0) {
            if (err && errcap)
                snprintf(err, errcap, "%s", c->err);
            if (kind)
                *kind = c->err_kind;
            return -1;
        }
        if (L->interrupted)
            return -2;
        int left = ditty_until_ms(deadline);
        if (left <= 0)
            return 0;
        int wait_ms = conn_wait_ms(c);
        if (wait_ms == 0)
            continue; /* the next step opens a socket or advances */
        if (wait_ms > 0 && wait_ms < left)
            left = wait_ms;
        unsigned interest = 0;
        intptr_t sock = conn_wait_source(c, &interest);
        if (sock < 0 || !interest)
            continue;
        double until = ditty_monotonic_seconds() + (double)left / 1000.0;
        int w = wait_socket_until(L, sock, interest, until);
        if (w == -2)
            return -2;
        if (w == -1) {
            if (err && errcap)
                snprintf(err, errcap, "wait failed");
            if (kind)
                *kind = ":socket";
            return -1;
        }
        /* w == 0: an attempt or the budget expired; step again. */
    }
}

/* Finish a pending connect within the operation's DEADLINE. 1 = connected,
 * 0 = the operation's budget expired (the handle keeps connecting), -2 =
 * interrupted (flag still set). A terminal connection raises its latched
 * error; the handle stays open as a tombstone. */
static int require_connected(Lisp *L, NetConn *c, double deadline)
{
    if (c->state == NET_CONN_CONNECTED)
        return 1;
    char err[NET_ERR_MAX] = "";
    const char *kind = NULL;
    int r = conn_connect_until(L, c, deadline, err, sizeof(err), &kind);
    if (r == -1)
        net_raise(L, (kind && kind[0]) ? kind : ":socket",
                  err[0] ? err : "connect failed");
    return r;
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

/* ---- Cooperative write engine ---- */

/* Raise the connection's latched terminal error, clearing any pending write
 * state. The handle stays open as a tombstone (blocking parity). */
static _Noreturn LispObject *conn_write_raise_latched(Lisp *L, NetConn *c)
{
    const char *kind = (c->err_kind && c->err_kind[0]) ? c->err_kind : ":socket";
    const char *msg = c->err[0] ? c->err : "connect failed";
    conn_write_clear(c);
    lisp_raise_typed_data(L, sym_network_error, msg,
                          lisp_make_keyword(L, kind));
}

/* Close the connection and signal the blocking net:write timeout message. */
static _Noreturn LispObject *conn_write_timeout(Lisp *L, LispObject *handle,
                                                NetConn *c)
{
    long long ms = c->wtimeout_ms;
    conn_write_clear(c);
    lisp_handle_close(handle);
    net_raisef(L, ":timeout",
               "net:write timed out after %lld ms; connection closed", ms);
}

/* Copy BYTES into the connection's owned pending buffer and arm the write
 * deadline. LEN must be positive and no write may already be pending. */
static void conn_write_begin(Lisp *L, NetConn *c, const unsigned char *bytes,
                             size_t len, long long timeout_ms,
                             double deadline)
{
    unsigned char *copy = malloc(len);
    if (!copy)
        lisp_raise_error(L, "out of memory");
    memcpy(copy, bytes, len);
    conn_write_clear(c);
    c->wbuf = copy;
    c->wlen = len;
    c->woff = 0;
    c->winterest = DITTY_IO_WRITE;
    c->wtimeout_ms = timeout_ms;
    c->wdeadline = deadline;
    c->wactive = 1;
}

/* Advance the pending write without waiting (I16). Returns the total byte
 * count when complete, :pending when the socket would block or the connect
 * is still in flight, and raises on terminal/error/timeout/interrupt exactly
 * like blocking net:write (I15). */
static LispObject *conn_write_advance(Lisp *L, LispObject *handle, NetConn *c)
{
    if (c->state == NET_CONN_TERMINAL)
        conn_write_raise_latched(L, c);
    if (L->interrupted) {
        conn_write_clear(c);
        lisp_handle_close(handle);
        lisp_check_interrupt(L);
    }
    if (c->state != NET_CONN_CONNECTED) {
        int st = conn_connect_step(c);
        if (st < 0)
            conn_write_raise_latched(L, c);
        if (st == 0) {
            /* Match the poll table's wait_ms == 0 "due" check exactly. */
            if (conn_write_deadline_ms(c) == 0)
                conn_write_timeout(L, handle, c);
            return lisp_make_keyword(L, ":pending");
        }
    }
    while (c->woff < c->wlen) {
        if (L->interrupted) {
            conn_write_clear(c);
            lisp_handle_close(handle);
            lisp_check_interrupt(L);
        }
        size_t done = 0;
        unsigned interest = DITTY_IO_WRITE;
        char err[NET_ERR_MAX] = "";
        const char *kind = ":socket";
        int r = conn_write_once(c, c->wbuf + c->woff, c->wlen - c->woff,
                                &done, &interest, err, sizeof(err), &kind);
        if (r == 1) {
            c->woff += done;
            if (c->woff == c->wlen) {
                size_t total = c->wlen;
                conn_write_clear(c);
                return lisp_make_integer((long long)total);
            }
            continue;
        }
        if (r == -1) {
            conn_write_clear(c);
            lisp_handle_close(handle);
            return net_raise(L, kind ? kind : ":socket",
                             err[0] ? err : "write failed");
        }
        c->winterest = interest;
        /* Match the poll table's wait_ms == 0 "due" check exactly. */
        if (conn_write_deadline_ms(c) == 0)
            conn_write_timeout(L, handle, c);
        return lisp_make_keyword(L, ":pending");
    }
    size_t total = c->wlen;
    conn_write_clear(c);
    return lisp_make_integer((long long)total);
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
        if (L->interrupted)
            return -3;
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

    int use_tls = 0, public_only = 0, async = 0;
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
        } else if (kw_is(kw, ":async")) {
            async = lisp_is_truthy(value);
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

    /* TLS configuration and :ca validation happen before dialing, so a bad
     * :ca still raises from net:connect and the state machine never needs
     * the interpreter. */
    DittyTlsConfig *cfg = NULL;
    int cfg_owned = 0;
    if (use_tls) {
        cfg = connect_tls_config(L, ca_pem, &cfg_owned, err, sizeof(err));
        if (!cfg)
            return net_raise(L, ":tls", err[0] ? err : "TLS configuration failed");
    } else if (ca_pem) {
        /* Validate and retain the extra anchors for a later net:start-tls. */
        cfg = ditty_tls_config_new_pem(ca_pem, err, sizeof(err));
        if (!cfg)
            return net_raise(L, ":tls", err[0] ? err : "cannot parse CA PEM text");
        cfg_owned = 1;
    }

    NetConn *c = calloc(1, sizeof(*c));
    if (!c) {
        if (cfg_owned && cfg)
            ditty_tls_config_free(cfg);
        lisp_raise_error(L, "out of memory");
    }
    c->state = NET_CONN_DIALING;
    c->sock = -1;
    c->tls_cfg = cfg;
    c->tls_cfg_owned = cfg_owned;
    c->is_tls = use_tls;
    c->read_interest = DITTY_IO_READ;
    c->timeout_ms = timeout_ms;
    snprintf(c->host, sizeof(c->host), "%s", host);
    snprintf(c->server_name, sizeof(c->server_name), "%s", server_name);
    if (async) {
        /* :timeout 0 disables the self-timeout; each address still gets the
         * default attempt budget so a dead one is abandoned. */
        c->deadline = timeout_ms > 0 ? deadline_after_ms(timeout_ms) : 0.0;
        ditty_dial_start(&c->dial, addrs, n,
                         timeout_ms > 0 ? (int)timeout_ms
                                        : DITTY_NET_CONNECT_ATTEMPT_MS);
    } else {
        c->deadline = deadline_after_ms(timeout_ms);
        ditty_dial_start(&c->dial, addrs, n, timeout_ms > 0 ? (int)timeout_ms : 1);
    }

    LispObject *handle = lisp_make_handle_poll(L, NET_CONNECTION_TYPE, c,
                                               net_conn_close, &net_conn_poll);
    if (async)
        return handle;

    /* Synchronous: drive the same state machine to completion. */
    char cerr[NET_ERR_MAX] = "";
    const char *kind = NULL;
    int r = conn_connect_until(L, c, c->deadline, cerr, sizeof(cerr), &kind);
    if (r == 1)
        return handle;
    lisp_handle_close(handle);
    if (r == -2)
        lisp_check_interrupt(L);
    if (r == 0)
        return net_raisef(L, ":timeout",
                          "connect to %s timed out after %lld ms", host,
                          timeout_ms);
    return net_raise(L, (kind && kind[0]) ? kind : ":socket",
                     cerr[0] ? cerr : "connect failed");
}

/* ---- net:write / net:write-step ---- */

typedef struct NetWriteArgs
{
    LispObject *handle;
    NetConn *conn;
    const unsigned char *bytes;
    size_t len;
    long long timeout_ms;
} NetWriteArgs;

/* The shared net:write argument validator (who = "net:write"): argument
 * shape, connection, closed handle, data type, options and :timeout.
 * Produces net:write's exact error objects/messages for both write paths. */
static void net_write_parse(Lisp *L, LispObject *args, NetWriteArgs *out)
{
    if (args == NIL)
        lisp_raise_typed(L, sym_program_error,
                         "net:write requires a connection and data");
    LispObject *handle = lisp_car(args);
    NetConn *c = require_connection(L, handle, "net:write");
    LispObject *rest = lisp_cdr(args);
    if (rest == NIL || LISP_TYPE(rest) != LISP_CONS)
        lisp_raise_typed(L, sym_program_error, "net:write requires data");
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
        lisp_raise_typed(L, sym_type_error,
                         "net:write: data must be a string or bytevector");
    }

    long long timeout_ms = NET_DEFAULT_TIMEOUT_MS;
    rest = lisp_cdr(rest);
    while (rest != NIL && LISP_TYPE(rest) == LISP_CONS) {
        LispObject *kw = lisp_car(rest);
        LispObject *value_cell = lisp_cdr(rest);
        if (value_cell == NIL || LISP_TYPE(value_cell) != LISP_CONS)
            lisp_raise_typed(L, sym_program_error,
                             "net:write: missing value for keyword argument");
        if (kw_is(kw, ":timeout"))
            timeout_ms = parse_timeout(L, lisp_car(value_cell));
        else
            lisp_raise_typed(L, sym_program_error,
                             "net:write: unknown keyword argument");
        rest = lisp_cdr(value_cell);
    }
    if (rest != NIL)
        lisp_raise_typed(L, sym_program_error,
                         "net:write: malformed keyword arguments");

    out->handle = handle;
    out->conn = c;
    out->bytes = bytes;
    out->len = len;
    out->timeout_ms = timeout_ms;
}

/* Blocking write: validate, start the cooperative write and wait until it
 * completes, sharing conn_write_advance with net:write-step. */
static LispObject *builtin_net_write(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    NetWriteArgs w;
    net_write_parse(L, args, &w);
    LispObject *handle = w.handle;
    NetConn *c = w.conn;
    if (c->wactive)
        return lisp_raise_typed(
            L, sym_program_error,
            "net:write: a write is already pending on this connection");
    if (w.len == 0)
        return lisp_make_integer(0);
    if (c->state == NET_CONN_TERMINAL)
        conn_write_raise_latched(L, c);

    double deadline = deadline_after_ms(w.timeout_ms);
    conn_write_begin(L, c, w.bytes, w.len, w.timeout_ms, deadline);
    LispObject *pending = lisp_make_keyword(L, ":pending");
    for (;;) {
        LispObject *r = conn_write_advance(L, handle, c);
        if (r != pending)
            return r;
        if (c->state != NET_CONN_CONNECTED) {
            /* Still dialing/handshaking: wait on the connect source or the
             * write deadline, exactly like the old require_connected loop. */
            int left = ditty_until_ms(c->wdeadline);
            if (left <= 0)
                conn_write_timeout(L, handle, c);
            int wait_ms = conn_wait_ms(c);
            if (wait_ms == 0)
                continue;
            if (wait_ms > 0 && wait_ms < left)
                left = wait_ms;
            unsigned interest = 0;
            intptr_t sock = conn_wait_source(c, &interest);
            if (sock < 0 || !interest)
                continue;
            double until = ditty_monotonic_seconds() + (double)left / 1000.0;
            int wr = wait_socket_until(L, sock, interest, until);
            if (wr == -2) {
                conn_write_clear(c);
                lisp_handle_close(handle);
                lisp_check_interrupt(L);
            }
            if (wr == -1) {
                conn_write_clear(c);
                lisp_handle_close(handle);
                net_raise(L, ":socket", "net:write: socket wait failed");
            }
            continue;
        }
        int wr = wait_socket_until(
            L, c->sock,
            c->winterest ? c->winterest : DITTY_IO_WRITE, c->wdeadline);
        if (wr == -2) {
            conn_write_clear(c);
            lisp_handle_close(handle);
            lisp_check_interrupt(L);
        }
        if (wr == -1) {
            conn_write_clear(c);
            lisp_handle_close(handle);
            net_raise(L, ":socket", "net:write: socket wait failed");
        }
        if (wr == 0) {
            /* A partial write cannot be abandoned safely (especially TLS):
             * the connection is closed and the timeout is signaled. */
            conn_write_timeout(L, handle, c);
        }
    }
}

/* Non-blocking cooperative write: start (CONN DATA [:timeout MS]) or
 * advance (CONN) a pending write; returns bytes written or :pending. */
static LispObject *builtin_net_write_step(Lisp *L, LispObject *args,
                                          Environment *env)
{
    (void)env;
    if (args != NIL && lisp_cdr(args) == NIL) {
        LispObject *handle = lisp_car(args);
        NetConn *c = require_connection(L, handle, "net:write");
        if (c->wactive)
            return conn_write_advance(L, handle, c);
        if (c->state == NET_CONN_TERMINAL)
            conn_write_raise_latched(L, c);
        return lisp_raise_typed(L, sym_program_error,
                                "net:write-step: no write is pending");
    }
    NetWriteArgs w;
    net_write_parse(L, args, &w);
    LispObject *handle = w.handle;
    NetConn *c = w.conn;
    if (c->wactive)
        return lisp_raise_typed(
            L, sym_program_error,
            "net:write: a write is already pending on this connection");
    if (w.len == 0)
        return lisp_make_integer(0);
    if (c->state == NET_CONN_TERMINAL)
        conn_write_raise_latched(L, c);
    double deadline = deadline_after_ms(w.timeout_ms);
    conn_write_begin(L, c, w.bytes, w.len, w.timeout_ms, deadline);
    return conn_write_advance(L, handle, c);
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
    if (c->wactive)
        return lisp_raise_typed(
            L, sym_program_error,
            "net:read: a write is pending on this connection");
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
    int cr = require_connected(L, c, deadline);
    if (cr == -2)
        lisp_check_interrupt(L);
    if (cr == 0)
        return lisp_intern(L, "timeout");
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
            lisp_check_interrupt(L);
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
    if (c->wactive)
        return lisp_raise_typed(
            L, sym_program_error,
            "net:read-line: a write is pending on this connection");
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
    int cr = require_connected(L, c, deadline);
    if (cr == -2)
        lisp_check_interrupt(L);
    if (cr == 0)
        return lisp_intern(L, "timeout");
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
            lisp_check_interrupt(L);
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
    if (c->wactive)
        return lisp_raise_typed(
            L, sym_program_error,
            "net:start-tls: a write is pending on this connection");
    long long timeout_ms = NET_DEFAULT_TIMEOUT_MS;
    const char *server_name_in = NULL;
    const char *ca_pem = NULL;
    int async = 0;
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
        } else if (kw_is(kw, ":async")) {
            async = lisp_is_truthy(value);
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

    /* A handle from an async net:connect may still be connecting. */
    double deadline = deadline_after_ms(timeout_ms);
    int cr = require_connected(L, c, deadline);
    if (cr == -2) {
        lisp_handle_close(handle);
        lisp_check_interrupt(L);
    }
    if (cr == 0) {
        lisp_handle_close(handle);
        return net_raisef(L, ":timeout",
                          "net:start-tls timed out after %lld ms; connection closed",
                          timeout_ms);
    }

    if (c->is_tls)
        return net_raise(L, ":protocol", "net:start-tls: connection is already TLS");
    if (ditty_tls_backend() == NULL)
        return net_raise(L, ":tls", "TLS support is not compiled in");
    if (c->buf_off < c->buf_len || c->line_len > 0)
        return net_raise(L, ":protocol",
                         "net:start-tls: plaintext is still buffered; read it first");
    if (L->interrupted)
        lisp_check_interrupt(L);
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

    /* Install the TLS state on the connection before driving anything: the
     * handle owns the config and frees both on close. */
    if (candidate_owned) {
        if (c->tls_cfg_owned && c->tls_cfg)
            ditty_tls_config_free(c->tls_cfg);
        c->tls_cfg = cfg;
        c->tls_cfg_owned = 1;
    }
    c->tls = tls;
    c->is_tls = 1;
    snprintf(c->server_name, sizeof(c->server_name), "%s", server_name);
    c->timeout_ms = timeout_ms;
    c->deadline = timeout_ms > 0 ? deadline : 0.0;
    c->state = NET_CONN_HANDSHAKE;
    c->hs_interest = DITTY_IO_READ;
    if (async)
        return handle;

    /* Synchronous: one state-machine step at a time, waiting on the socket
     * interest the handshake asks for. 0 = done, -1 = failed, -2 =
     * interrupted. */
    const char *kind = ":tls";
    for (;;) {
        if (L->interrupted)
            lisp_check_interrupt(L);
        if (conn_connect_step(c) == 1)
            break;
        if (c->state == NET_CONN_TERMINAL) {
            /* A started handshake may have put bytes on the wire: the
             * connection can no longer be used as plaintext. */
            kind = c->err_kind ? c->err_kind : ":tls";
            snprintf(err, sizeof(err), "%s",
                     c->err[0] ? c->err : "TLS handshake failed");
            lisp_handle_close(handle);
            return net_raise(L, kind, err);
        }
        int left = ditty_until_ms(deadline);
        if (left <= 0) {
            lisp_handle_close(handle);
            return net_raise(L, ":timeout", "TLS handshake timed out");
        }
        unsigned interest = 0;
        intptr_t sock = conn_wait_source(c, &interest);
        int w = wait_socket_until(
            L, sock, interest,
            ditty_monotonic_seconds() + (double)left / 1000.0);
        if (w == -2) {
            lisp_handle_close(handle);
            lisp_check_interrupt(L);
        }
        if (w == -1) {
            lisp_handle_close(handle);
            return net_raise(L, ":socket", "net:start-tls: wait failed");
        }
    }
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

/* ---- net:step ---- */

/* One non-blocking connect/handshake step. Never reads or writes user data
 * and never clears a latched outcome: a failed or cancelled terminal handle
 * keeps its tombstone state and reports the stored error. */
static LispObject *builtin_net_step(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("net:step");
    LispObject *handle = lisp_car(args);
    NetConn *c = require_connection(L, handle, "net:step");
    switch (c->state) {
    case NET_CONN_CONNECTED:
        return lisp_make_keyword(L, ":connected");
    case NET_CONN_DIALING:
    case NET_CONN_HANDSHAKE:
    {
        int st = conn_connect_step(c);
        if (st == 1)
            return lisp_make_keyword(L, ":connected");
        if (st == 0)
            return lisp_make_keyword(L, ":connecting");
        break; /* terminal failure latched: report the stored error */
    }
    case NET_CONN_TERMINAL:
    default:
        break;
    }
    return net_raise(L,
                     (c->err_kind && c->err_kind[0]) ? c->err_kind : ":socket",
                     c->err[0] ? c->err : "connect failed");
}

/* ---- net:close / net:connection? / net:tls-backend ---- */

/* ---- net:connecting? / net:cancel ---- */

static LispObject *builtin_net_connecting_question(Lisp *L, LispObject *args,
                                                   Environment *env)
{
    (void)env;
    CHECK_ARGS_1("net:connecting?");
    LispObject *obj = lisp_car(args);
    if (!is_net_connection(obj))
        return lisp_raise_typed(L, sym_type_error,
                                "net:connecting? requires a net connection");
    NetConn *c = LISP_HANDLE_PTR(obj);
    if (!c)
        return NIL; /* closed */
    return (c->state == NET_CONN_DIALING || c->state == NET_CONN_HANDSHAKE)
               ? LISP_TRUE
               : NIL;
}

static LispObject *builtin_net_cancel(Lisp *L, LispObject *args,
                                      Environment *env)
{
    (void)env;
    CHECK_ARGS_1("net:cancel");
    LispObject *handle = lisp_car(args);
    NetConn *c = require_connection(L, handle, "net:cancel");
    if (c->state == NET_CONN_TERMINAL)
        return NIL; /* already terminal: the first latched outcome wins */
    int was_connected = c->state == NET_CONN_CONNECTED;
    char msg[NET_ERR_MAX];
    snprintf(msg, sizeof(msg), was_connected ? "connection to %s cancelled" : "connect to %s cancelled",
             c->host);
    conn_fail(c, ":cancelled", "%s", msg);
    return NIL;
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
    { "write-step", builtin_net_write_step,
      "Start or advance a cooperative write; returns bytes written or :pending." },
    { "read", builtin_net_read,
      "Read up to :max bytes; returns a bytevector, 'timeout, or nil at EOF." },
    { "read-line", builtin_net_read_line,
      "Read a CR/LF-stripped line; returns a string, 'timeout, or nil at EOF." },
    { "wait", builtin_net_wait,
      "Wait until any handle is ready; returns the ready handles or nil on timeout." },
    { "step", builtin_net_step,
      "Advance an async connection one non-blocking step; returns :connected or :connecting." },
    { "start-tls", builtin_net_start_tls,
      "Upgrade a plain connection to TLS; signals if plaintext is buffered." },
    { "connecting?", builtin_net_connecting_question,
      "Return #t while an async connection is still dialing or handshaking." },
    { "cancel", builtin_net_cancel,
      "Abort a connection; later operations signal network-error :cancelled." },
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
