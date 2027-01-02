;; Async I/O library: offline behavior of await over handles/timeouts,
;; scheduler seams, wrapper validation delegation and deterministic wrapper
;; cases. Loopback I/O, fake-handle scheduling and interrupts live in
;; tests/test_async_io.c; the piped stdin test is regression/async_tty_pipe.sh.
(fs:load "tests/test-helpers.lisp")

(require 'async)
(require 'async-io)

(use-package 'async)
(use-package 'async-io)

;; ---------------------------------------------------------------------------
;; Packaging, exports and docs
;; ---------------------------------------------------------------------------
(assert-true (provided? 'async) "async is provided")
(assert-true (provided? 'async-io) "async-io is provided")

(define exports (package-exports 'async-io))

(assert-equal 10 (length exports) "async-io exports exactly ten wrappers")

(assert-true (memq 'http-request exports) "http-request is exported")
(assert-true (memq 'http-response exports) "http-response is exported")
(assert-true (memq 'http-read exports) "http-read is exported")
(assert-true (memq 'net-connect exports) "net-connect is exported")
(assert-true (memq 'net-read exports) "net-read is exported")
(assert-true (memq 'net-read-line exports) "net-read-line is exported")
(assert-true (memq 'net-start-tls exports) "net-start-tls is exported")
(assert-true (memq 'net-write exports) "net-write is exported")
(assert-true (memq 'tty-read-byte exports) "tty-read-byte is exported")
(assert-true (memq 'tty-wait-resize exports) "tty-wait-resize is exported")

(for-each
 (lambda (name)
   (assert-true (string? (documentation name))
    (format nil "~A has a docstring" name)))
 '(http-request http-response http-read net-connect net-read net-read-line
   net-start-tls net-write tty-read-byte tty-wait-resize))

(assert-true (bound? 'net:step) "net:step is bound")
(assert-true (string? (documentation 'net:step)) "net:step has a docstring")
(assert-true (bound? 'net:write-step) "net:write-step is bound")
(assert-true (string? (documentation 'net:write-step))
 "net:write-step has a docstring")
(assert-true (bound? 'http:step) "http:step is bound")
(assert-true (string? (documentation 'http:step))
 "http:step has a docstring")

;; ---------------------------------------------------------------------------
;; await: promise matrix
;; ---------------------------------------------------------------------------
(define promise-err (condition-case e (signal 'simple-error "boom") (error e)))

(assert-equal 42 (await (resolve (make-promise) 42) 0)
 "await fulfilled with timeout 0 returns the value")
(assert-equal 42 (await (resolve (make-promise) 42) 25)
 "await fulfilled with positive timeout returns the value")
(assert-equal 'promise-err-value
 (condition-case e
   (progn (await (reject (make-promise) promise-err) 0) 'no-error)
   (error (if (eq? e promise-err) 'promise-err-value 'wrong-error)))
 "await rejected with timeout 0 re-raises the exact error object")
(assert-equal 'promise-err-value
 (condition-case e
   (progn (await (reject (make-promise) promise-err) 25) 'no-error)
   (error (if (eq? e promise-err) 'promise-err-value 'wrong-error)))
 "await rejected with positive timeout re-raises the exact error object")
(assert-equal "async:await: expected a promise or waitable handle"
 (condition-case e (await 7) (type-error (error-message e)))
 "await of a non-promise, non-handle names the expected types")
(assert-equal "async:await: timeout must be nil or a non-negative integer"
 (condition-case e (await (make-promise) "x") (type-error (error-message e)))
 "await rejects a non-integer timeout")
(assert-equal "async:await: timeout must be nil or a non-negative integer"
 (condition-case e (await (make-promise) -1) (type-error (error-message e)))
 "await rejects a negative timeout")
(assert-equal 'timeout (await (make-promise) 0)
 "await pending with timeout 0 returns timeout outside a fiber")

(define saved-clock async::*clock*)

(define fake-now 1000)

(define fake-waits nil)

(define early-err (condition-case e (signal 'simple-error "early") (error e)))

(unwind-protect
  (progn (set! async::*clock* (lambda () fake-now)) (set! fake-now 1000)
    (set! fake-waits nil)
    (assert-equal 'timeout
     (run
      (lambda () (await (make-promise) 20))
      (list
       (cons :wait-fn
        (lambda (ms) (set! fake-waits (append fake-waits (list ms)))
          (when (and (not (null? ms)) (> ms 0)) (set! fake-now (+ fake-now ms)))))))
     "await pending with positive timeout expires through the fake clock")
    (assert-equal 1020 fake-now "await timeout advanced fake time by 20 ms")
    ;; A child rejecting before the timeout re-raises the exact error.
    (assert-equal 'early-err
     (condition-case e
       (run
        (lambda ()
          (let ((p (make-promise)))
            (spawn (lambda () (reject p early-err)))
            (await p 50))))
       (error (if (eq? e early-err) 'early-err 'wrong-error)))
     "a rejection before the timeout re-raises the exact error")
    (assert-equal '(20) fake-waits
     "only the expired await timer waited on the fake clock"))
  (set! async::*clock* saved-clock))

;; ---------------------------------------------------------------------------
;; await: handle basics (network-free handles)
;; ---------------------------------------------------------------------------
;; A fresh async connect is a "step due" handle (its wait_ms() is 0): it is
;; immediately ready for await even outside a fiber. Creating it does no
;; network I/O (async net:connect only resolves the literal address and
;; returns before dialing).
(define fresh-h (net:connect "127.0.0.1" 1 :async #t :timeout 0))

(assert-true (net:connection? fresh-h) "async connect returns a handle")
(assert-true (eq? fresh-h (await fresh-h))
 "await of a fresh step-due handle returns it immediately outside a fiber")
(assert-true (eq? fresh-h (await fresh-h 0))
 "await of a fresh step-due handle with timeout 0 returns it")

(net:close fresh-h)

;; A cancelled async connect is a ready (terminal) open handle.
(define canceled-h (net:connect "127.0.0.1" 1 :async #t :timeout 0))

(assert-nil (net:cancel canceled-h) "cancel latches the handle")

(assert-true (eq? canceled-h (await canceled-h))
 "await of a ready handle returns the handle immediately outside a fiber")
(assert-true (eq? canceled-h (await canceled-h 0))
 "await of a ready handle with timeout 0 returns the handle")

(assert-equal ':cancelled
 (condition-case e (net:step canceled-h) (network-error (error-data e)))
 "the next operation after a ready handle await reports the latched error")

;; A closed handle is ready for await anywhere, and the next operation raises
;; the module's exact :closed error.
(define closed-h (net:connect "127.0.0.1" 1 :async #t :timeout 0))

(net:close closed-h)

(assert-true (eq? closed-h (await closed-h))
 "await of a closed handle returns it immediately")
(assert-true (eq? closed-h (await closed-h 0))
 "await of a closed handle with timeout 0 returns it immediately")

(assert-equal ':closed
 (condition-case e (net:step closed-h) (network-error (error-data e)))
 "the next operation on a closed handle signals :closed")

;; A ready/closed handle await works inside a macro-expansion C island.
(defmacro await-handle-island-m () (await closed-h))

(assert-true (eq? closed-h (run (lambda () (await-handle-island-m))))
 "await of a closed handle works inside a macro expansion island")

(define open-island-h (net:connect "127.0.0.1" 1 :async #t :timeout 0))

(net:cancel open-island-h)

(defmacro await-open-island-m () (await open-island-h))

(assert-true (eq? open-island-h (run (lambda () (await-open-island-m))))
 "await of a ready handle works inside a macro expansion island")

(assert-equal 0 (length async::*ops*)
 "no handle await left a wait record behind")

;; ---------------------------------------------------------------------------
;; run seams: poll-fn validation, timer-only fake clock, deadlock, nesting
;; ---------------------------------------------------------------------------
(assert-equal "async:run: :poll-fn must be a function"
 (condition-case e (run (lambda () 1) (list (cons :poll-fn 42)))
   (type-error (error-message e)))
 "run validates :poll-fn")

(define poll-called #f)

(define timer-result nil)

(unwind-protect
  (progn (set! async::*clock* (lambda () fake-now)) (set! fake-now 1000)
    (set! fake-waits nil)
    (set! poll-called #f)
    (set! timer-result
     (run
      (lambda ()
        (let ((log nil))
          (spawn (lambda () (set! log 'child-start)))
          (await (delay 40))
          (list 'done log)))
      (list
       (cons :wait-fn
        (lambda (ms) (set! fake-waits (append fake-waits (list ms)))
          (when (not (null? ms)) (set! fake-now (+ fake-now ms)))))
       ;; :poll-fn must not be called when no waits are pending.
       (cons :poll-fn (lambda (handles ms) (set! poll-called #t) nil)))))
    (assert-equal '(done child-start) timer-result
     "timer-only run keeps its Stage 2 behavior with :poll-fn present")
    (assert-false poll-called
     ":poll-fn is only consulted when waits are pending")
    (assert-equal 1040 fake-now
     "timer-only run advanced fake time by the timer delay")
    (assert-equal '(40) fake-waits
     "timer-only run passed the timer budget to :wait-fn"))
  (set! async::*clock* saved-clock))

(assert-equal "async:run: deadlock: no queued jobs or pending timers"
 (condition-case e (run (lambda () (await (make-promise))))
   (program-error (error-message e)))
 "run reports the unchanged deadlock message")
(assert-equal "async:run: cannot run inside a fiber or callback"
 (run
  (lambda ()
    (condition-case e (run (lambda () 1))
      (program-error (error-message e)))))
 "run keeps rejecting nested use")

;; ---------------------------------------------------------------------------
;; Wrapper validation delegation: exact blocking-builtin type and message
;; ---------------------------------------------------------------------------
(define (error-details thunk)
  (condition-case e (progn (thunk) 'no-error)
    (error (list (error-type e) (error-message e)))))

(define valid-stream (http:open "http://127.0.0.1:1/"))

(define bad-max-conn (net:connect "127.0.0.1" 1 :async #t :timeout 0))

(define validation-pairs
  (list
   (list "http-request no args" (lambda () (http:request))
    (lambda () (async-io:http-request)))
   (list "http-request non-string url" (lambda () (http:request 42))
    (lambda () (async-io:http-request 42)))
   (list "http-request unknown keyword"
    (lambda () (http:request "http://127.0.0.1:1/" :bogus 1))
    (lambda () (async-io:http-request "http://127.0.0.1:1/" :bogus 1)))
   (list "http-request bad timeout"
    (lambda () (http:request "http://127.0.0.1:1/" :timeout -1))
    (lambda () (async-io:http-request "http://127.0.0.1:1/" :timeout -1)))
   (list "http-request missing value"
    (lambda () (http:request "http://127.0.0.1:1/" :timeout))
    (lambda () (async-io:http-request "http://127.0.0.1:1/" :timeout)))
   (list "http-request bad body"
    (lambda () (http:request "http://127.0.0.1:1/" :body 42))
    (lambda () (async-io:http-request "http://127.0.0.1:1/" :body 42)))
   (list "http-request bad headers"
    (lambda () (http:request "http://127.0.0.1:1/" :headers 42))
    (lambda () (async-io:http-request "http://127.0.0.1:1/" :headers 42)))
   (list "http-request bad output"
    (lambda () (http:request "http://127.0.0.1:1/" :output 42))
    (lambda () (async-io:http-request "http://127.0.0.1:1/" :output 42)))
   (list "http-request invalid URL" (lambda () (http:request "not-a-url"))
    (lambda () (async-io:http-request "not-a-url")))
   (list "http-request invalid method"
    (lambda () (http:request "http://127.0.0.1:1/" :method "BAD METHOD"))
    (lambda ()
      (async-io:http-request "http://127.0.0.1:1/"
       :method "BAD METHOD")))
   (list "http-request zero max-body"
    (lambda () (http:request "http://127.0.0.1:1/" :max-body 0))
    (lambda () (async-io:http-request "http://127.0.0.1:1/" :max-body 0)))
   (list "http-read non-stream" (lambda () (http:read 42))
    (lambda () (async-io:http-read 42)))
   (list "http-response non-stream" (lambda () (http:response 42))
    (lambda () (async-io:http-response 42)))
   (list "http-read bad timeout"
    (lambda () (http:read valid-stream :timeout "x"))
    (lambda () (async-io:http-read valid-stream :timeout "x")))
   (list "http-read unknown keyword"
    (lambda () (http:read valid-stream :bogus 1))
    (lambda () (async-io:http-read valid-stream :bogus 1)))
   (list "http-read missing value"
    (lambda () (http:read valid-stream :timeout))
    (lambda () (async-io:http-read valid-stream :timeout)))
   (list "net-read non-connection" (lambda () (net:read 42))
    (lambda () (async-io:net-read 42)))
   (list "net-read-line non-connection" (lambda () (net:read-line 42))
    (lambda () (async-io:net-read-line 42)))
   (list "net-connect missing port"
    (lambda () (net:connect "127.0.0.1"))
    (lambda () (async-io:net-connect "127.0.0.1")))
   (list "net-connect bad host" (lambda () (net:connect 1 2))
    (lambda () (async-io:net-connect 1 2)))
   (list "net-connect unknown keyword"
    (lambda () (net:connect "127.0.0.1" 1 :bogus 1))
    (lambda () (async-io:net-connect "127.0.0.1" 1 :bogus 1)))
   (list "net-connect negative timeout"
    (lambda () (net:connect "127.0.0.1" 1 :timeout -1))
    (lambda () (async-io:net-connect "127.0.0.1" 1 :timeout -1)))
   (list "net-start-tls non-connection" (lambda () (net:start-tls 42))
    (lambda () (async-io:net-start-tls 42)))
   (list "net-connect missing value"
    (lambda () (net:connect "127.0.0.1" 1 :timeout))
    (lambda () (async-io:net-connect "127.0.0.1" 1 :timeout)))
   (list "net-read bad max"
    (lambda () (net:read bad-max-conn :max 0))
    (lambda () (async-io:net-read bad-max-conn :max 0)))
   (list "net-write no args"
    (lambda () (net:write))
    (lambda () (async-io:net-write)))
   (list "net-write non-connection"
    (lambda () (net:write 42))
    (lambda () (async-io:net-write 42)))
   (list "net-write non-connection data"
    (lambda () (net:write 42 "x"))
    (lambda () (async-io:net-write 42 "x")))
   (list "net-write missing data"
    (lambda () (net:write bad-max-conn))
    (lambda () (async-io:net-write bad-max-conn)))
   (list "net-write bad data"
    (lambda () (net:write bad-max-conn 42))
    (lambda () (async-io:net-write bad-max-conn 42)))
   (list "net-write unknown keyword"
    (lambda () (net:write bad-max-conn "x" :bogus 1))
    (lambda () (async-io:net-write bad-max-conn "x" :bogus 1)))
   (list "net-write missing value"
    (lambda () (net:write bad-max-conn "x" :timeout))
    (lambda () (async-io:net-write bad-max-conn "x" :timeout)))
   (list "net-write negative timeout"
    (lambda () (net:write bad-max-conn "x" :timeout -1))
    (lambda () (async-io:net-write bad-max-conn "x" :timeout -1)))))

(let ((bad nil))
  (for-each
   (lambda (row)
     (let ((expected (error-details (car (cdr row))))
           (actual (error-details (car (cdr (cdr row))))))
       (assert-false (eq? expected 'no-error)
        (format nil "~A blocking call raises" (car row)))
       (unless (equal? expected actual)
         (set! bad (cons (list (car row) expected actual) bad)))))
   validation-pairs)
  (assert-true (null? bad)
   "wrappers delegate validation with the blocking builtin's exact error"))

(http:close valid-stream)

(net:close bad-max-conn)

;; ---------------------------------------------------------------------------
;; Deterministic network-free wrapper cases
;; ---------------------------------------------------------------------------
(assert-equal ':socket
 (condition-case e (async-io:net-connect "127.0.0.1" 1 :public-only #t)
   (network-error (error-data e)))
 "async-io:net-connect rejects non-public addresses with :socket")
(assert-equal ':socket
 (condition-case e
   (async-io:net-connect "127.0.0.1" 1 :public-only #t :timeout 0)
   (network-error (error-data e)))
 "async-io:net-connect :timeout 0 uses the synchronous one-step path")

(define closed-stream (http:open "http://127.0.0.1:1/"))

(http:close closed-stream)

(assert-equal ':closed
 (condition-case e (async-io:http-read closed-stream)
   (network-error (error-data e)))
 "async-io:http-read on a closed stream signals :closed")
(assert-equal ':closed
 (condition-case e (async-io:http-response closed-stream)
   (network-error (error-data e)))
 "async-io:http-response on a closed stream signals :closed")

(define closed-write-conn (net:connect "127.0.0.1" 1 :async #t :timeout 0))

(net:close closed-write-conn)

(assert-equal ':closed
 (condition-case e (async-io:net-write closed-write-conn "x")
   (network-error (error-data e)))
 "async-io:net-write on a closed handle signals :closed")
(assert-equal "net:write: connection is closed"
 (condition-case e (async-io:net-write closed-write-conn "x")
   (network-error (error-message e)))
 "async-io:net-write delegates the closed-handle message to C")

(define tombstone-conn (net:connect "127.0.0.1" 1 :async #t :timeout 0))

(net:cancel tombstone-conn)

(assert-equal :cancelled
 (condition-case e (run (lambda () (async-io:net-write tombstone-conn "x")))
   (network-error (error-data e)))
 "async-io:net-write raises a latched connect/cancel error")

(assert-true (%handle-open? tombstone-conn)
 "async-io:net-write keeps a cancelled tombstone open")

(net:close tombstone-conn)

(assert-equal 0 (length async::*ops*)
 "no waits are left after the deterministic wrapper cases")

;; ---------------------------------------------------------------------------
;; Terminal waits with a synthetic poll-fn
;; ---------------------------------------------------------------------------
;; Clear any initial resize notification so tty-wait-resize actually waits.
(tty:resized?)

(define resize-poll-saw nil)

(assert-equal #t
 (run
  (lambda () (tty-wait-resize))
  (list
   (cons :poll-fn
    (lambda (handles ms) (set! resize-poll-saw (list handles ms))
      'resize))))
 "tty-wait-resize returns #t after a synthetic resize event")

(assert-true (null? (car resize-poll-saw))
 "the scheduler passed no handles for a terminal-only wait")
(assert-true (null? (cadr resize-poll-saw))
 "the terminal-only wait had no deadline budget")
(assert-true (null? async::*ops*)
 "the terminal wait record is gone after the run")

;; ---------------------------------------------------------------------------
;; Exported docs (async additions)
;; ---------------------------------------------------------------------------
(assert-true (string? (documentation 'await)) "await has a docstring")
(assert-true (string? (documentation 'run)) "run has a docstring")
