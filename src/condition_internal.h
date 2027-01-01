/* condition_internal.h
 *
 * The C-boundary unwinding machinery behind the lisp_try_* API and
 * LISP_UNWIND_PROTECT resource guards. Lisp-level `condition-case` and
 * `unwind-protect` are heap continuation frames in src/eval.c (walked by
 * machine_unwind); an EvalFrame is now only a C boundary: a lisp_try_*
 * call, a LISP_UNWIND_PROTECT guard, or the root frame of the current
 * evaluator drive (machine_drive in src/eval.c).
 *
 * A signal is a non-local control transfer: lisp_raise() longjmps to the
 * innermost EvalFrame, and the code that follows that frame's setjmp decides
 * what happens next (for a drive root: restore the abandoned step's
 * call-stack depth and macro-expansion context, then walk the heap chain).
 *
 * A frame carries nothing but:
 *   - the jump target,
 *   - its parent (so pop/unwind is LIFO),
 *   - the call-stack snapshot to restore on a non-local exit,
 *   - the error slot written by lisp_raise just before the jump.
 *
 * There is no kind tag and no global "pending error": what a frame does is
 * the code after its setjmp, and the error lives on that frame (on the C
 * stack, where Boehm scans it).
 */

#ifndef CONDITION_INTERNAL_H
#define CONDITION_INTERNAL_H

#include "../include/lisp.h"
#include <assert.h>
#include <setjmp.h>

struct EvalFrame
{
    jmp_buf buf;
    struct EvalFrame *parent;
    CallStackFrame *call_stack;             /* L->call_stack when pushed; restored on catch */
    struct MacroExpansion *macro_expansion; /* L->macro_expansion when pushed */
    LispObject *error;                      /* written by lisp_raise just before the jump */
};

/* Pop the call frames an abandoned evaluation left behind and detach the
 * frame. Catch path only — call it before running handlers or cleanups. */
void frame_unwind(Lisp *L, EvalFrame *f);

/* The one condition-case handler matcher (condition.c). Returns the matched
 * handler form `(TYPE BODY...)`, or NIL when nothing matches. */
LispObject *condition_find_handler(Lisp *L, LispObject *handlers, LispObject *error);

/* True when ERROR is an error object whose (canonicalized) type matches
 * TYPE_SYMBOL. Used by the fiber prompt to pass interrupt-error through. */
int condition_error_type_is(Lisp *L, LispObject *error, LispObject *type_symbol);

/* Build the error-type ancestor table from the ERROR_TYPES X-macro. Called
 * once by lisp_new() after the type symbols are interned. */
void condition_init_types(void);

static inline void frame_push(Lisp *L, EvalFrame *f)
{
    f->parent = L->eval_frame;
    f->call_stack = L->call_stack;
    f->macro_expansion = L->macro_expansion;
    f->error = NULL;
    L->eval_frame = f;
}

/* Normal exit. The assertions make a leaked frame or an unbalanced call
 * stack abort immediately (the default build is ASan+UBSan). */
static inline void frame_pop(Lisp *L, EvalFrame *f)
{
    assert(L->eval_frame == f);
    assert(L->call_stack == f->call_stack);
    L->eval_frame = f->parent;
}

/* _setjmp/_longjmp skip the signal-mask dance that plain setjmp/longjmp do
 * on POSIX. Windows (UCRT64/MinGW) has no underscore variants. */
#ifdef _WIN32
#define EVAL_SETJMP(b)     setjmp(b)
#define EVAL_LONGJMP(b, v) longjmp(b, v)
#else
#define EVAL_SETJMP(b)     _setjmp(b)
#define EVAL_LONGJMP(b, v) _longjmp(b, v)
#endif

/* Evaluate BODY into RESULT, then run CLEANUP — on the normal path and on
 * the non-local path (after which the original error is re-raised).
 *
 * CLEANUP must not raise: it is what keeps the C world consistent, and a
 * raise from inside it would replace the pending error.
 *
 * Must be expanded in the function that owns the frame (setjmp cannot
 * return into a helper). If -Wclobbered fires on RESULT, declare it
 * volatile in the caller.
 *
 * Rule for builtins: anything that holds a FILE *, a malloc'd buffer, a
 * PCRE2 handle or dynamic state across a call that can reach Lisp
 * (lisp_eval, lisp_apply, lisp_call_*, lisp_load_file) must use this, or an
 * eager raise will leak it. */
#define LISP_UNWIND_PROTECT(L, RESULT, BODY, CLEANUP) \
    do {                                              \
        EvalFrame _uf;                                \
        frame_push((L), &_uf);                        \
        if (EVAL_SETJMP(_uf.buf) == 0) {              \
            (RESULT) = (BODY);                        \
            frame_pop((L), &_uf);                     \
            CLEANUP;                                  \
        } else {                                      \
            frame_unwind((L), &_uf);                  \
            CLEANUP;                                  \
            lisp_raise((L), _uf.error);               \
        }                                             \
    } while (0)

#endif /* CONDITION_INTERNAL_H */
