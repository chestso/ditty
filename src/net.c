/* net.c - see include/ditty/net.h
 *
 * The connect probe is carried over unchanged from the original HTTP
 * socket layer; its platform notes matter, keep them.
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#ifdef _WIN32
#include <winsock2.h> /* before windows.h */
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
#endif

#include <stdio.h>
#include <string.h>

#include "ditty/net.h"
#include "ditty_clock.h"
#include "http_addr_policy.h"

#define RESOLVE_MAX 16

typedef char ditty_addr_holds_a_sockaddr
    [(sizeof(struct sockaddr_storage) <= 128) ? 1 : -1];

static int net_init(void)
{
#ifdef _WIN32
    static int started;
    if (!started) {
        WSADATA d;
        if (WSAStartup(MAKEWORD(2, 2), &d) != 0)
            return -1;
        started = 1;
    }
#endif
    return 0;
}

static void error_text(int code, char *out, size_t cap)
{
#ifdef _WIN32
    snprintf(out, cap, "WSA error %d", code);
#else
    snprintf(out, cap, "%s", strerror(code));
#endif
}

void ditty_net_close(intptr_t sock)
{
    if (sock < 0)
        return;
#ifdef _WIN32
    closesocket((SOCKET)sock);
#else
    close((int)sock);
#endif
}

long ditty_net_send(intptr_t sock, const void *buf, size_t len, char *err,
                    size_t errcap)
{
    if (sock < 0) {
        if (err && errcap)
            snprintf(err, errcap, "not connected");
        return -1;
    }
    if (len > 0x7fffffff)
        len = 0x7fffffff;
#ifdef _WIN32
    int n;
    do {
        n = send((SOCKET)sock, (const char *)buf, (int)len, 0);
    } while (n < 0 && WSAGetLastError() == WSAEINTR);
    if (n < 0) {
        int e = WSAGetLastError();
        if (e == WSAEWOULDBLOCK || e == WSAEINTR)
            return DITTY_IO_WOULD_BLOCK;
        if (err && errcap)
            error_text(e, err, errcap);
        return -1;
    }
    return (long)n;
#else
#ifdef MSG_NOSIGNAL
    const int flags = MSG_NOSIGNAL; /* a dead peer is EPIPE, not SIGPIPE */
#else
    const int flags = 0; /* BSD/macOS: SO_NOSIGPIPE, set by open_socket */
#endif
    ssize_t n;
    do {
        n = send((int)sock, buf, len, flags);
    } while (n < 0 && errno == EINTR);
    if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
            return DITTY_IO_WOULD_BLOCK;
        if (err && errcap)
            error_text(errno, err, errcap);
        return -1;
    }
    return (long)n;
#endif
}

long ditty_net_recv(intptr_t sock, void *buf, size_t len, char *err,
                    size_t errcap)
{
    if (sock < 0) {
        if (err && errcap)
            snprintf(err, errcap, "not connected");
        return -1;
    }
    if (len > 0x7fffffff)
        len = 0x7fffffff;
#ifdef _WIN32
    int n;
    do {
        n = recv((SOCKET)sock, (char *)buf, (int)len, 0);
    } while (n < 0 && WSAGetLastError() == WSAEINTR);
    if (n < 0) {
        int e = WSAGetLastError();
        if (e == WSAEWOULDBLOCK || e == WSAEINTR)
            return DITTY_IO_WOULD_BLOCK;
        if (err && errcap)
            error_text(e, err, errcap);
        return -1;
    }
    return (long)n;
#else
    ssize_t n;
    do {
        n = recv((int)sock, buf, len, 0);
    } while (n < 0 && errno == EINTR);
    if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
            return DITTY_IO_WOULD_BLOCK;
        if (err && errcap)
            error_text(errno, err, errcap);
        return -1;
    }
    return (long)n;
#endif
}

int ditty_net_resolve(void *ud, const char *host, int port, DittyAddr *out,
                      int cap, char *err, size_t errcap)
{
    (void)ud;
    if (net_init() != 0) {
        snprintf(err, errcap, "WSAStartup failed");
        return -1;
    }
    char portstr[12];
    snprintf(portstr, sizeof(portstr), "%d", port);
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    int rc = getaddrinfo(host, portstr, &hints, &res);
    if (rc != 0 || !res) {
        snprintf(err, errcap, "DNS: %s: %s", host,
                 rc != 0 ? gai_strerror(rc) : "no addresses");
        return -1;
    }
    int n = 0;
    for (struct addrinfo *ai = res; ai && n < cap; ai = ai->ai_next) {
        if ((size_t)ai->ai_addrlen > sizeof(out[n].u.bytes))
            continue;
        memcpy(out[n].u.bytes, ai->ai_addr, ai->ai_addrlen);
        out[n].len = (unsigned)ai->ai_addrlen;
        n++;
    }
    freeaddrinfo(res);
    if (n == 0) {
        snprintf(err, errcap, "DNS: %s: no usable addresses", host);
        return -1;
    }
    return n;
}

static const struct sockaddr *sa(const DittyAddr *a)
{
    return (const struct sockaddr *)(const void *)a->u.bytes;
}

int ditty_addr_format(const DittyAddr *addr, char *out, size_t cap)
{
    if (!addr || !out || cap == 0 || addr->len == 0 ||
        addr->len > sizeof(addr->u.bytes))
        return -1;
    if (net_init() != 0)
        return -1;
    char host[128];
    if (getnameinfo(sa(addr), addr->len, host, sizeof(host), NULL, 0,
                    NI_NUMERICHOST) != 0)
        return -1;
    size_t len = strlen(host);
    if (len + 1 > cap)
        return -1;
    memcpy(out, host, len + 1);
    return 0;
}

int ditty_addr_parse(const char *text, DittyAddr *out)
{
    if (!text || !out || !text[0])
        return -1;
    if (net_init() != 0)
        return -1;
    const char *p = text;
    size_t len = strlen(text);
    if (len >= 2 && p[0] == '[' && p[len - 1] == ']') {
        p++;
        len -= 2;
    }
    char buf[INET6_ADDRSTRLEN];
    if (len == 0 || len >= sizeof(buf))
        return -1;
    memcpy(buf, p, len);
    buf[len] = '\0';

    struct sockaddr_in v4;
    memset(&v4, 0, sizeof(v4));
    if (inet_pton(AF_INET, buf, &v4.sin_addr) == 1) {
        if (sizeof(v4) > sizeof(out->u.bytes))
            return -1;
        v4.sin_family = AF_INET;
        memset(out, 0, sizeof(*out));
        memcpy(out->u.bytes, &v4, sizeof(v4));
        out->len = (unsigned)sizeof(v4);
        return 0;
    }
    struct sockaddr_in6 v6;
    memset(&v6, 0, sizeof(v6));
    if (inet_pton(AF_INET6, buf, &v6.sin6_addr) == 1) {
        if (sizeof(v6) > sizeof(out->u.bytes))
            return -1;
        v6.sin6_family = AF_INET6;
        memset(out, 0, sizeof(*out));
        memcpy(out->u.bytes, &v6, sizeof(v6));
        out->len = (unsigned)sizeof(v6);
        return 0;
    }
    return -1;
}

int ditty_net_keep_public(DittyAddr *addrs, int n)
{
    int kept = 0;
    for (int i = 0; i < n; i++) {
        int public = 0;
        if (sa(&addrs[i])->sa_family == AF_INET) {
            struct sockaddr_in in;
            memcpy(&in, addrs[i].u.bytes, sizeof(in));
            unsigned char b[4];
            memcpy(b, &in.sin_addr.s_addr, sizeof(b));
            public = http_addr_is_public(4, b);
        } else if (sa(&addrs[i])->sa_family == AF_INET6) {
            struct sockaddr_in6 in6;
            memcpy(&in6, addrs[i].u.bytes, sizeof(in6));
            public = http_addr_is_public(6, in6.sin6_addr.s6_addr);
        }
        if (public)
            addrs[kept++] = addrs[i];
    }
    return kept;
}

/* A non-blocking, close-on-exec, SIGPIPE-quiet TCP socket, or -1. */
static intptr_t open_socket(int family)
{
#ifdef _WIN32
    /* socket() handles are inheritable; this flag refuses that. */
    SOCKET s = WSASocketW(family, SOCK_STREAM, IPPROTO_TCP, NULL, 0,
                          WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
    if (s == INVALID_SOCKET)
        return -1;
    u_long mode = 1;
    if (ioctlsocket(s, FIONBIO, &mode) != 0) {
        closesocket(s);
        return -1;
    }
    return (intptr_t)s;
#else
#ifdef SOCK_CLOEXEC
    int fd = socket(family, SOCK_STREAM | SOCK_CLOEXEC, IPPROTO_TCP);
#else
    int fd = socket(family, SOCK_STREAM, IPPROTO_TCP);
#endif
    if (fd < 0)
        return -1;
    int fl = fcntl(fd, F_GETFD);
    if (fl >= 0)
        (void)fcntl(fd, F_SETFD, fl | FD_CLOEXEC);
#ifdef SO_NOSIGPIPE
    int one = 1;
    (void)setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
    fl = fcntl(fd, F_GETFL, 0);
    if (fl < 0 || fcntl(fd, F_SETFL, fl | O_NONBLOCK) < 0) {
        close(fd);
        return -1;
    }
    return fd;
#endif
}

/* Completion probe: 1 = connected, 0 = in flight, -1 = failed with the
 * platform error code in *code.
 *
 * POSIX: SO_ERROR is asked first; macOS 26 can answer a re-connect on a
 * refused socket with "connected", so a positive answer also needs a
 * peer. Winsock: a failed connect is reported in the EXCEPTION set of
 * select(). (The fd_set here holds one socket, which is safe on Windows,
 * where fd_set is an array and not a bitmap.) */
static int probe(const DittyDial *d, int *code)
{
    *code = 0;
#ifdef _WIN32
    SOCKET s = (SOCKET)d->sock;
    fd_set w, e;
    struct timeval tv = { 0, 0 };
    FD_ZERO(&w);
    FD_ZERO(&e);
    FD_SET(s, &w);
    FD_SET(s, &e);
    if (select(0, NULL, &w, &e, &tv) == SOCKET_ERROR) {
        *code = WSAGetLastError();
        return -1;
    }
    if (!FD_ISSET(s, &e) && !FD_ISSET(s, &w))
        return 0;
    int soerr = 0;
    int sl = sizeof(soerr);
    getsockopt(s, SOL_SOCKET, SO_ERROR, (char *)&soerr, &sl);
    if (FD_ISSET(s, &e) || soerr != 0) {
        *code = soerr ? soerr : WSAECONNREFUSED;
        return -1;
    }
    return 1;
#else
    int fd = (int)d->sock;
    int soerr = 0;
    socklen_t sl = sizeof(soerr);
    getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &sl);
    if (soerr != 0) {
        *code = soerr;
        return -1;
    }
    int rc = connect(fd, sa(&d->addr[d->idx]), d->addr[d->idx].len);
    if (rc == 0 || errno == EISCONN) {
        struct sockaddr_storage peer;
        socklen_t plen = sizeof(peer);
        if (getpeername(fd, (struct sockaddr *)&peer, &plen) == 0)
            return 1;
        int after = 0;
        socklen_t al = sizeof(after);
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &after, &al);
        *code = after ? after : ECONNREFUSED;
        return -1;
    }
    if (errno == EALREADY || errno == EINPROGRESS)
        return 0;
    *code = errno;
    return -1;
#endif
}

/* Open a socket for attempt d->idx and start connecting. -1 with *code if
 * no socket could be made. */
static int arm(DittyDial *d, int *code)
{
    const DittyAddr *a = &d->addr[d->idx];
    d->attempt_t0 = ditty_monotonic_seconds();
    d->sock = open_socket(sa(a)->sa_family);
    if (d->sock < 0) {
#ifdef _WIN32
        *code = WSAGetLastError();
#else
        *code = errno;
#endif
        return -1;
    }
    /* The probe classifies both "in progress" and an instant verdict. */
#ifdef _WIN32
    connect((SOCKET)d->sock, sa(a), (int)a->len);
#else
    (void)!connect((int)d->sock, sa(a), a->len);
#endif
    return 0;
}

static void abandon(DittyDial *d, const char *why)
{
    char host[64] = "?";
    const DittyAddr *a = &d->addr[d->idx];
    if (ditty_addr_format(a, host, sizeof(host)) != 0)
        snprintf(host, sizeof(host), "?");
    snprintf(d->reason[d->idx], sizeof(d->reason[d->idx]), "%.45s: %.45s",
             host, why);
    ditty_net_close(d->sock);
    d->sock = -1;
    d->idx++;
}

static void summarise(DittyDial *d)
{
    size_t used = (size_t)snprintf(d->error, sizeof(d->error),
                                   "all %d connect attempt%s failed", d->n,
                                   d->n == 1 ? "" : "s");
    for (int i = 0; i < d->n && used < sizeof(d->error); i++) {
        int w = snprintf(d->error + used, sizeof(d->error) - used, "%s%s",
                         i ? "; " : ": ", d->reason[i]);
        if (w < 0)
            break;
        used += (size_t)w;
    }
}

void ditty_dial_start(DittyDial *d, const DittyAddr *addrs, int n,
                      int attempt_ms)
{
    memset(d, 0, sizeof(*d));
    d->sock = -1;
    d->attempt_ms = attempt_ms > 0 ? attempt_ms : DITTY_NET_CONNECT_ATTEMPT_MS;
    if (n > DITTY_NET_MAX_ADDRS)
        n = DITTY_NET_MAX_ADDRS;
    if (n > 0) {
        memcpy(d->addr, addrs, (size_t)n * sizeof(*addrs));
        d->n = n;
    }
    if (net_init() != 0)
        d->n = 0;
}

int ditty_dial_step(DittyDial *d)
{
    if (d->n == 0) {
        snprintf(d->error, sizeof(d->error), "no addresses to connect to");
        return -1;
    }
    while (d->idx < d->n) {
        int code = 0;
        char why[96];
        if (d->sock < 0 && arm(d, &code) != 0) {
            error_text(code, why, sizeof(why));
            abandon(d, why);
            continue;
        }
        int r = probe(d, &code);
        if (r == 1)
            return 1;
        if (r < 0) {
            error_text(code, why, sizeof(why));
            abandon(d, why);
            continue;
        }
        if ((ditty_monotonic_seconds() - d->attempt_t0) * 1000.0 >=
            (double)d->attempt_ms) {
            snprintf(why, sizeof(why), "timed out after %d ms", d->attempt_ms);
            abandon(d, why);
            continue;
        }
        return 0;
    }
    summarise(d);
    return -1;
}

int ditty_dial_wait_ms(const DittyDial *d)
{
    if (d->n == 0 || d->idx >= d->n || d->sock < 0)
        return 0;
    return ditty_until_ms(d->attempt_t0 + (double)d->attempt_ms / 1000.0);
}

intptr_t ditty_dial_take(DittyDial *d)
{
    intptr_t s = d->n ? d->sock : -1;
    d->sock = -1;
    d->n = 0;
    return s;
}

void ditty_dial_close(DittyDial *d)
{
    if (d->n)
        ditty_net_close(d->sock);
    d->sock = -1;
    d->n = 0;
}

int ditty_net_wait(intptr_t sock, unsigned interest, int timeout_ms)
{
#ifdef _WIN32
    if (sock < 0 || !interest) {
        Sleep(timeout_ms < 0 ? INFINITE : (DWORD)timeout_ms);
        return 0;
    }
    fd_set r, w, e; /* one socket each: safe on Windows */
    FD_ZERO(&r);
    FD_ZERO(&w);
    FD_ZERO(&e);
    if (interest & DITTY_IO_READ)
        FD_SET((SOCKET)sock, &r);
    if (interest & DITTY_IO_WRITE) {
        FD_SET((SOCKET)sock, &w);
        FD_SET((SOCKET)sock, &e); /* failed connect */
    }
    struct timeval tv = { timeout_ms / 1000, (timeout_ms % 1000) * 1000 };
    int rc = select(0, &r, &w, &e, timeout_ms < 0 ? NULL : &tv);
    if (rc < 0)
        return WSAGetLastError() == WSAEINTR ? 0 : -1;
    return rc > 0;
#else
    /* poll, never select: a host process may hold fds past FD_SETSIZE. */
    struct pollfd p = { -1, 0, 0 };
    if (sock >= 0 && interest) {
        p.fd = (int)sock;
        if (interest & DITTY_IO_READ)
            p.events |= POLLIN;
        if (interest & DITTY_IO_WRITE)
            p.events |= POLLOUT;
    }
    int rc = poll(&p, 1, timeout_ms);
    if (rc < 0)
        return errno == EINTR ? 0 : -1;
    return rc > 0;
#endif
}
