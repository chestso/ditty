/* handle_wait.c - wait for one or more pollable generic handles
 *
 * Sockets come from each handle's LispHandlePoll source() callback. The
 * wait uses poll() on POSIX and select() on Windows; no DNS, TLS or HTTP
 * code is referenced here. On Windows the winsock dependency is why
 * builtins_terminal.c calls lisp_wait_handles through L->wait_handles
 * rather than linking this object into core-only programs; the validation
 * helpers live in handle_poll.c, which has no platform socket code.
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#ifdef _WIN32
#ifndef FD_SETSIZE
#define FD_SETSIZE 1024
#endif
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <windows.h>
#else
#include <errno.h>
#include <poll.h>
#endif

#include <stdio.h>
#include <string.h>

#include "handle_wait.h"
#include "ditty_clock.h"
#include "ditty/net.h"

/* Milliseconds until a handle's own deadline, or -1 when it has none. */
static int handle_deadline_ms(LispWaitHandle *w)
{
    if (!w->poll->wait_ms)
        return -1;
    int ms = w->poll->wait_ms(w->ptr);
    return ms > 0 ? ms : -1;
}

#ifdef _WIN32
static int wait_any_sockets(LispWaitHandle *ws, int n, int *ready,
                            int timeout_ms)
{
    for (int i = 0; i < n; i++)
        ready[i] = 0;
    if (n == 0) {
        if (timeout_ms < 0)
            Sleep(INFINITE);
        else if (timeout_ms > 0)
            Sleep((DWORD)timeout_ms);
        return 0;
    }
    intptr_t *socks = GC_malloc_atomic(sizeof(intptr_t) * (size_t)n);
    fd_set r, w, e;
    FD_ZERO(&r);
    FD_ZERO(&w);
    FD_ZERO(&e);
    int active = 0;
    for (int i = 0; i < n; i++) {
        socks[i] = -1;
        if (!ws[i].poll->source)
            continue;
        unsigned interest = 0;
        intptr_t sock = ws[i].poll->source(ws[i].ptr, &interest);
        if (sock < 0 || !interest)
            continue;
        if (active >= FD_SETSIZE)
            return -1;
        socks[i] = sock;
        active++;
        SOCKET s = (SOCKET)sock;
        if (interest & DITTY_IO_READ)
            FD_SET(s, &r);
        if (interest & DITTY_IO_WRITE)
            FD_SET(s, &w);
        FD_SET(s, &e);
    }
    if (active == 0) {
        if (timeout_ms < 0)
            Sleep(INFINITE);
        else if (timeout_ms > 0)
            Sleep((DWORD)timeout_ms);
        return 0;
    }
    struct timeval tv;
    struct timeval *tvp = NULL;
    if (timeout_ms >= 0) {
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;
        tvp = &tv;
    }
    int rc = select(0, &r, &w, &e, tvp);
    if (rc == SOCKET_ERROR)
        return WSAGetLastError() == WSAEINTR ? 0 : -1;
    if (rc == 0)
        return 0;
    int any = 0;
    for (int i = 0; i < n; i++) {
        if (socks[i] < 0)
            continue;
        SOCKET s = (SOCKET)socks[i];
        if (FD_ISSET(s, &r) || FD_ISSET(s, &w) || FD_ISSET(s, &e)) {
            ready[i] = 1;
            any = 1;
        }
    }
    return any;
}
#else
static int wait_any_sockets(LispWaitHandle *ws, int n, int *ready,
                            int timeout_ms)
{
    for (int i = 0; i < n; i++)
        ready[i] = 0;
    if (n == 0) {
        int rc = poll(NULL, 0, timeout_ms);
        if (rc < 0 && errno != EINTR)
            return -1;
        return 0;
    }
    struct pollfd *fds = GC_malloc_atomic(sizeof(struct pollfd) * (size_t)n);
    for (int i = 0; i < n; i++) {
        fds[i].fd = -1;
        fds[i].events = 0;
        fds[i].revents = 0;
        if (!ws[i].poll->source)
            continue;
        unsigned interest = 0;
        intptr_t sock = ws[i].poll->source(ws[i].ptr, &interest);
        if (sock < 0 || !interest)
            continue;
        fds[i].fd = (int)sock;
        if (interest & DITTY_IO_READ)
            fds[i].events |= POLLIN;
        if (interest & DITTY_IO_WRITE)
            fds[i].events |= POLLOUT;
    }
    int rc = poll(fds, (nfds_t)n, timeout_ms);
    if (rc < 0)
        return errno == EINTR ? 0 : -1;
    if (rc == 0)
        return 0;
    int any = 0;
    for (int i = 0; i < n; i++) {
        if (fds[i].fd >= 0 && fds[i].revents != 0) {
            ready[i] = 1;
            any = 1;
        }
    }
    return any;
}
#endif

LispObject *lisp_wait_handles(Lisp *L, LispObject *handles,
                              long long timeout_ms, const char *who)
{
    const char *w = (who && who[0]) ? who : "wait";
    LispWaitHandle *ws = NULL;
    int n = lisp_wait_prepare(L, handles, w, &ws);
    int *ready = n > 0 ? GC_malloc_atomic(sizeof(int) * (size_t)n) : NULL;
    double deadline = 0.0;
    if (timeout_ms >= 0)
        deadline = ditty_monotonic_seconds() + (double)timeout_ms / 1000.0;
    int waited = 0;
    for (;;) {
        if (L->interrupted) {
            L->interrupted = 0;
            lisp_raise_error(L, "Interrupted");
        }
        int any_ready = 0;
        int bound_ms = -1;
        for (int i = 0; i < n; i++) {
            ready[i] = 0;
            if (lisp_wait_handle_ready(&ws[i])) {
                ready[i] = 1;
                any_ready = 1;
                continue;
            }
            int d = handle_deadline_ms(&ws[i]);
            if (d > 0 && (bound_ms < 0 || d < bound_ms))
                bound_ms = d;
        }
        if (any_ready)
            return lisp_wait_ready_list(ws, ready, n);
        int ms = -1;
        if (timeout_ms >= 0) {
            ms = ditty_until_ms(deadline);
            if (ms <= 0 && waited)
                return NIL;
            if (ms < 0)
                ms = 0;
        }
        if (bound_ms >= 0 && (ms < 0 || bound_ms < ms))
            ms = bound_ms;
        /* Short slices keep interrupt checks responsive even on Windows,
         * where the console handler runs on another thread. */
        if (ms < 0 || ms > 100)
            ms = 100;
        int r = wait_any_sockets(ws, n, ready, ms);
        waited = 1;
        if (r < 0) {
            char msg[160];
            snprintf(msg, sizeof(msg), "%s: wait failed", w);
            lisp_raise_error(L, msg);
        }
        if (r > 0)
            return lisp_wait_ready_list(ws, ready, n);
    }
}
