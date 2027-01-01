;; Async promises and fibers library.
;;
;; Promises as plain Lisp data: a promise is a vector tagged with a private
;; gensym holding a state (:pending, :fulfilled, :rejected), an outcome (the
;; value, or an error object for a rejection), a waiter list, and an optional
;; deadline.  Fibers are the runtime's LISP_FIBER objects (built in eval.c)
;; wrapped by spawn/join/await/cancel/run/with-timeout; a pending await parks
;; the current fiber's machine and resumes it later with the value or exact
;; error object.
;;
;; Settlement never runs user code.  It moves waiters onto a FIFO job queue
;; drained by one non-recursive trampoline; resolve/reject/then/select/tick
;; drain once at their outer entry, so callbacks run before those calls
;; return without nesting.  Driving a fiber holds the drain guard so promise
;; settlements inside fiber code only enqueue; the scheduler drain runs the
;; callback jobs after the fiber step returns.  A rejection stores the exact
;; error object, ready for await to re-raise with (signal err);
;; interrupt-error always propagates instead of becoming a rejection.
;;
;; Usage:
;;   (require 'async)
;;   (use-package 'async)
;;   (define p (make-promise))
;;   (then p (lambda (v) ...))
;;   (resolve p 42)
;;   (run (lambda () (await p)))
;;
;; Exported from the `async` package:
;;   make-promise, promise?, pending?, settled?,
;;   resolve, reject, then, catch,
;;   all, any, delay, tick, select, drain,
;;   await, spawn, join, cancel, fiber?, fiber-state, run, with-timeout.
;;
;; No host grant is required to load or use promises or fibers.  When
;; `select` or `run` has to block it uses the os module's sleep in short
;; slices unless the caller supplies :wait-fn (the same seam shape as
;; terminal:event-loop).
(in-package "async")

(export 'make-promise
 'promise?
 'pending?
 'settled?
 'resolve
 'reject
 'then
 'catch
 'all
 'any
 'delay
 'tick
 'select
 'drain
 'await
 'spawn
 'join
 'cancel
 'fiber?
 'fiber-state
 'run
 'with-timeout)

;; ---------------------------------------------------------------------------
;; State
;; ---------------------------------------------------------------------------
(define *promise-tag* (gensym))

;; Job queue: FIFO front half and reverse-ordered back half.
(define *jobs-head* nil)

(define *jobs-tail* nil)

(define *draining* #f)

;; Pending delay promises, each with an absolute deadline in slot 4.
(define *timers* nil)

;; Clock seam (milliseconds): tests rebind this to a fake clock.
(define *clock* current-time-ms)

;; ---------------------------------------------------------------------------
;; Promise representation
;; ---------------------------------------------------------------------------
;; All slot knowledge lives in this block so a later C fast path can replace
;; it without touching the public semantics.
(define (make-promise-raw)
  (let ((p (make-vector 5 nil)))
    (vector-set! p 0 *promise-tag*)
    (vector-set! p 1 :pending)
    p))

(define (promise-state p) (vector-ref p 1))

(define (promise-value p) (vector-ref p 2))

(define (promise-waiters p) (vector-ref p 3))

(define (promise-deadline p) (vector-ref p 4))

;; ---------------------------------------------------------------------------
;; Errors and validation
;; ---------------------------------------------------------------------------
(define (make-error type message) "Build an error object without raising it."
  (condition-case e (signal type message)
    (error e)))

(define (type-fail name message)
  (signal 'type-error (format nil "async:~A: ~A" name message)))

(define (require-promise p name)
  (unless (promise? p) (type-fail name "expected a promise")))

(define (require-callable-or-nil cb name)
  (unless (or (null? cb) (callable? cb))
    (type-fail name "expected a function or nil")))

(define (require-callable cb name)
  (unless (callable? cb) (type-fail name "expected a function")))

(define (require-promise-list ps name)
  (unless (list? ps) (type-fail name "expected a list of promises"))
  (for-each
   (lambda (p)
     (unless (promise? p) (type-fail name "expected a list of promises")))
   ps))

(define (require-timeout timeout name)
  (unless (or (null? timeout) (and (integer? timeout) (>= timeout 0)))
    (type-fail name "timeout must be nil or a non-negative integer")))

(define (opt-value opts key default)
  "Look KEY up in the OPTS alist, returning DEFAULT when absent."
  (if (null? opts)
    default
    (let ((pair (assoc key opts)))
      (if pair (cdr pair) default))))

(define (as-error reason)
  "Return REASON if it is an error object, else wrap it in simple-error."
  (if (error? reason)
    reason
    (make-error 'simple-error (format nil "~A" reason))))

;; ---------------------------------------------------------------------------
;; Predicates
;; ---------------------------------------------------------------------------
(defun promise? (x)
  "Return #t when X is an async promise object, #f otherwise.
   Promises are identity objects: compare them with eq?, not equal?."
  (and (vector? x) (= (length x) 5) (eq? (vector-ref x 0) *promise-tag*)))

(defun pending? (p)
  "Return #t while P is a pending promise; signal type-error otherwise."
  (require-promise p "pending?")
  (eq? (promise-state p) :pending))

(defun settled? (p)
  "Return #t when P is fulfilled or rejected; signal type-error otherwise.
   Does not advance timers: a delay settles only when tick or select
   observes its deadline."
  (require-promise p "settled?")
  (not (eq? (promise-state p) :pending)))

;; ---------------------------------------------------------------------------
;; Job queue and drain trampoline
;; ---------------------------------------------------------------------------
(define (enqueue-job! job) (set! *jobs-tail* (cons job *jobs-tail*)))

(define (has-jobs?) (or (pair? *jobs-head*) (pair? *jobs-tail*)))

(define (dequeue-job!)
  (when (null? *jobs-head*) (set! *jobs-head* (reverse *jobs-tail*))
    (set! *jobs-tail* nil))
  (let ((job (car *jobs-head*)))
    (set! *jobs-head* (cdr *jobs-head*))
    job))

(defun drain ()
  "Run queued promise callbacks to exhaustion. Returns nil.
   Rarely needed: resolve, reject, then, catch, all, any, tick and select
   drain automatically.  Useful for a host turn or after an interrupted
   drain left jobs queued; a call from inside a callback is a no-op."
  (unless *draining* (set! *draining* #t)
    (unwind-protect
      (let loop ()
        (when (has-jobs?) (let ((job (dequeue-job!)))
                            (job))
          (loop)))
      (set! *draining* #f)))
  nil)

;; ---------------------------------------------------------------------------
;; Settlement and waiters
;; ---------------------------------------------------------------------------
(define (remove-timer! p)
  (when (pair? *timers*)
    (set! *timers* (filter (lambda (q) (not (eq? q p))) *timers*))))

(define (enqueue-waiter! w state value)
  (enqueue-job! (lambda () (w state value))))

;; Settle P if pending; returns #t when it settled, nil otherwise.
(define (settle-promise! p state value)
  (if (eq? (promise-state p) :pending)
    (progn (vector-set! p 1 state) (vector-set! p 2 value)
      (when (not (null? (promise-deadline p))) (remove-timer! p)
        (vector-set! p 4 nil))
      (let ((ws (reverse (promise-waiters p))))
        (vector-set! p 3 nil)
        (for-each (lambda (w) (enqueue-waiter! w state value)) ws))
      #t)
    nil))

(define (add-waiter! p w)
  (if (eq? (promise-state p) :pending)
    (vector-set! p 3 (cons w (promise-waiters p)))
    (enqueue-waiter! w (promise-state p) (promise-value p))))

;; ---------------------------------------------------------------------------
;; Constructors, resolve, reject
;; ---------------------------------------------------------------------------
(defun make-promise ()
  "Return a new pending promise object."
  (make-promise-raw))

(defun resolve (p value)
  "Fulfil promise P with VALUE and return P.
   VALUE is stored verbatim, even when it is itself a promise.  A promise
   settles at most once: resolving a settled promise is a no-op."
  (require-promise p "resolve")
  (when (settle-promise! p :fulfilled value) (drain))
  p)

(defun reject (p reason)
  "Reject promise P with REASON and return P.
   REASON is stored verbatim when it is an error object, otherwise it is
   wrapped once in a simple-error.  The first settlement wins; rejecting a
   settled promise is a no-op."
  (require-promise p "reject")
  (when (settle-promise! p :rejected (as-error reason)) (drain))
  p)

;; ---------------------------------------------------------------------------
;; then / catch
;; ---------------------------------------------------------------------------
(define (self-resolution-error)
  (make-error 'program-error "promise resolved with itself"))

(define (adopt-promise! d v)
  (cond
    ((eq? v d) (settle-promise! d :rejected (self-resolution-error)))
    ((eq? (promise-state v) :pending)
     (add-waiter! v (lambda (state value) (settle-promise! d state value))))
    (#t (settle-promise! d (promise-state v) (promise-value v)))))

(define (run-handler cb value d)
  (condition-case err
    (let ((v (cb value)))
      (if (promise? v)
        (adopt-promise! d v)
        (settle-promise! d :fulfilled v)))
    (error
     (if (interrupt-error? err)
       (signal err)
       (settle-promise! d :rejected err)))))

(defun then (p on-fulfilled &optional on-rejected)
  "Attach callbacks to P and return a derived promise.
   ON-FULFILLED receives the value; ON-REJECTED receives the error object.
   A missing handler passes that outcome through verbatim.  A handler that
   returns normally fulfils the derived promise with its value, adopting the
   result when it is a promise (returning the derived promise itself rejects
   it with program-error).  A handler that raises rejects the derived promise
   with that exact error object; interrupt-error is re-signaled instead."
  (require-promise p "then")
  (require-callable-or-nil on-fulfilled "then")
  (require-callable-or-nil on-rejected "then")
  (let ((d (make-promise-raw)))
    (add-waiter!
     p
     (lambda (state value)
       (let ((cb (if (eq? state :fulfilled) on-fulfilled on-rejected)))
         (if (null? cb)
           (settle-promise! d state value)
           (run-handler cb value d)))))
    (drain)
    d))

(defun catch (p on-rejected)
  "Handle rejection of P with ON-REJECTED and return a derived promise.
   Equivalent to (then p nil on-rejected): fulfilments pass through."
  (require-promise p "catch")
  (require-callable on-rejected "catch")
  (then p nil on-rejected))

;; ---------------------------------------------------------------------------
;; all / any
;; ---------------------------------------------------------------------------
(define (vector->list v)
  (let loop ((i (- (length v) 1))
             (acc nil))
    (if (< i 0)
      acc
      (loop (- i 1) (cons (vector-ref v i) acc)))))

(defun all (promises)
  "Return a promise that fulfils with a list of values in input order.
   A rejection rejects the derived promise with that exact error object.
   The empty list fulfils immediately with nil."
  (require-promise-list promises "all")
  (let ((d (make-promise-raw)))
    (let ((n (length promises)))
      (if (= n 0)
        (progn (settle-promise! d :fulfilled nil) (drain)
          d)
        (let ((vals (make-vector n nil))
              (left n)
              (index 0))
          (for-each
           (lambda (q)
             (let ((idx index))
               (set! index (+ index 1))
               (add-waiter!
                q
                (lambda (state value)
                  (when (eq? (promise-state d) :pending)
                    (if (eq? state :rejected)
                      (settle-promise! d :rejected value)
                      (progn (vector-set! vals idx value)
                        (set! left (- left 1))
                        (when (= left 0)
                          (settle-promise!
                           d
                           :fulfilled
                           (vector->list vals))))))))))
           promises)
          (drain)
          d)))))

(defun any (promises)
  "Return a promise that fulfils with the first fulfilled value.
   When every promise rejects (or the list is empty), the derived promise is
   rejected with the first rejection in list order (a simple-error object
   for the empty list)."
  (require-promise-list promises "any")
  (let ((d (make-promise-raw)))
    (let ((n (length promises)))
      (if (= n 0)
        (progn
          (settle-promise!
           d
           :rejected
           (make-error 'simple-error "async:any: no promises"))
          (drain)
          d)
        (let ((errs (make-vector n nil))
              (left n)
              (index 0))
          (for-each
           (lambda (q)
             (let ((idx index))
               (set! index (+ index 1))
               (add-waiter!
                q
                (lambda (state value)
                  (when (eq? (promise-state d) :pending)
                    (if (eq? state :fulfilled)
                      (settle-promise! d :fulfilled value)
                      (progn (vector-set! errs idx value)
                        (set! left (- left 1))
                        (when (= left 0)
                          (settle-promise!
                           d
                           :rejected
                           (vector-ref errs 0))))))))))
           promises)
          (drain)
          d)))))

;; ---------------------------------------------------------------------------
;; Timers: delay and tick
;; ---------------------------------------------------------------------------
(define (now) (*clock*))

(defun delay (ms)
  "Return a promise that fulfils with nil after MS milliseconds.
   MS must be a non-negative integer.  A positive delay is settled when tick
   or select observes its deadline; 0 returns an already fulfilled promise."
  (unless (and (integer? ms) (>= ms 0))
    (type-fail "delay" "duration must be a non-negative integer"))
  (let ((p (make-promise-raw)))
    (if (= ms 0)
      (progn (settle-promise! p :fulfilled nil) p)
      (progn (vector-set! p 4 (+ (now) ms)) (set! *timers* (cons p *timers*))
        p))))

(defun tick ()
  "Resolve every delay promise whose deadline has passed. Returns the count.
   Also drops already-settled promises from the timer list and drains any
   callbacks the settlements queued."
  (let ((current (now))
        (due nil)
        (keep nil))
    (for-each
     (lambda (p)
       (cond
         ((not (eq? (promise-state p) :pending)) nil)
         ((<= (promise-deadline p) current) (set! due (cons p due)))
         (#t (set! keep (cons p keep)))))
     *timers*)
    (set! *timers* (reverse keep))
    (let ((count 0))
      (for-each
       (lambda (p)
         (when (settle-promise! p :fulfilled nil) (set! count (+ count 1))))
       (reverse due))
      (when (> count 0) (drain))
      count)))

;; ---------------------------------------------------------------------------
;; select
;; ---------------------------------------------------------------------------
(define (promise-result p)
  (let ((state (promise-state p))
        (outcome (promise-value p)))
    (if (eq? state :fulfilled)
      (list (cons 'promise p) (cons 'status :fulfilled) (cons 'value outcome))
      (list (cons 'promise p) (cons 'status :rejected) (cons 'error outcome)))))

(define (first-settled-result promises)
  (cond
    ((null? promises) nil)
    ((not (eq? (promise-state (car promises)) :pending))
     (promise-result (car promises)))
    (#t (first-settled-result (cdr promises)))))

(define (earliest-deadline)
  (let loop ((ps *timers*)
             (best nil))
    (cond
      ((null? ps) best)
      ((not (eq? (promise-state (car ps)) :pending)) (loop (cdr ps) best))
      (#t
       (let ((d (promise-deadline (car ps))))
         (if (or (null? best) (< d best))
           (loop (cdr ps) d)
           (loop (cdr ps) best)))))))

;; Return nil (wait forever) or a millisecond budget (may be <= 0).
(define (wait-budget deadline)
  (let ((current (now))
        (timer (earliest-deadline)))
    (let ((timeout-left (if (null? deadline) nil (- deadline current)))
          (timer-left (if (null? timer) nil (- timer current))))
      (cond
        ((and (null? timeout-left) (null? timer-left)) nil)
        ((null? timeout-left) timer-left)
        ((null? timer-left) timeout-left)
        (#t (min timeout-left timer-left))))))

(define (default-wait ms)
  (cond
    ((null? ms)
     (signal
      'program-error
      "async:select would wait forever; pass :wait-fn"))
    ((not (bound? 'os:sleep))
     (signal
      'program-error
      "async:select needs the os module to sleep; pass :wait-fn"))
    ((<= ms 0) nil)
    (#t
     (let loop ((left ms))
       (when (> left 0)
         (let ((slice (min left 100)))
           (os:sleep slice)
           (loop (- left slice))))))))

(define (select-wait-fn opts)
  (let ((custom (opt-value opts :wait-fn nil)))
    (cond
      ((null? custom) default-wait)
      ((callable? custom) custom)
      (#t (type-fail "select" ":wait-fn must be a function")))))

;; ---------------------------------------------------------------------------
;; Fibers: await, spawn, join, cancel, run, with-timeout
;; ---------------------------------------------------------------------------
(define (program-fail name message)
  (signal 'program-error (format nil "async:~A: ~A" name message)))

(define (require-fiber f name)
  (unless (fiber? f) (type-fail name "expected a fiber")))

(define (require-function fn name)
  (unless (or (function? fn) (builtin? fn))
    (type-fail name "expected a function")))

(define (with-drain-suspended thunk)
  (let ((was *draining*))
    (set! *draining* #t)
    (unwind-protect (thunk) (set! *draining* was))))

(define (settle-fiber! f)
  (let ((state (%fiber-state f))
        (result (%fiber-result f)))
    (cond
      ((eq? state :fulfilled)
       (when (eq? (promise-state result) :pending)
         (settle-promise! result :fulfilled (%fiber-value f)))
       (drain))
      ((eq? state :rejected)
       (when (eq? (promise-state result) :pending)
         (settle-promise! result :rejected (%fiber-error f)))
       (drain))
      (#t nil)))
  f)

(defun fiber? (x)
  "Return #t when X is a fiber object, #f otherwise. Never raises.
   Fibers are identity objects: compare them with eq?."
  (%fiber? x))

(defun fiber-state (f)
  "Return the state keyword of fiber F: :new, :running, :suspended,
   :fulfilled, :rejected or :aborted. Signals type-error for a non-fiber.
   :aborted means interrupt-error or exit escaped the fiber; the result
   promise is left pending and join re-signals the stored error."
  (require-fiber f "fiber-state")
  (%fiber-state f))

(defun await (p)
  "Wait for promise P and return its fulfilled value.
   A rejected promise re-signals its exact error object at the await point.
   An already-settled promise returns or re-raises immediately anywhere.
   A pending promise suspends the current fiber until it settles; outside a
   fiber, or inside a C island within a fiber, it signals program-error."
  (require-promise p "await")
  (let ((state (promise-state p)))
    (cond
      ((eq? state :fulfilled) (promise-value p))
      ((eq? state :rejected) (signal (promise-value p)))
      (#t
       (let ((fiber (%fiber-current))
             (token (cons 'await-token nil)))
         (add-waiter!
          p
          (lambda (s v)
            (enqueue-job!
             (lambda ()
               (let ((new
                      (if (eq? s :fulfilled)
                        (%fiber-resume-value fiber token v)
                        (%fiber-resume-error fiber token v))))
                 (when new (settle-fiber! fiber)))))))
         (%fiber-suspend! token))))))

(defun spawn (thunk)
  "Create a fiber around THUNK (a function or builtin called with no
   arguments), enqueue its start job in the promise job queue, and return the
   fiber. Does not drain: the thunk starts on the next drain, run or
   scheduler turn. THUNK may not be a macro; signals type-error otherwise."
  (require-function thunk "spawn")
  (let* ((result (make-promise-raw))
         (fiber (%fiber-make thunk result)))
    (enqueue-job!
     (lambda ()
       (when (eq? (%fiber-state fiber) :new) (%fiber-start fiber)
         (settle-fiber! fiber))))
    fiber))

(defun join (f)
  "Wait for fiber F and return its result value; a rejected fiber re-signals
   its exact error object at the join point. A fiber in :aborted state
   re-signals its stored interrupt/exit error immediately. Repeatable: the
   fiber's result promise is shared. Signals type-error for a non-fiber."
  (require-fiber f "join")
  (if (eq? (%fiber-state f) :aborted)
    (let ((err (%fiber-error f)))
      (signal
       (if (error? err)
         err
         (make-error 'simple-error "async:join: fiber aborted"))))
    (await (%fiber-result f))))

(defun cancel (f)
  "Cancel fiber F and return F.
   A :new fiber becomes :rejected with cancel-error without running its
   thunk. A :suspended fiber is resumed synchronously with cancel-error
   raised at its await point, so condition-case and unwind-protect run; the
   cancellation is sticky, so any later await raises the same condition
   without suspending. Cancelling the currently running fiber sets the
   sticky flag for its next await. A terminal or :aborted fiber is a no-op.
   Signals type-error for a non-fiber."
  (require-fiber f "cancel")
  (let ((err (make-error 'cancel-error "fiber cancelled")))
    (with-drain-suspended (lambda () (%fiber-cancel! f err)))
    (settle-fiber! f)
    f))

(define (race promises)
  "Return a promise fulfilled with the first-settled input's select-style
   result alist. Internal helper for with-timeout."
  (let ((d (make-promise-raw)))
    (for-each
     (lambda (p)
       (add-waiter!
        p
        (lambda (state value)
          (when (eq? (promise-state d) :pending)
            (settle-promise! d :fulfilled (promise-result p))))))
     promises)
    (drain)
    d))

(define (with-timeout-run ms thunk)
  (unless (or (null? ms) (and (integer? ms) (>= ms 0)))
    (type-fail "with-timeout" "timeout must be nil or a non-negative integer"))
  (if (null? ms)
    (thunk)
    (progn (%fiber-current)
      (let* ((work (spawn thunk))
             (timer (delay ms))
             (r (await (race (list (%fiber-result work) timer)))))
        (if (eq? (cdr (assoc 'promise r)) timer)
          (progn (cancel work)
            (signal
             (make-error 'timeout-error "async:with-timeout: timed out")))
          (progn
            (when (eq? (promise-state timer) :pending)
              (settle-promise! timer :fulfilled nil))
            (if (eq? (cdr (assoc 'status r)) :rejected)
              (signal (cdr (assoc 'error r)))
              (cdr (assoc 'value r)))))))))

(defmacro with-timeout (ms . body)
  "Run BODY in a child fiber; if it has not finished within MS milliseconds,
   cancel it (running its unwind-protect cleanups) and signal timeout-error.
   MS must be nil (no timeout) or a non-negative integer. Requires a running
   fiber when MS is an integer."
  `(async::with-timeout-run ,ms (lambda () ,@body)))

(defun run (thunk &optional opts)
  "Run THUNK as the root fiber and return its value (re-signalling its error
   if it fails). OPTS is an alist; :wait-fn overrides the blocking primitive
   with the same (fn ms-or-nil) contract as select.

   Drains the job queue to exhaustion, ticks due timers, and waits for the
   next timer deadline using the default os:sleep slices (or :wait-fn) until
   the root fiber settles. Signals program-error when the root stays pending
   with no queued jobs or pending timers (deadlock), or when called inside a
   fiber or promise callback. Does not own handles or I/O; Stage 3 extends
   this loop."
  (require-function thunk "run")
  (when (or *draining* (%fiber-active?))
    (program-fail "run" "cannot run inside a fiber or callback"))
  (let* ((custom (if (null? opts) nil (opt-value opts :wait-fn nil)))
         (wait-fn (select-wait-fn opts))
         (root (spawn thunk)))
    (let loop ()
      (drain)
      (let ((result (%fiber-result root)))
        (if (not (pending? result))
          (await result)
          (progn (tick)
            (if (not (pending? result))
              (await result)
              (let ((budget (wait-budget nil)))
                (cond
                  ((and (not (null? budget)) (<= budget 0)) (loop))
                  ((not (null? budget)) (wait-fn budget) (loop))
                  ((null? custom)
                   (program-fail "run"
                    "deadlock: no queued jobs or pending timers"))
                  (#t (wait-fn nil) (loop)))))))))))

(defun select (promises &optional timeout-ms opts)
  "Wait until one of PROMISES settles or TIMEOUT-MS expires.
   PROMISES is a list of promise objects.  TIMEOUT-MS is nil (wait forever)
   or a non-negative integer.  OPTS is an alist; :wait-fn overrides the
   blocking primitive, called with a millisecond budget or nil (wait forever)
   and ignored on return.

   Returns the first settled promise in list order as an alist:
     ((promise . P) (status . :fulfilled) (value . V))
     ((promise . P) (status . :rejected) (error . E))
   or the symbol timeout when the budget expires with nothing settled.
   Does not run an event loop: with no :wait-fn it sleeps in short os:sleep
   slices, and waiting forever needs an explicit :wait-fn."
  (require-promise-list promises "select")
  (require-timeout timeout-ms "select")
  (let ((wait-fn (select-wait-fn opts))
        (deadline (if (null? timeout-ms) nil (+ (now) timeout-ms))))
    (when (and (null? promises) (null? timeout-ms))
      (signal
       'program-error
       "async:select: no promises and no timeout would wait forever"))
    (let loop ()
      (tick)
      (let ((result (first-settled-result promises)))
        (if (not (null? result))
          result
          (if (and (not (null? deadline)) (>= (now) deadline))
            'timeout
            (let ((budget (wait-budget deadline)))
              (cond
                ((and (not (null? budget)) (<= budget 0)) (loop))
                ((null? budget)
                 (wait-fn nil)
                 (loop))
                (#t
                 (wait-fn budget)
                 (loop))))))))))

(provide 'async)
