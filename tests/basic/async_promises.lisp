(fs:load "tests/test-helpers.lisp")

(require 'async)

(use-package 'async)

;; A pre-made error object used where rejection identity matters.
(define err (condition-case e (signal 'simple-error "boom") (error e)))

;; ---------------------------------------------------------------------------
;; Basics: make-promise, predicates, resolve, reject, first settlement wins
;; ---------------------------------------------------------------------------
(define p (make-promise))

(assert-true (promise? p) "make-promise returns a promise")

(assert-false (promise? 'not-a-promise) "a symbol is not a promise")
(assert-false (promise? #(1 2 3 4 5)) "a plain vector is not a promise")
(assert-false (promise? #(1 2 3)) "a short vector is not a promise")

(assert-true (pending? p) "a fresh promise is pending")

(assert-false (settled? p) "a fresh promise is not settled")

(define resolved-p (resolve p 42))

(assert-true (eq? resolved-p p) "resolve returns the promise")

(assert-false (pending? p) "a resolved promise is not pending")

(assert-true (settled? p) "a resolved promise is settled")

(assert-equal 42 (cdr (assoc 'value (select (list p) 0)))
 "resolved promise carries its value")

;; First settlement wins; later calls are no-ops.
(reject p err)

(resolve p 99)

(assert-equal 42 (cdr (assoc 'value (select (list p) 0)))
 "the first settlement wins")

;; Rejection stores the exact error object.
(define rp (make-promise))

(define rp-return (reject rp err))

(assert-true (eq? rp-return rp) "reject returns the promise")

(define rp-result (select (list rp) 0))

(assert-equal :rejected (cdr (assoc 'status rp-result))
 "a rejected promise reports :rejected")

(assert-true (eq? err (cdr (assoc 'error rp-result)))
 "rejection stores the exact error object")

;; Resolving with a promise stores it verbatim (promises are data).
(define inner (resolve (make-promise) 7))

(define holder (resolve (make-promise) inner))

(assert-true (eq? inner (cdr (assoc 'value (select (list holder) 0))))
 "resolve does not adopt a promise value")

;; Rejecting with a non-error wraps it in a simple-error object.
(define wrapped (select (list (reject (make-promise) "oops")) 0))

(assert-equal :rejected (cdr (assoc 'status wrapped))
 "reject with a string still rejects")

(assert-true (error? (cdr (assoc 'error wrapped)))
 "reject with a string yields an error object")

(assert-equal 'simple-error (error-type (cdr (assoc 'error wrapped)))
 "the wrapped error is a simple-error")
(assert-equal "oops" (error-message (cdr (assoc 'error wrapped)))
 "the wrapped error carries the message")

;; ---------------------------------------------------------------------------
;; Validation
;; ---------------------------------------------------------------------------
(assert-error (resolve 42 1) "resolve requires a promise")
(assert-error (reject 42 1) "reject requires a promise")
(assert-error (pending? 42) "pending? requires a promise")
(assert-error (settled? 42) "settled? requires a promise")
(assert-error (then 42 (lambda (x) x)) "then requires a promise")
(assert-error (then (make-promise) 42) "then requires callback or nil")
(assert-error (then (make-promise) nil 42)
 "then rejection handler must be a function or nil")
(assert-error (catch (make-promise) 42) "catch requires a function")
(assert-error (all 42) "all requires a list")
(assert-error (all (list 42)) "all elements must be promises")
(assert-error (any 42) "any requires a list")
(assert-error (any (list 42)) "any elements must be promises")
(assert-error (delay -1) "delay rejects a negative duration")
(assert-error (delay "x") "delay requires an integer")
(assert-error (select 42 0) "select requires a list")
(assert-error (select (list 42) 0) "select elements must be promises")
(assert-error (select '() -1) "select rejects a negative timeout")
(assert-error (select '() nil) "select with no promises and no timeout")
(assert-error (select '() 0 (list (cons :wait-fn 42)))
 "select :wait-fn must be a function")

;; ---------------------------------------------------------------------------
;; then / catch
;; ---------------------------------------------------------------------------
(define d1 (then (resolve (make-promise) 41) (lambda (v) (+ v 1))))

(assert-equal 42 (cdr (assoc 'value (select (list d1) 0)))
 "then maps a fulfilled value")

(define d2 (then rp (lambda (v) 'nope)))

(assert-equal :rejected (cdr (assoc 'status (select (list d2) 0)))
 "then passes a rejection through when no rejection handler")

(assert-true (eq? err (cdr (assoc 'error (select (list d2) 0))))
 "pass-through keeps the exact error object")

(define caught-error nil)

(define d3 (catch rp (lambda (e) (set! caught-error e) 'recovered)))

(assert-true (eq? err caught-error) "catch receives the error object")

(assert-equal 'recovered (cdr (assoc 'value (select (list d3) 0)))
 "catch handler result fulfils the derived promise")

(define d4 (catch (resolve (make-promise) 5) (lambda (e) 'nope)))

(assert-equal 5 (cdr (assoc 'value (select (list d4) 0)))
 "catch passes a fulfilment through")

;; then on an already-settled promise is settled before then returns.
(define d5 (then (resolve (make-promise) 21) (lambda (v) (* v 2))))

(assert-true (settled? d5) "then on a settled promise settles before return")

(assert-equal 42 (cdr (assoc 'value (select (list d5) 0)))
 "and carries the handler result")

;; Callback raising an ordinary error rejects the derived promise.
(define raised-err
  (condition-case e (signal 'type-error "handler failure")
    (error e)))

(define d6 (then (resolve (make-promise) 1) (lambda (v) (signal raised-err))))

(define d6-result (select (list d6) 0))

(assert-equal :rejected (cdr (assoc 'status d6-result))
 "a raising callback rejects the derived promise")

(assert-true (eq? raised-err (cdr (assoc 'error d6-result)))
 "the exact raised error object is stored")

;; Callback returning a pending promise adopts it.
(define target (make-promise))

(define d7 (then (resolve (make-promise) 1) (lambda (v) target)))

(assert-true (pending? d7) "adopting a pending promise stays pending")

(resolve target 99)

(assert-equal 99 (cdr (assoc 'value (select (list d7) 0)))
 "adoption follows the target's fulfilment")

;; Adopting a rejected promise propagates its error object.
(define target2 (make-promise))

(reject target2 err)

(define d8 (then (resolve (make-promise) 1) (lambda (v) target2)))

(assert-true
 (eq? err (cdr (assoc 'error (select (list d8) 0))))
 "adoption propagates the target's error object")

;; Adopting an already-settled promise settles immediately.
(define target3 (resolve (make-promise) 'ready))

(define d9 (then (resolve (make-promise) 1) (lambda (v) target3)))

(assert-equal 'ready (cdr (assoc 'value (select (list d9) 0)))
 "adoption of a settled promise settles at once")

;; Self-adoption is rejected with program-error.
(define self-p (make-promise))

(define self-d (then self-p (lambda (v) self-d)))

(resolve self-p 1)

(define self-result (select (list self-d) 0))

(assert-equal :rejected (cdr (assoc 'status self-result))
 "returning the derived promise rejects it")
(assert-equal 'program-error (error-type (cdr (assoc 'error self-result)))
 "self-adoption rejects with program-error")

;; Multiple waiters run in registration order.
(define order-p (make-promise))

(define order nil)

(then order-p (lambda (v) (set! order (append order '(1)))))
(then order-p (lambda (v) (set! order (append order '(2)))))
(then order-p (lambda (v) (set! order (append order '(3)))))

(resolve order-p 'x)

(assert-equal '(1 2 3) order "waiters run in registration order")

;; Nested then on a settled promise runs after the current job.
(define nested-p (resolve (make-promise) 10))

(define nested-log nil)

(then nested-p
 (lambda (v) (set! nested-log (append nested-log '(a)))
   (then nested-p
    (lambda (w) (set! nested-log (append nested-log (list (list 'c w))))))
   (set! nested-log (append nested-log '(b)))))

(assert-equal '(a b (c 10)) nested-log
 "callbacks queued from a callback run after the current job")

;; A long chain settles iteratively (no recursion in the drain loop).
(define chain-depth 2000)

(define chain-p (make-promise))

(define chain chain-p)

(do ((i 0 (+ i 1))) ((>= i chain-depth))
  (let ((prev chain))
    (set! chain (then prev (lambda (v) (+ v 1))))))

(resolve chain-p 0)

(assert-equal chain-depth (cdr (assoc 'value (select (list chain) 0)))
 "a long then chain settles without stack growth")

;; ---------------------------------------------------------------------------
;; Interrupts
;; ---------------------------------------------------------------------------
(define ip (make-promise))

(define id (then ip (lambda (v) (signal 'interrupt-error "stop-now"))))

(define caught-interrupt nil)

(condition-case e (resolve ip 1)
  (error (set! caught-interrupt e)))

(assert-true (interrupt-error? caught-interrupt)
 "interrupt-error escapes resolve instead of rejecting")
(assert-true (settled? ip) "the original promise still settled")
(assert-true (pending? id) "the interrupted derived promise stays pending")

;; An interrupted drain leaves later jobs queued; drain runs them next time.
(define rp2 (make-promise))

(define rorder nil)

(then rp2
 (lambda (v) (set! rorder (append rorder '(first)))
   (signal 'interrupt-error "stop")))
(then rp2 (lambda (v) (set! rorder (append rorder '(second)))))

(define caught2 nil)

(condition-case e (resolve rp2 1)
  (error (set! caught2 e)))

(assert-true (interrupt-error? caught2) "interrupt interrupts the drain")

(assert-equal '(first) rorder "the interrupted job ran; later jobs waited")

(drain)

(assert-equal '(first second) rorder "drain runs the leftover jobs")

(define recovery (resolve (make-promise) 'ok))

(define seen-recovery nil)

(then recovery (lambda (v) (set! seen-recovery v)))

(assert-equal 'ok seen-recovery "draining works again after an interrupt")

;; unwind-protect cleanups run when a callback is interrupted.
(define up-p (make-promise))

(define cleaned #f)

(then up-p
 (lambda (v)
   (unwind-protect (signal 'interrupt-error "stop") (set! cleaned #t))))

(condition-case e (resolve up-p 1)
  (error nil))

(assert-true cleaned "unwind-protect cleanup ran on interrupt")

;; ---------------------------------------------------------------------------
;; all / any
;; ---------------------------------------------------------------------------
(define empty-all (all '()))

(assert-equal :fulfilled (cdr (assoc 'status (select (list empty-all) 0)))
 "all of empty list fulfils")

(assert-nil (cdr (assoc 'value (select (list empty-all) 0)))
 "all of empty list fulfils with nil")

(define a1 (make-promise))

(define a2 (make-promise))

(define ap (all (list a1 a2)))

(resolve a2 2)

(assert-true (pending? ap) "all waits for every promise")

(resolve a1 1)

(define a-result (select (list ap) 0))

(assert-equal '(1 2) (cdr (assoc 'value a-result))
 "all keeps input order regardless of settlement order")

(define b1 (make-promise))

(define b2 (make-promise))

(define bp (all (list b1 b2)))

(define b-err (condition-case e (signal 'simple-error "b-fail") (error e)))

(reject b2 b-err)

(resolve b1 'ignored)

(define b-result (select (list bp) 0))

(assert-equal :rejected (cdr (assoc 'status b-result))
 "all rejects when any input rejects")

(assert-true (eq? b-err (cdr (assoc 'error b-result)))
 "all keeps the exact rejection error")

(define ba (reject (make-promise) err))

(define bb (reject (make-promise) raised-err))

(define both-rejected (select (list (all (list ba bb))) 0))

(assert-true (eq? err (cdr (assoc 'error both-rejected)))
 "all picks the first rejection in input order")

(define c1 (make-promise))

(define c2 (make-promise))

(define cp (any (list c1 c2)))

(define any-err (condition-case e (signal 'simple-error "c-fail") (error e)))

(reject c2 any-err)

(assert-true (pending? cp) "any stays pending after one rejection")

(resolve c1 7)

(assert-equal 7 (cdr (assoc 'value (select (list cp) 0)))
 "any fulfils with the first fulfilled value")

(define da (reject (make-promise) err))

(define db (reject (make-promise) raised-err))

(define all-rejected (select (list (any (list da db))) 0))

(assert-equal :rejected (cdr (assoc 'status all-rejected))
 "any rejects when every input rejects")

(assert-true (eq? err (cdr (assoc 'error all-rejected)))
 "any reports the first rejection in list order")

(define empty-any (select (list (any '())) 0))

(assert-equal :rejected (cdr (assoc 'status empty-any))
 "any of empty list rejects")

(assert-true (error? (cdr (assoc 'error empty-any)))
 "any of empty list rejects with an error object")

(define fa (make-promise))

(define fb (make-promise))

(define fany (any (list fa fb)))

(resolve fb 'first)
(resolve fa 'second)

(assert-equal 'first (cdr (assoc 'value (select (list fany) 0)))
 "any keeps the first fulfilment")

;; ---------------------------------------------------------------------------
;; delay / tick with a fake clock
;; ---------------------------------------------------------------------------
(define saved-clock async::*clock*)

(define fake-now 1000)

(set! async::*clock* (lambda () fake-now))

(unwind-protect
  (progn
    ;; delay 0 is already fulfilled.
    (define d0 (delay 0))
    (assert-true (settled? d0) "delay 0 settles immediately")
    (assert-nil (cdr (assoc 'value (select (list d0) 0)))
     "delay 0 fulfils with nil")
    ;; A positive delay is pending until tick observes the deadline.
    (define d1 (delay 10))
    (define ticked-value 'unset)
    (define t1 (then d1 (lambda (v) (set! ticked-value v) 'done)))
    (assert-false (settled? d1) "a delay starts pending")
    (assert-equal 0 (tick) "tick before the deadline resolves nothing")
    (assert-false (settled? d1) "still pending before the deadline")
    (set! fake-now 1010)
    (assert-equal 1 (tick) "tick at the deadline resolves one delay")
    (assert-true (settled? d1) "the delay is settled after tick")
    (assert-nil ticked-value "delay fulfils with nil")
    (assert-equal 'done (cdr (assoc 'value (select (list t1) 0)))
     "the delay callback ran during tick")
    (assert-equal 0 (tick) "a settled delay is not resolved twice")
    ;; settled? does not advance the clock.
    (define d2 (delay 5))
    (set! fake-now 1020)
    (assert-false (settled? d2) "settled? does not tick timers")
    (assert-equal 1 (tick) "tick resolves the overdue delay")
    ;; Rejected delays are dropped from the timer list.
    (define d3 (delay 50))
    (reject d3 err)
    (set! fake-now 2000)
    (assert-equal 0 (tick) "a rejected delay is not resolved by tick")
    (assert-equal :rejected (cdr (assoc 'status (select (list d3) 0)))
     "the rejected delay keeps its rejection")
    ;; select waits for a delay deadline and passes the remaining budget.
    (define waits nil)
    (define (advancing-wait)
      (lambda (ms) (set! waits (append waits (list ms)))
        (when (not (null? ms)) (set! fake-now (+ fake-now ms)))))
    (set! fake-now 3000)
    (define d4 (delay 40))
    (define d4-result
      (select (list d4) 1000 (list (cons :wait-fn (advancing-wait)))))
    (assert-equal :fulfilled (cdr (assoc 'status d4-result))
     "select wakes for a delay deadline")
    (assert-equal 3040 fake-now "select advanced the clock by the delay")
    (assert-equal '(40) waits "select passed the delay budget to wait-fn")
    ;; select timeout with a fake wait-fn.
    (define pending-p (make-promise))
    (set! waits nil)
    (set! fake-now 4000)
    (define timeout-result
      (select (list pending-p) 25 (list (cons :wait-fn (advancing-wait)))))
    (assert-equal 'timeout timeout-result "select returns timeout")
    (assert-equal '(25) waits "select passed the timeout budget")
    (assert-equal 4025 fake-now "select advanced the clock by the timeout")
    ;; timeout 0 polls without calling wait-fn.
    (define calls 0)
    (define poll-result
      (select (list pending-p) 0
       (list (cons :wait-fn (lambda (ms) (set! calls (+ calls 1)))))))
    (assert-equal 'timeout poll-result "select 0 polls")
    (assert-equal 0 calls "select 0 does not call wait-fn")
    ;; already settled promises return without calling wait-fn.
    (define ready-p (resolve (make-promise) 'now))
    (set! calls 0)
    (define ready-result
      (select (list ready-p) 0
       (list (cons :wait-fn (lambda (ms) (set! calls (+ calls 1)))))))
    (assert-equal 'now (cdr (assoc 'value ready-result))
     "already settled promise returns its value")
    (assert-equal 0 calls "settled promise does not wait")
    ;; list order is the priority when several promises are settled.
    (define l1 (resolve (make-promise) 'one))
    (define l2 (reject (make-promise) err))
    (define l3 (resolve (make-promise) 'three))
    (define l-result (select (list l1 l2 l3) 0))
    (assert-true (eq? l1 (cdr (assoc 'promise l-result)))
     "select picks the first settled promise in list order")
    (assert-equal 'one (cdr (assoc 'value l-result))
     "the selected promise's outcome is reported")
    (define lr-result (select (list l2 l3) 0))
    (assert-true (eq? l2 (cdr (assoc 'promise lr-result)))
     "list order beats status")
    (assert-equal :rejected (cdr (assoc 'status lr-result))
     "the rejected result reports :rejected")
    (assert-true (eq? err (cdr (assoc 'error lr-result)))
     "the rejected result carries the error object")
    ;; wait-fn receives nil for an unbounded wait and can resolve a promise.
    (define external-p (make-promise))
    (define seen-budget 'unset)
    (define external-result
      (select (list external-p) nil
       (list
        (cons :wait-fn
         (lambda (ms) (set! seen-budget ms)
           (resolve external-p 'external))))))
    (assert-nil seen-budget "wait-fn received nil for an unbounded wait")
    (assert-equal 'external (cdr (assoc 'value external-result))
     "resolve from wait-fn satisfies select")
    ;; A promise settled during the final wait beats the timeout.
    (define late-p (make-promise))
    (set! fake-now 5000)
    (define late-result
      (select (list late-p) 25
       (list
        (cons :wait-fn
         (lambda (ms) (set! fake-now (+ fake-now ms))
           (resolve late-p 'late))))))
    (assert-equal 'late (cdr (assoc 'value late-result))
     "a settlement wins over an expired timeout")
    ;; Empty list with a timeout sleeps and times out.
    (set! waits nil)
    (set! fake-now 6000)
    (define empty-timeout
      (select '() 25 (list (cons :wait-fn (advancing-wait)))))
    (assert-equal 'timeout empty-timeout "empty select times out")
    (assert-equal 6025 fake-now "empty select waited the timeout")
    ;; select inside a then callback works.
    (define inner-ready (resolve (make-promise) 'ready))
    (define inner-seen nil)
    (then (resolve (make-promise) 1)
     (lambda (v)
       (set! inner-seen
        (cdr (assoc 'value (select (list inner-ready) 0))))))
    (assert-equal 'ready inner-seen "select works inside a callback"))
  (set! async::*clock* saved-clock))

;; ---------------------------------------------------------------------------
;; Event-loop interop: resolve from a tick handler, then callbacks run inline
;; ---------------------------------------------------------------------------
(require 'terminal)

(use-package 'terminal)

(define inbox (make-promise))

(define got nil)

(define resolved-once #f)

(then inbox (lambda (v) (set! got v)))

(define loop-result
  (event-loop
   (lambda (ev)
     (when (and (not resolved-once) (equal? (cdr (assoc 'type ev)) 'tick))
       (set! resolved-once #t)
       (resolve inbox 'event)
       'stop))
   (list (cons :probe nil) (cons :tty-p nil) (cons :tick-ms 0)
    (cons :wait-fn (lambda (timeout) 'timeout))
    (cons :read-byte-fn (lambda () nil))
    (cons :available-fn (lambda () nil)))))

(assert-nil loop-result "the interop loop stops cleanly")

(assert-equal 'event got "then callbacks run inline when the handler resolves")

;; ---------------------------------------------------------------------------
;; Docstrings
;; ---------------------------------------------------------------------------
(for-each
 (lambda (sym)
   (assert-true (string? (documentation sym))
    (format nil "async:~A has a docstring" sym)))
 '(async:make-promise
   async:promise?
   async:pending?
   async:settled?
   async:resolve
   async:reject
   async:then
   async:catch
   async:all
   async:any
   async:delay
   async:tick
   async:select
   async:drain))
