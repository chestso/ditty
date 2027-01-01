# Async

The `async` library (`lisp/async.lisp`, loaded with `(require 'async)`). It
provides promises as ordinary Lisp data plus the small callback and timer
machinery around them: deferreds, `then`/`catch` chains, `all`/`any`
combinators, deadline promises and a `select` wait. Nothing suspends the
evaluator yet, so it is useful immediately for callback-style code (for
example inside `terminal:event-loop`) and is the substrate a later fiber
scheduler builds on.

## `async` library

The `async.lisp` library lives in its own `async` package, exports a public
API, and registers itself via `provide` so it can be loaded with `require`:

```lisp
(require 'async)
(use-package 'async)

(define p (make-promise))
(then p (lambda (v) (princ (format nil "got ~A~%" v))))
(resolve p 42)                         ; prints "got 42"
```

No host module is required to load the library or use promises. `select`
consults the `os` module's sleep only when it actually has to block and no
`:wait-fn` was supplied.

### Design rules

- **Promises are data, not a C type.** A promise is a vector tagged with a
  private gensym holding its state (`:pending`, `:fulfilled`, `:rejected`),
  its outcome, its waiter list and an optional deadline. Compare promises
  with `eq?`: they are identity objects, not values to compare structurally.
- **Settlement never runs user code.** `resolve` and `reject` mark the
  promise and move its waiters onto a FIFO job queue; a single trampoline
  drains the queue. Every public entry that settles or registers callbacks
  drains once at its outer entry, so callbacks have run before the call
  returns — without recursive nesting. A callback that settles another
  promise only enqueues; the outer drain picks it up in order. A long
  `then` chain therefore settles iteratively rather than growing the stack.
- **Rejections hold error objects.** `reject` stores an error object
  verbatim (and wraps a non-error reason once in a `simple-error`), so a
  later handler or `await` sees the exact error: type, message, data and
  captured stack preserved. Re-signaling with `(signal err)` works directly.
- **Interrupts pass through.** A callback that signals `interrupt-error`
  re-signals it instead of turning it into a rejected promise; `exit`
  unwinds normally. If an interrupt aborts a drain, the remaining jobs stay
  queued and run on the next drain (or next `resolve`/`then`/`select`).
- **No loop ownership.** `select` only advances promises and timers while it
  waits; it does not read stdin or poll handles. An event loop keeps owning
  the loop: resolve promises from its handlers (callbacks run inline), call
  `tick` when timers may be due, or poll with `(select ps 0)`.

### Public symbols exported from the `async` package

- `make-promise`, `promise?`, `pending?`, `settled?`
- `resolve`, `reject`
- `then`, `catch`
- `all`, `any`
- `delay`, `tick`
- `select`
- `drain`

Internal helpers (the private `async::` package syntax) hold the promise
layout, job queue and timer list; they are not part of the public API.

### Promise lifecycle

```lisp
(define p (make-promise))      ; :pending
(pending? p)                   ; => #t
(then p (lambda (v) (+ v 1)))  ; derived promise, still pending
(resolve p 41)                 ; p is now :fulfilled
```

A promise settles at most once. `resolve` and `reject` on a settled promise
are no-ops returning the promise, so the first settlement always wins. This
is what lets multiple callback sources (a reply and a timeout) race safely.

### `make-promise`

Return a new pending promise.

### `promise?`

Return `#t` when the argument is a promise object, `#f` otherwise. Never
raises. Promises are identity objects: `(eq? p q)` compares them.

### `pending?`

Return `#t` while the promise is pending. Signals `type-error` for a
non-promise.

### `settled?`

Return `#t` when the promise is fulfilled or rejected. Signals `type-error`
for a non-promise. Does not advance timers: a `delay` promise settles only
when `tick` or `select` observes its deadline.

### `resolve`

```
(resolve P VALUE) -> P
```

Fulfil promise `P` with `VALUE` and return `P`. `VALUE` is stored verbatim,
even when it is itself a promise (`resolve` never adopts). Signals
`type-error` for a non-promise. A no-op if `P` is already settled.

### `reject`

```
(reject P REASON) -> P
```

Reject promise `P` and return `P`. `REASON` is stored verbatim when it is an
error object; any other value is wrapped once in a `simple-error` whose
message is `(format nil "~A" reason)`. Signals `type-error` for a
non-promise. A no-op if `P` is already settled.

### `then`

```
(then P ON-FULFILLED [ON-REJECTED]) -> derived-promise
```

Attach callbacks to `P` and return a fresh derived promise. `ON-FULFILLED`
receives the value; `ON-REJECTED` receives the error object. Each handler
may be `nil` (or omitted), in which case that outcome passes through
verbatim.

- A handler that returns normally fulfils the derived promise with its
  return value. If that value is a promise, the derived promise adopts it
  (fulfils or rejects with its eventual outcome). Returning the derived
  promise itself rejects it with `program-error`.
- A handler that raises rejects the derived promise with that exact error
  object. `interrupt-error` is re-signaled instead.
- If `P` is already settled, the derived promise settles before `then`
  returns (outside a drain); inside a callback, the job runs later in the
  same drain.

### `catch`

```
(catch P ON-REJECTED) -> derived-promise
```

Shorthand for `(then P nil ON-REJECTED)`: `ON-REJECTED` handles a rejection
and fulfilments pass through unchanged.

### `all`

```
(all PROMISES) -> promise
```

Return a promise fulfilled with the list of input values in input order when
every promise in `PROMISES` fulfils. The first rejection rejects the derived
promise with that exact error object. `(all '())` fulfils immediately with
`nil`. Signals `type-error` for a non-list or a non-promise element.

### `any`

```
(any PROMISES) -> promise
```

Return a promise fulfilled with the first input to fulfil. When every input
rejects, the derived promise is rejected with the first rejection in list
order. `(any '())` rejects with a `simple-error` object. Signals
`type-error` for a non-list or a non-promise element.

### `delay`

```
(delay MS) -> promise
```

Return a promise fulfilled with `nil` after `MS` milliseconds. `MS` must be
a non-negative integer (`type-error` otherwise). `(delay 0)` returns an
already fulfilled promise. A positive delay records an absolute deadline and
fulfils when `tick` or `select` observes that the deadline has passed; a
pending delay is held in the library's timer list until then, and settling
it early (for example with `reject`) removes it.

### `tick`

```
(tick) -> integer
```

Resolve every delay promise whose deadline has passed, drop already-settled
promises from the timer list, drain any callbacks the settlements queued,
and return how many delays were resolved. Call it from a loop's tick handler
when driving `delay` promises without `select`.

### `select`

```
(select PROMISES [TIMEOUT-MS [OPTS]]) -> result | 'timeout
```

Wait until one of the promises settles or `TIMEOUT-MS` expires, returning
the first settled promise in input list order as an alist:

```lisp
((promise . P) (status . :fulfilled) (value . V))
((promise . P) (status . :rejected)  (error . E))
```

or the symbol `'timeout` when the timeout expires with nothing settled.

- `PROMISES` is a list of promise objects; an empty list is allowed only
  with a timeout (`program-error` otherwise).
- `TIMEOUT-MS` is `nil` (wait forever) or a non-negative integer. `0` polls
  without waiting.
- `OPTS` is an alist; `:wait-fn` overrides the blocking primitive. Wait
  functions have the same shape as `terminal:event-loop`'s `:wait-fn`:
  they are called with a millisecond budget (integer) or `nil` to wait
  forever, and their return value is ignored — `select` rechecks promises
  and timers after each call. With no `:wait-fn`, `select` sleeps in slices
  of at most 100 ms using `os:sleep` (sleeping in Lisp between slices keeps
  Ctrl-C responsive) and signals `program-error` when it would wait forever
  or the `os` module is not granted.

`select` ticks timers on every pass, so it also advances delays that are not
in its own promise list. Promises already settled when `select` is called
return immediately, even with a `0` timeout; a settlement made during the
final wait wins over an expired timeout.

### `drain`

```
(drain) -> nil
```

Run queued promise callbacks to exhaustion. Every public entry that settles
or registers callbacks drains automatically, so `drain` is rarely needed in
user code; it is useful after an interrupted drain left jobs queued (or for
a host loop that wants an explicit turn). Calling it from inside a callback
is a no-op.

### Error and edge semantics

| Situation                                        | Result                                                      |
| ------------------------------------------------ | ----------------------------------------------------------- |
| wrong argument type / non-promise / non-callable | `type-error` raised at the call                             |
| `reject` with an error object                    | stored verbatim (identity preserved)                        |
| `reject` with a non-error                        | wrapped in a `simple-error` object                          |
| `resolve`/`reject` after settlement              | no-op, returns the promise                                  |
| `then` handler raises an ordinary error          | derived promise rejected with that exact object             |
| callback signals `interrupt-error`               | re-signaled; derived promise left pending; drain flag reset |
| `then` handler returns the derived promise       | rejected with `program-error`                               |
| `then` handler returns another promise           | adopted                                                     |
| `then` handler absent                            | that outcome mirrors verbatim (no adoption)                 |
| `all '()`                                        | fulfilled with `nil`                                        |
| `any '()`                                        | rejected with a `simple-error` object                       |
| `delay 0`                                        | already fulfilled with `nil`                                |
| `delay` deadline passed before `tick`/`select`   | still `:pending`; `settled?` does not tick                  |
| no waiters on a rejected promise                 | silent (no unhandled-rejection reporting)                   |

### Event-loop interop

Resolve promises from loop events; `then` callbacks run inline before
`resolve` returns. Drive delays with `:tick-ms` plus `tick`, or poll with
`(select ps 0)`:

```lisp
(require 'async) (use-package 'async)
(require 'terminal) (use-package 'terminal)

(define inbox (make-promise))
(define got nil)
(then inbox (lambda (ev) (set! got ev)))

(event-loop
  (lambda (ev)
    (cond
      ((key-event? ev) (resolve inbox ev) 'stop)
      ((equal? (cdr (assoc 'type ev)) 'tick) (tick) nil)
      (#t nil)))
  (list (cons :tick-ms 50) (cons :probe nil) (cons :tty-p nil)))
```
