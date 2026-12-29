/* handle_poll.c - validation and readiness helpers for pollable handles
 *
 * Split from handle_wait.c so terminal-wait can validate handle lists on
 * Windows without referencing the select() wait code (and its winsock
 * dependency) in core-only links.
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include <stdio.h>
#include <string.h>

#include "handle_wait.h"

int lisp_wait_prepare(Lisp *L, LispObject *handles, const char *who,
                      LispWaitHandle **out)
{
    const char *w = (who && who[0]) ? who : "wait";
    *out = NULL;
    int n = 0;
    for (LispObject *p = handles; p != NIL; p = lisp_cdr(p)) {
        if (LISP_TYPE(p) != LISP_CONS) {
            char msg[160];
            snprintf(msg, sizeof(msg), "%s: handles must be a proper list", w);
            lisp_raise_typed(L, sym_type_error, msg);
        }
        LispObject *h = lisp_car(p);
        if (LISP_TYPE(h) != LISP_HANDLE) {
            char msg[160];
            snprintf(msg, sizeof(msg), "%s: handles must be waitable handles", w);
            lisp_raise_typed(L, sym_type_error, msg);
        }
        const LispHandlePoll *poll = LISP_HANDLE_POLL(h);
        if (!poll) {
            char msg[192];
            snprintf(msg, sizeof(msg), "%s: handle type \"%s\" is not waitable", w,
                     LISP_HANDLE_TYPE(h) ? LISP_HANDLE_TYPE(h) : "handle");
            lisp_raise_typed(L, sym_type_error, msg);
        }
        if (LISP_HANDLE_PTR(h) == NULL) {
            char msg[160];
            snprintf(msg, sizeof(msg), "%s: handle is closed", w);
            lisp_raise_typed_data(L, sym_network_error, msg,
                                  lisp_make_keyword(L, ":closed"));
        }
        n++;
    }
    if (n == 0)
        return 0;
    LispWaitHandle *arr = GC_malloc(sizeof(LispWaitHandle) * (size_t)n);
    int i = 0;
    for (LispObject *p = handles; p != NIL; p = lisp_cdr(p)) {
        LispObject *h = lisp_car(p);
        arr[i].handle = h;
        arr[i].ptr = LISP_HANDLE_PTR(h);
        arr[i].poll = LISP_HANDLE_POLL(h);
        i++;
    }
    *out = arr;
    return n;
}

int lisp_wait_handle_ready(LispWaitHandle *w)
{
    if (!w || !w->poll || !w->ptr)
        return 0;
    if (w->poll->ready && w->poll->ready(w->ptr))
        return 1;
    if (w->poll->wait_ms && w->poll->wait_ms(w->ptr) == 0)
        return 1;
    return 0;
}

LispObject *lisp_wait_ready_list(LispWaitHandle *ws, int *ready, int n)
{
    LispObject *list = NIL;
    LispObject *tail = NULL;
    for (int i = 0; i < n; i++) {
        if (!ready[i])
            continue;
        LispObject *node = lisp_make_cons(ws[i].handle, NIL);
        if (list == NIL) {
            list = node;
            tail = node;
        } else {
            LISP_CDR(tail) = node;
            tail = node;
        }
    }
    return list;
}
