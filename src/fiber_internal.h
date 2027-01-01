/* fiber_internal.h
 *
 * Runtime operations behind the internal %fiber-* builtins. The machine and
 * frame structs stay private to src/eval.c; builtins_async.c validates Lisp
 * arguments and calls these functions, which work only with the public
 * LISP_FIBER object and Lisp values.
 */

#ifndef FIBER_INTERNAL_H
#define FIBER_INTERNAL_H

#include "../include/lisp.h"

/* Create a LISP_FIBER wrapper in FIBER_NEW with the given thunk and result
 * promise. The caller has validated the argument types. */
LispObject *lisp_fiber_make(Lisp *L, LispObject *thunk, LispObject *result);

/* State keyword (:new, :running, :suspended, :fulfilled, :rejected, :aborted)
 * for a LISP_FIBER. */
LispObject *lisp_fiber_state_keyword(Lisp *L, LispObject *fiber);

/* Drive a FIBER_NEW fiber until it suspends or finishes; returns the new
 * state keyword. Raises program-error if the fiber is not new. */
LispObject *lisp_fiber_start(Lisp *L, LispObject *fiber);

/* Resume a suspended fiber if TOKEN matches its current wait token. Returns
 * the new state keyword, or nil when the resume is stale (wrong state or
 * token). */
LispObject *lisp_fiber_resume_value(Lisp *L, LispObject *fiber, LispObject *token, LispObject *value);
LispObject *lisp_fiber_resume_error(Lisp *L, LispObject *fiber, LispObject *token, LispObject *error);

/* Suspend the current fiber at an await point. Stores TOKEN as the current
 * wait token and sets the machine's suspend request; the call returns the
 * resumed value after a value resume, or raises at this point after an error
 * resume. Raises program-error outside a fiber island or when the fiber has
 * sticky cancellation pending (raising the stored cancel error). */
LispObject *lisp_fiber_suspend(Lisp *L, LispObject *token);

/* The current active fiber object, or raises program-error with the
 * no-fiber / C-island message. */
LispObject *lisp_fiber_current(Lisp *L);

/* Synchronous sticky cancellation. ERROR must be an error object. Returns
 * the resulting state keyword. */
LispObject *lisp_fiber_cancel(Lisp *L, LispObject *fiber, LispObject *error);

/* Terminal outcome accessors (NIL when not applicable) and stored result
 * promise. */
LispObject *lisp_fiber_value(LispObject *fiber);
LispObject *lisp_fiber_error(LispObject *fiber);
LispObject *lisp_fiber_result(LispObject *fiber);

/* 1 when any active machine in L->machine's parent chain has a fiber. */
int lisp_fiber_active(Lisp *L);

#endif /* FIBER_INTERNAL_H */
