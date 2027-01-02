;; Fibers, await, spawn/join, cancel, run and with-timeout (Stage 2).
;; The §5 app below runs on promise-returning shims as a pure-control-flow
;; regression; real I/O with the async-io wrappers and the scheduler's wait
;; provider is covered in tests/test_async_io.c.
(fs:load "tests/test-helpers.lisp")

(require 'async)

(use-package 'async)

;; A pre-made error object used where identity matters.
(define fiber-err (condition-case e (signal 'simple-error "boom") (error e)))

;; ---------------------------------------------------------------------------
;; await: settled promises work anywhere; pending needs a fiber
;; ---------------------------------------------------------------------------
(assert-equal 42 (await (resolve (make-promise) 42))
 "await fulfilled returns the value")

(define caught-await-err
  (condition-case e (await (reject (make-promise) fiber-err)) (error e)))

(assert-true (eq? caught-await-err fiber-err)
 "await re-raises the exact rejected error object")

(assert-equal 'type-error (condition-case e (await 7) (error (error-type e)))
 "await of a non-promise signals type-error")

(define outside-pending (make-promise))

(assert-equal 'program-error
 (condition-case e (await outside-pending) (error (error-type e)))
 "await pending outside a fiber signals program-error")
(assert-equal "async:await: no running fiber"
 (condition-case e (await outside-pending) (program-error (error-message e)))
 "await pending outside a fiber names the missing fiber")

;; A settled promise still works inside a macro expansion island.
(defmacro fiber-settled-m () (await (resolve (make-promise) '(+ 1 2))))

(assert-equal 3 (run (lambda () (fiber-settled-m)))
 "await on a settled promise works inside a macro expansion island")

;; A pending await inside a macro expansion names the C island boundary.
(defmacro fiber-barrier-m () (await (make-promise)))

(assert-equal "async:await: cannot suspend across C boundary 'fiber-barrier-m'"
 (run
  (lambda ()
    (condition-case e (fiber-barrier-m) (program-error (error-message e)))))
 "await pending across a macro expansion island names the island")

;; ---------------------------------------------------------------------------
;; spawn / join / drain
;; ---------------------------------------------------------------------------
(define spawn-log nil)

(define f0 (spawn (lambda () (set! spawn-log (cons 'started spawn-log)) 7)))

(assert-true (fiber? f0) "spawn returns a fiber")

(assert-false (fiber? 3) "a number is not a fiber")
(assert-false (fiber? (make-promise)) "a promise is not a fiber")

(assert-equal :new (fiber-state f0) "a fresh fiber is :new")

(assert-nil spawn-log "spawn does not start the thunk before a scheduler turn")

(drain)

(assert-equal '(started) spawn-log "drain runs the queued start job")
(assert-equal :fulfilled (fiber-state f0) "a completed fiber is :fulfilled")
(assert-equal 7 (join f0) "join returns the fiber value")
(assert-equal 7 (join f0) "join is repeatable")
(assert-equal 'type-error (condition-case e (spawn 42) (error (error-type e)))
 "spawn requires a function")
(assert-equal 'type-error (condition-case e (join 42) (error (error-type e)))
 "join requires a fiber")
(assert-equal 'type-error (condition-case e (cancel 42) (error (error-type e)))
 "cancel requires a fiber")
(assert-equal 'type-error
 (condition-case e (fiber-state 42) (error (error-type e)))
 "fiber-state requires a fiber")

(defmacro fiber-not-a-function () 1)

(assert-equal 'type-error
 (condition-case e (spawn fiber-not-a-function) (error (error-type e)))
 "spawn rejects a macro as a thunk")

;; ---------------------------------------------------------------------------
;; run / await suspension / join
;; ---------------------------------------------------------------------------
(assert-equal 3 (run (lambda () 3)) "run returns the root fiber value")
(assert-equal '(1 2)
 (run
  (lambda ()
    (let ((a (spawn (lambda () 1)))
          (b (spawn (lambda () 2))))
      (list (join a) (join b)))))
 "join two child fibers in order")
(assert-equal 8
 (run
  (lambda ()
    (let ((p (make-promise)))
      (spawn (lambda () (resolve p 7)))
      (+ 1 (await p)))))
 "await suspends until a child resolves the promise")

(define (fiber-await-each n)
  (if (= n 0)
    nil
    (let ((p (make-promise)))
      (spawn (lambda () (resolve p n)))
      (cons (await p) (fiber-await-each (- n 1))))))

(assert-equal '(3 2 1) (run (lambda () (fiber-await-each 3)))
 "nested awaits suspend and resume repeatedly")
(assert-equal "root-boom"
 (condition-case e (run (lambda () (error "root-boom")))
   (simple-error (error-message e)))
 "run re-raises the root error")
(assert-equal "child-boom"
 (condition-case e
   (run
    (lambda () (let ((f (spawn (lambda () (error "child-boom")))))
                 (join f))))
   (simple-error (error-message e)))
 "join re-raises a child fiber's error")
(assert-equal 'handler-value
 (run
  (lambda ()
    (let ((p (make-promise)))
      (spawn (lambda () (resolve p 'handler-value)))
      (condition-case e (error "x")
        (error (await p))))))
 "await works inside a condition-case handler")
(assert-equal 'body-value
 (run
  (lambda ()
    (let ((p (make-promise))
          (log nil))
      (spawn (lambda () (resolve p 'cleaned)))
      (let ((v (unwind-protect 'body-value (set! log (cons (await p) log)))))
        (set! log (cons v log))
        (car log)))))
 "await works inside an unwind-protect cleanup")
(assert-equal '(a 5)
 (run
  (lambda ()
    (let ((p (make-promise)))
      (spawn (lambda () (resolve p 5)))
      `(a ,(await p)))))
 "await works inside a quasiquote unquote")
(assert-equal '(0 1 2)
 (run
  (lambda ()
    (let ((acc nil))
      (do ((i 0 (+ i 1))) ((= i 3) (reverse acc))
        (let ((p (make-promise)))
          (spawn (lambda () (resolve p i)))
          (set! acc (cons (await p) acc)))))))
 "await works inside a do loop body")

;; ---------------------------------------------------------------------------
;; cancel
;; ---------------------------------------------------------------------------
(define new-cancel-ran #f)

(define cancel-new-fiber (spawn (lambda () (set! new-cancel-ran #t) 'done)))

(cancel cancel-new-fiber)

(assert-equal :rejected (fiber-state cancel-new-fiber)
 "cancel makes a :new fiber :rejected without running it")

(assert-false new-cancel-ran "cancelled :new thunk never runs")

(drain)

(assert-false new-cancel-ran "the queued start job is a no-op after cancel")

(assert-equal 'cancel-error
 (condition-case e (join cancel-new-fiber) (cancel-error (error-type e)))
 "joining a cancelled :new fiber re-raises cancel-error")
(assert-equal '((cleanup) :rejected)
 (run
  (lambda ()
    (let ((log nil))
      (let ((f
             (spawn
              (lambda ()
                (unwind-protect (await (make-promise))
                  (set! log (cons 'cleanup log)))))))
        (await (delay 1))
        (cancel f)
        (list log (fiber-state f))))))
 "cancel resumes a parked fiber with cancel-error and runs unwind-protect")
(assert-equal 'caught
 (run
  (lambda ()
    (let ((f
           (spawn
            (lambda ()
              (condition-case e (progn (await (make-promise)) 'no)
                (cancel-error 'caught))))))
      (await (delay 1))
      (cancel f)
      (join f))))
 "a fiber can catch cancel-error and fulfill")
(assert-equal 'again
 (run
  (lambda ()
    (let ((f
           (spawn
            (lambda ()
              (condition-case e (await (make-promise))
                (cancel-error
                 (condition-case e2 (await (make-promise))
                   (cancel-error 'again))))))))
      (await (delay 1))
      (cancel f)
      (join f))))
 "cancellation is sticky: a later await raises without suspending")
(assert-equal '(a-clean :rejected)
 (run
  (lambda ()
    (let ((p (make-promise))
          (log nil))
      (let ((f
             (spawn
              (lambda ()
                (unwind-protect (await p) (set! log (cons 'a-clean log)))))))
        (await (delay 1))
        (cancel f)
        (resolve p 'late)
        (drain)
        (list (car log) (fiber-state f))))))
 "a late resolution after cancel does not re-run or resume the fiber")
(assert-equal 'self-cancelled
 (run
  (lambda ()
    (let ((holder (list nil)))
      (let ((f
             (spawn
              (lambda () (cancel (car holder))
                (condition-case e (await (make-promise))
                  (cancel-error 'self-cancelled))))))
        (set-car! holder f)
        (await (delay 1))
        (join f)))))
 "cancelling the running fiber arms its next await")

(define done-fiber (spawn (lambda () 1)))

(drain)

(cancel done-fiber)
(cancel done-fiber)

(assert-equal :fulfilled (fiber-state done-fiber)
 "cancel on a done fiber is a no-op")
(assert-equal 1 (join done-fiber) "a done fiber stays joinable after cancel")

;; ---------------------------------------------------------------------------
;; with-timeout
;; ---------------------------------------------------------------------------
(assert-equal 3 (run (lambda () (with-timeout 50 (+ 1 2))))
 "with-timeout returns the body value when it finishes in time")
(assert-equal 3 (run (lambda () (with-timeout nil (+ 1 2))))
 "with-timeout with nil timeout runs the body directly")
(assert-equal "work-boom"
 (condition-case e (run (lambda () (with-timeout 50 (error "work-boom"))))
   (simple-error (error-message e)))
 "with-timeout re-raises the body error when it fails in time")

(define timeout-closed nil)

(assert-equal 'timeout-error
 (condition-case e
   (run
    (lambda ()
      (with-timeout 5
       (unwind-protect (progn (await (delay 1)) (await (make-promise)))
         (set! timeout-closed (cons 'closed timeout-closed))))))
   (timeout-error (error-type e)))
 "with-timeout cancels the body and signals timeout-error")
(assert-equal '(closed) timeout-closed
 "timeout cancellation runs the body cleanup")
(assert-equal 'program-error
 (condition-case e (with-timeout 10 1) (error (error-type e)))
 "with-timeout requires a fiber when a timeout is given")
(assert-equal 'type-error
 (condition-case e (with-timeout -1 1) (error (error-type e)))
 "with-timeout rejects a negative timeout")

;; ---------------------------------------------------------------------------
;; run: timers, fake clock, deadlock, nesting
;; ---------------------------------------------------------------------------
(define saved-clock async::*clock*)

(define fake-now 1000)

(set! async::*clock* (lambda () fake-now))

(define fake-waits nil)

(define (advancing-wait)
  (lambda (ms) (set! fake-waits (append fake-waits (list ms)))
    (when (not (null? ms)) (set! fake-now (+ fake-now ms)))))

(unwind-protect
  (progn (set! fake-now 1000) (set! fake-waits nil)
    (assert-equal '(done child-start)
     (run
      (lambda ()
        (let ((log nil))
          (spawn (lambda () (set! log 'child-start)))
          (await (delay 40))
          (list 'done log)))
      (list (cons :wait-fn (advancing-wait))))
     "run ticks timers and waits through :wait-fn")
    (assert-equal 1040 fake-now "run advanced fake time by the timer delay")
    (assert-equal '(40) fake-waits "run passed the timer budget to :wait-fn"))
  (set! async::*clock* saved-clock))

(assert-equal 'program-error
 (condition-case e (run (lambda () (await (make-promise))))
   (program-error (error-type e)))
 "run reports a deadlock when no job or timer can wake the root")
(assert-equal 'program-error
 (run
  (lambda ()
    (condition-case e (run (lambda () 1))
      (program-error (error-type e)))))
 "run rejects nested run inside a fiber")

(define callback-run-error
  (cdr
   (assoc 'error
    (select
     (list
      (then (resolve (make-promise) 1)
       (lambda (v) (run (lambda () 2)))))
     0))))

(assert-equal 'program-error (error-type callback-run-error)
 "run rejects being called inside a promise callback")
(assert-equal 'type-error (condition-case e (run 42) (error (error-type e)))
 "run requires a function")

;; ---------------------------------------------------------------------------
;; await through native apply/eval and list iteration
;; ---------------------------------------------------------------------------
(assert-equal '(11 12 13)
 (run
  (lambda ()
    (let ((p (make-promise)))
      (spawn (lambda () (resolve p 10)))
      (map (lambda (x) (+ x (await p))) '(1 2 3)))))
 "await works inside map")
(assert-equal '(2 3)
 (let ((log nil))
   (run
    (lambda ()
      (let ((p (make-promise)))
        (spawn (lambda () (resolve p 1)))
        (for-each (lambda (x) (set! log (cons (+ x (await p)) log))) '(1 2))
        (reverse log)))))
 "await works inside for-each")
(assert-equal '(2 3)
 (run
  (lambda ()
    (let ((p (make-promise)))
      (spawn (lambda () (resolve p 2)))
      (filter (lambda (x) (>= x (await p))) '(1 2 3)))))
 "await works inside filter")
(assert-equal 15
 (run
  (lambda ()
    (let ((p (make-promise)))
      (spawn (lambda () (resolve p 5)))
      (apply (lambda (x) (+ x (await p))) '(10)))))
 "await works through apply")
(assert-equal 3
 (run
  (lambda ()
    (let ((p (make-promise)))
      (spawn (lambda () (resolve p 2)))
      (eval (list '+ 1 (list 'await p))))))
 "await works through eval")

;; Native builtins preserve callback env, messages and error timing.
(define parity-x 100)

(assert-equal '(42) (let ((parity-x 41)) (map eval '((+ parity-x 1))))
 "map passes the call-site env to a builtin callback")
(assert-equal 42 (let ((parity-x 41)) (apply eval '((+ parity-x 1))))
 "apply passes the call-site env to a builtin callback")
(assert-equal "map requires a function as first argument"
 (condition-case e (mapcar 42 '(1)) (type-error (error-message e)))
 "mapcar keeps map's validation message")

(define improper-log nil)

(assert-equal "map requires a list"
 (condition-case e
   (map (lambda (x) (set! improper-log (cons x improper-log)) x) (cons 1 2))
   (type-error (error-message e)))
 "map checks the list tail after the preceding callback, like before")
(assert-equal '(1) improper-log
 "map ran the first callback before the list error")

;; ---------------------------------------------------------------------------
;; The §5 fiber app control flow on promise-returning I/O shims
;; ---------------------------------------------------------------------------
(define app-closed nil)

(define (fake-fetch url chunks fail?)
  (condition-case err
    (progn (await (delay 1)) ; fake open latency
      (unwind-protect
        (do ((i 0 (+ i 1))
             (n 0 (+ n 1)))
          ((= i chunks) (list url 'ok n))
          (if fail? (signal 'network-error "net down"))
          (await (delay 1))) ; fake read latency
        (set! app-closed (cons url app-closed))))
    (network-error (list url 'failed (error-message err)))))

(define (fake-fetch-slow url)
  (condition-case err
    (unwind-protect (progn (await (delay 1)) (await (make-promise)))
      (set! app-closed (cons url app-closed)))
    (network-error (list url 'failed (error-message err)))))

(set! app-closed nil)

(assert-equal '(("http://a" ok 2) ("http://b" ok 1))
 (run
  (lambda ()
    (let ((f1 (spawn (lambda () (fake-fetch "http://a" 2 #f))))
          (f2 (spawn (lambda () (fake-fetch "http://b" 1 #f)))))
      (with-timeout 500 (list (join f1) (join f2))))))
 "the §5 fiber app fetches two URLs concurrently")

(assert-true (member "http://a" app-closed) "fiber app closed the first handle")
(assert-true (member "http://b" app-closed)
 "fiber app closed the second handle")

(assert-equal '("http://bad" failed "net down")
 (run
  (lambda ()
    (let ((f (spawn (lambda () (fake-fetch "http://bad" 1 #t)))))
      (join f))))
 "the §5 fiber app reports a per-URL failure")

(set! app-closed nil)

(assert-equal 'timeout-error
 (condition-case e
   (run (lambda () (with-timeout 5 (fake-fetch-slow "http://slow"))))
   (timeout-error (error-type e)))
 "the §5 fiber app times out a slow fetch")
(assert-equal '("http://slow") app-closed
 "timeout cancels the slow fetch and runs its unwind-protect cleanup")

;; ---------------------------------------------------------------------------
;; Exported docs
;; ---------------------------------------------------------------------------
(assert-true (string? (documentation 'await)) "await has a docstring")
(assert-true (string? (documentation 'spawn)) "spawn has a docstring")
(assert-true (string? (documentation 'join)) "join has a docstring")
(assert-true (string? (documentation 'cancel)) "cancel has a docstring")
(assert-true (string? (documentation 'run)) "run has a docstring")
(assert-true (string? (documentation 'with-timeout))
 "with-timeout has a docstring")
(assert-true (string? (documentation 'fiber?)) "fiber? has a docstring")
(assert-true (string? (documentation 'fiber-state))
 "fiber-state has a docstring")
