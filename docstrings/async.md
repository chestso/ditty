# Async

The `async` library (`lisp/async.lisp`, loaded with `(require 'async)`). It
provides promises as ordinary Lisp data, the callback and timer machinery
around them (`then`/`catch` chains, `all`/`any` combinators, deadline
promises and a `select` wait), and fibers that can `await` a pending promise
or a waitable handle without blocking other fibers. The scheduler `run`
drains the shared job queue, ticks timers and waits for pending handle and
terminal waits; a callback-style event loop remains the other way to drive
promises (for example inside `terminal:event-loop`).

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
- **`select` is promise/timer-only; `run` owns the scheduler loop.** `select`
  never drives wait records and does not read stdin or poll handles. `run`
  gathers pending waits, computes one budget from timers and wait deadlines,
  blocks once per turn through the interpreter's wait provider (or
  `tty:wait` when terminal waits are pending, or a user `:poll-fn`), and
  settles ready or expired waits without running user code.
- **Waits are Lisp data owned by the awaiting fiber.** A wait record
  `{kind, handle, promise, deadline, owner}` lives in `*ops*`, a top-level
  binding in the `async` package (per interpreter). Settling a wait only
  fulfils its private promise through `settle-promise!`, which enqueues waiter
  jobs for the scheduler's next drain; it never resumes a fiber directly and
  never runs user code. A fiber's pending waits are dropped when it reaches
  `:fulfilled`, `:rejected` or `:aborted`.
- **Readiness, not stepping.** `await HANDLE` returns the handle when it can
  be operated on without waiting (or its next step is due), or when it is
  closed — the same readiness `net:wait` reports. `await` never calls an
  operation and never consumes data; callers such as the `async-io` wrappers
  step the handle afterwards with `:timeout 0`.
- **Closed handles are ready for `await`, not for `net:wait`/`tty:wait`.**
  Direct `net:wait` and `tty:wait` keep raising `network-error :closed` for a
  closed handle. The scheduler filters closed handles and settles their
  waits as ready, so the awaiting wrapper's next operation reports the
  module's exact `network-error :closed` without aborting another task.
- **Fibers suspend at `await`.** A fiber is a first-class object with a
  result promise. `spawn` queues a start job; `await` suspends the current
  fiber when its promise is pending and resumes it with the value (or raises
  the rejection at the await point). `condition-case` handlers and
  `unwind-protect` cleanups may themselves await.
- **C islands are barriers.** A pending `await` inside a C call boundary
  (macro expansion, `load`/`require`, a host builtin that calls Lisp)
  signals `program-error` naming the boundary. `await` on an already-settled
  promise never suspends and works anywhere.
- **Cancellation is a catchable, sticky condition.** `cancel` signals
  `cancel-error` at a parked await point so cleanups run; a later `await` in
  the same fiber raises it again without suspending. A `:new` fiber is
  rejected without running its thunk.
- **The scheduler is a library.** `run` drains the job queue, ticks timers
  and blocks through `:wait-fn` (default `os:sleep` slices) until the root
  fiber settles; it does not own handles or poll I/O yet. A deadlocked root
  signals `program-error`.

### Public symbols exported from the `async` package

- `make-promise`, `promise?`, `pending?`, `settled?`
- `resolve`, `reject`
- `then`, `catch`
- `all`, `any`
- `delay`, `tick`
- `select`
- `drain`
- `await`, `spawn`, `join`, `cancel`
- `fiber?`, `fiber-state`
- `run`, `with-timeout`

Note: `join` is also the name of the core string-joining builtin. After
`(use-package 'async)`, unqualified `join` resolves to the fiber `join`;
use `core:join` (or do not `use-package` `async`) when you need string join.

Internal helpers (the private `async::` package syntax) hold the promise
layout, job queue and timer list; they are not part of the public API. The
core runtime primitives behind fibers are named `%fiber-...` and are internal
to `lisp/async.lisp`.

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

### Fiber lifecycle and `await`

```lisp
(require 'async)
(use-package 'async)

(run (lambda ()                       ; root fiber
       (let ((p (make-promise)))
         (spawn (lambda () (resolve p 41)))
         (+ 1 (await p)))))           ; => 42
```

A fiber runs until its thunk returns (`:fulfilled`, result promise fulfilled
with the value), raises an uncaught ordinary error (`:rejected`, result
promise rejected with the exact error object), or suspends at an `await`
(`:suspended`). `interrupt-error` and `exit` are not converted into fiber
rejections: the fiber becomes `:aborted` with the error stored and the
condition propagates outward; `join` on an aborted fiber re-signals it.

### `await`

```
(await WAITABLE [TIMEOUT-MS]) -> value | handle | 'timeout
```

Wait for a promise or a waitable handle. `WAITABLE` must be a promise
(`promise?`) or a generic handle (`%handle?`); anything else signals
`type-error` `"async:await: expected a promise or waitable handle"`.
`TIMEOUT-MS` is `nil`/omitted (no deadline), `0` (poll once without
suspending), or a positive integer; anything else signals `type-error`
`"async:await: timeout must be nil or a non-negative integer"`.

**Promises.** A fulfilled promise returns its value; a rejected promise
re-signals its exact error object at the await point. Both ignore the
timeout and work anywhere (including C islands). A pending promise:

- with no timeout: suspends the current fiber until it settles; resuming with
  a value returns it, resuming with an error raises it at the await point (so
  `condition-case` and `unwind-protect` around the await work);
- with `TIMEOUT-MS` `0`: returns `'timeout` without suspending;
- with a positive timeout: suspends after racing the promise against
  `(delay TIMEOUT-MS)`. The promise winning returns its value or re-signals
  its exact error and settles the losing timer away without draining; the
  timer winning returns `'timeout` (the promise's race waiter stays until it
  settles, as with `with-timeout`).

**Waitable handles.** `await` returns the handle itself when it is ready to
be operated on without waiting, or when it is closed. Readiness is exactly
what `net:wait` would report: the handle's own readiness callback, a due
step (`wait_ms() == 0`), or a readable/writable poll source. Readiness means
"step me": `await` never calls an operation and never consumes data. The
caller performs the operation after `await` returns (the `async-io` wrappers
do). A closed handle returns immediately anywhere; the next operation raises
the module's exact `network-error :closed`.

A pending handle returns `'timeout` without suspending when `TIMEOUT-MS` is
`0`. With no timeout or a positive one, `await` records a `:handle` wait for
the current fiber and suspends; the scheduler resumes it with the handle when
it becomes ready or closed, or with `'timeout` when its deadline expires
(ready/closed wins at the same instant). Cancellation resumes the await point
with `cancel-error`. A non-waitable handle signals `type-error` from the
shared wait validation, with `"async:await"` as the caller name. Several
fibers may await one handle; each gets its own wait and all settle on
readiness in registration order.

**Errors.** Pending `await` on a promise or handle outside a fiber signals
`program-error` `"async:await: no running fiber"`; inside a C island within a
fiber it signals `program-error` naming the boundary (`"async:await: cannot
suspend across C boundary '<name>'"`). No wait record is left behind when
that error is raised.

### Scheduler waits and the default wait provider

Wait records live in `*ops*` (private to the `async` package, per
interpreter). Kinds are `:handle` (a waitable handle, settled with the handle
when ready or closed), `:input` and `:resize` (terminal waits without a
handle, settled with `#t`). A wait record's deadline is absolute clock time
from `*clock*`; expiry settles the wait with `'timeout` after that turn's
events have been processed, so readiness wins over an expired deadline.

The default wait provider depends on what is pending:

- With terminal waits pending, `run` calls `(tty:wait budget handles)` — one
  composite call watching stdin, resize events and handles, with input and
  resize keeping their usual priority. This requires the `tty` module; the
  scheduler signals `program-error` `"async:run: terminal waits need the tty
  module"` if it ever finds a terminal wait without the grant (the `async-io`
  wrappers check the grant when called).
- Otherwise it calls `(%wait-handles handles budget "async:run")`, which
  delegates to the interpreter's handle wait provider installed by the `net`
  or `http` grant. With no provider it signals `program-error`
  `"async:run: no handle wait provider; grant net or http"`. Loading or using
  `async` requires no grant; a missing grant is reported by the call that
  needs it.

Closed handles are filtered out before the provider is called and their
waits settle as ready. Direct `net:wait`/`tty:wait` callers still get
`network-error :closed` for a closed handle. `tty:wait` is consulted only
when a terminal wait is pending because it also consumes stdin and resize
events.

### `spawn`

```
(spawn THUNK) -> fiber
```

Create a fiber around `THUNK` (a function or builtin, called with no
arguments; macros are rejected with `type-error`), enqueue its start job in
the promise job queue, and return the fiber. `spawn` does not drain: a
`:new` fiber starts on the next `drain`, `run`, or scheduler turn.

### `join`

```
(join FIBER) -> value
```

Wait for `FIBER` and return its result value; if the fiber was rejected,
re-signal its exact error object at the join point. Repeatable: joins share
the fiber's result promise. A fiber in `:aborted` state re-signals its
stored interrupt/exit error. Signals `type-error` for a non-fiber.

### `cancel`

```
(cancel FIBER) -> fiber
```

Request cancellation of `FIBER` and return it. A `:new` fiber becomes
`:rejected` with a `cancel-error` without running its thunk. A `:suspended`
fiber is resumed synchronously with a `cancel-error` at its await point, so
`condition-case` and `unwind-protect` run; cancellation is sticky, so a
later `await` in the same fiber raises the same condition without
suspending. Cancelling the currently running fiber arms its next await. A
terminal or `:aborted` fiber is a no-op. Signals `type-error` for a
non-fiber.

### `fiber?`

```
(fiber? X) -> boolean
```

`#t` for a fiber object, `#f` otherwise; never raises. Compare fibers with
`eq?`.

### `fiber-state`

```
(fiber-state FIBER) -> keyword
```

Return one of `:new`, `:running`, `:suspended`, `:fulfilled`, `:rejected`
or `:aborted`. Signals `type-error` for a non-fiber.

### `run`

```
(run THUNK [OPTS]) -> value
```

Run `THUNK` as the root fiber and return its value, re-signalling its error
if it fails. `OPTS` is an alist:

- `:wait-fn` — `(fn ms-or-nil)` blocking primitive with the same contract as
  `select` (default `os:sleep` in ≤100 ms slices). It is used when no waits
  are pending (the timer-only path is unchanged, including the timer budgets
  it receives and the deadlock message). If explicitly supplied while waits
  are pending and no `:poll-fn` is, `run` calls it with the computed budget
  and then polls the default provider with a zero timeout.
- `:poll-fn` — `(fn handles ms-or-nil)` returning a ready-handle list,
  `'input`, `'resize`, `'timeout` or `nil`. When supplied it replaces the
  default provider whenever waits are pending. `handles` is the unique list
  of open handles in registration order; `ms` is the turn's budget: an
  integer (0 when some deadline is already due) or `nil` for no deadline.
  Validation is `type-error` `"async:run: :poll-fn must be a function"`.

The loop drains the job queue, checks the root, ticks timers, settles closed
handles (draining and re-checking the root if any settled), then blocks once
per turn through the wait provider with a budget equal to the earliest timer
or wait deadline (or without a deadline when neither has one). Events are
processed before expired waits, so a ready or closed handle wins over its
expired deadline; settlement only enqueues waiter jobs and the next turn's
drain resumes the fibers. Nested `run` inside a fiber or callback is
rejected. When the root settles, `run` returns its value (or re-signals its
error); background fibers and their waits stay registered for a later `run`.
A deadlocked root with no queued jobs, timers or waits signals `program-error`
`"async:run: deadlock: no queued jobs or pending timers"`.

Interrupts and `exit` propagate out of `run`; `lisp_check_interrupt` inside
the wait provider raises `interrupt-error` and leaves fibers suspended, jobs
queued and waits registered, so the interpreter is reusable and a later `run`
resumes the work. `exit` unwinds through fiber prompts (`:aborted`) and user/
wrapper `unwind-protect` cleanups (which close handles), drops the aborted
fiber's waits, and reaches the host boundary with the exit code.

`run` does not step handles: a resumed fiber's wrapper performs its operation
with `:timeout 0` or an explicit step call. Raw `net:write` and `http:request`
remain blocking C builtins inside fibers; use `net:write-step` or
`http:request :async #t` + `http:step` for raw cooperative loops, or the
`async-io` wrappers (`net-write`, `http-request`, ...) for scheduler-friendly
HTTP and network I/O.

### `with-timeout`

```
(with-timeout MS BODY...) -> value          ; macro
```

Run `BODY` in a child fiber. If it does not finish within `MS` milliseconds
(`nil` or a non-negative integer), cancel it (running its `unwind-protect`
cleanups) and signal `timeout-error`. A body error or value completes
normally and is returned/re-raised. A numeric timeout requires a running
fiber (for example inside `run`); `nil` runs the body directly with no
timeout. Signals `type-error` for an invalid `MS`.

Around I/O, cancellation resumes the body's `await` with `cancel-error`, so
its `unwind-protect` runs (closing streams/handles as the code does), the
fiber's pending waits are dropped, and the `timeout-error` propagates to the
caller.

### Error and edge semantics

| Situation                                        | Result                                                                        |
| ------------------------------------------------ | ----------------------------------------------------------------------------- |
| wrong argument type / non-promise / non-callable | `type-error` raised at the call                                               |
| `reject` with an error object                    | stored verbatim (identity preserved)                                          |
| `reject` with a non-error                        | wrapped in a `simple-error` object                                            |
| `resolve`/`reject` after settlement              | no-op, returns the promise                                                    |
| `then` handler raises an ordinary error          | derived promise rejected with that exact object                               |
| callback signals `interrupt-error`               | re-signaled; derived promise left pending; drain flag reset                   |
| `then` handler returns the derived promise       | rejected with `program-error`                                                 |
| `then` handler returns another promise           | adopted                                                                       |
| `then` handler absent                            | that outcome mirrors verbatim (no adoption)                                   |
| `all '()`                                        | fulfilled with `nil`                                                          |
| `any '()`                                        | rejected with a `simple-error` object                                         |
| `delay 0`                                        | already fulfilled with `nil`                                                  |
| `delay` deadline passed before `tick`/`select`   | still `:pending`; `settled?` does not tick                                    |
| no waiters on a rejected promise                 | silent (no unhandled-rejection reporting)                                     |
| `await` non-promise, non-handle value            | `type-error` "expected a promise or waitable handle"                          |
| `await` bad timeout                              | `type-error` "timeout must be nil or a non-negative integer"                  |
| `await` settled promise (any timeout)            | value / exact error re-signaled at the await point                            |
| `await` pending outside a fiber                  | `program-error` "no running fiber"                                            |
| `await` pending inside a C island                | `program-error` naming the C boundary                                         |
| `await` pending promise, timeout 0               | `'timeout` without suspending, anywhere                                       |
| `await` pending promise, timeout > 0             | suspends; promise wins → value/error, expiry → `'timeout`                     |
| `await` ready or closed handle                   | the handle, immediately, anywhere                                             |
| `await` non-waitable handle                      | `type-error` from the shared wait validation                                  |
| `await` pending handle, timeout 0                | `'timeout` without suspending, anywhere                                       |
| `await` pending handle, timeout nil/positive     | suspends; ready/closed → handle; expiry → `'timeout`; cancel → `cancel-error` |
| `await` rejected promise                         | exact error object re-signaled at the await point                             |
| fiber uncaught ordinary error                    | `:rejected`; `join` re-signals the exact error                                |
| fiber uncaught `interrupt-error` or `exit`       | `:aborted`; condition propagates outward; result pending                      |
| stale resume after cancel/done/re-await          | ignored (wait token mismatch)                                                 |
| `cancel` on a `:suspended` fiber                 | synchronous resume with `cancel-error`; cleanups run                          |
| `cancel` on a `:new` fiber                       | `:rejected` with `cancel-error`; thunk never runs                             |
| `run` root pending, no jobs/timers/waits         | `program-error` deadlock                                                      |
| `run` inside a fiber or callback                 | `program-error`                                                               |
| `run` waits pending, no `:poll-fn`/`:wait-fn`    | `%wait-handles` or `tty:wait` if a terminal wait is pending                   |
| `run` waits + legacy `:wait-fn` only             | `(wait-fn budget)` then a zero-timeout default poll                           |
| `run` with handles but no wait provider          | `program-error` "no handle wait provider; grant net or http"                  |
| `run` terminal wait without the tty grant        | `program-error` "terminal waits need the tty module"                          |
| closed handle while a wait is pending            | settles as ready with the handle; next operation signals `:closed`            |
| `run` interrupted during a wait                  | `interrupt-error` out of `run`; waits stay registered                         |
| `select` with promises/timers                    | unchanged; does not drive waits                                               |
| `with-timeout` expiry                            | cancels body fiber, then signals `timeout-error`                              |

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
