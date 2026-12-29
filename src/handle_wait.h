/* handle_wait.h - internal helpers for waiting on pollable generic handles
 *
 * A handle becomes waitable by passing a LispHandlePoll table to
 * lisp_make_handle_poll(). net:wait, terminal-wait and the terminal event
 * loop share these helpers to validate handle lists, test readiness and
 * wait on sockets with poll()/select(). Validation and readiness live in
 * handle_poll.c (no platform socket code); the selector wait lives in
 * handle_wait.c (select()/poll()).
 */

#ifndef DITTY_HANDLE_WAIT_H
#define DITTY_HANDLE_WAIT_H

#include "../include/lisp.h"

/* One validated waitable handle. */
typedef struct LispWaitHandle
{
    LispObject *handle;
    void *ptr;
    const LispHandlePoll *poll;
} LispWaitHandle;

/* Validate HANDLES (a proper list of open waitable handles) and fill a
 * GC-allocated array in *OUT. Returns the count (0 for NIL, with *OUT NULL).
 * Signals type-error for a non-list, a non-handle or a handle without poll
 * support, and network-error (:closed) for a closed handle. WHO prefixes
 * messages. */
int lisp_wait_prepare(Lisp *L, LispObject *handles, const char *who,
                      LispWaitHandle **out);

/* 1 when the handle can be used without waiting: its ready() callback says
 * so, or its wait_ms() deadline is due now. */
int lisp_wait_handle_ready(LispWaitHandle *w);

/* Build a Lisp list of the handles whose READY[i] flag is set, in input
 * order. Returns NIL when none are set. */
LispObject *lisp_wait_ready_list(LispWaitHandle *ws, int *ready, int n);

/* Wait until at least one of HANDLES is ready or TIMEOUT_MS expires
 * (negative = no timeout). Returns a new list of the ready handles in input
 * order, or NIL on timeout. Checks L->interrupted in short slices and
 * signals "Interrupted" (clearing the flag) like the other blocking net
 * calls. WHO names the caller in error messages. */
LispObject *lisp_wait_handles(Lisp *L, LispObject *handles,
                              long long timeout_ms, const char *who);

#endif /* DITTY_HANDLE_WAIT_H */
