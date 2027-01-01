;; Evaluator machine (Stage 1) tests
;; Deep non-tail recursion is heap-bounded (was C-stack-bounded), tail calls
;; reuse the function boundary, condition/unwind frames live on the heap chain,
;; and macro-expansion contexts are restored after an escaping raise.
(fs:load "tests/test-helpers.lisp")

;; ===========================================
;; Deep non-tail recursion (heap frames)
;; ===========================================
(define (deep-add n) (if (= n 0) 0 (+ 1 (deep-add (- n 1)))))

(assert-equal 50000 (deep-add 50000)
 "deep non-tail recursion is heap-bounded")

(define (deep-even? n) (if (= n 0) #t (deep-odd? (- n 1))))

(define (deep-odd? n) (if (= n 0) #f (deep-even? (- n 1))))

(assert-true (deep-even? 20000) "deep non-tail mutual recursion (even)")
(assert-true (deep-odd? 20001) "deep non-tail mutual recursion (odd)")

;; ===========================================
;; Deep tail recursion through optional/rest calls
;; ===========================================
(define (tail-optional n &optional (acc 0))
  (if (= n 0) acc (tail-optional (- n 1) (+ acc n))))

(assert-equal 5000050000 (tail-optional 100000)
 "deep tail recursion with optional parameters")

(define (tail-rest n &rest seen) (if (= n 0) seen (tail-rest (- n 1) n)))

(assert-equal '(1) (tail-rest 2000)
 "tail calls bind the rest parameter from the final call's extra args")

(define (tail-cond-default n &optional (m (* n 2)))
  (cond ((= n 0) m) (else (tail-cond-default (- n 1)))))

;; At n = 0 the default evaluates to 0; the point is that the default ran on
;; every tail call without growing the stack.
(assert-equal 0 (tail-cond-default 50000)
 "optional defaults evaluate on the tail-call path")

;; ===========================================
;; Raise through a deep non-tail chain
;; ===========================================
(define (deep-raise n)
  (if (= n 0) (error "deep-boom") (+ 1 (deep-raise (- n 1)))))

(define raised nil)

(assert-equal 'caught
 (condition-case e (deep-raise 20000) (error (set! raised e) 'caught))
 "raise through deep non-tail frames is caught")
(assert-equal "deep-boom" (error-message raised) "deep raise preserves message")

(assert-true (member "deep-raise" (error-stack raised))
 "deep raise keeps the raising function in the stack trace")
(assert-true (<= (length (error-stack raised)) 20)
 "error-stack stays capped at 20 frames")

;; ===========================================
;; unwind-protect through a deep chain
;; ===========================================
(define cleanup-trail '())

(define (nest-unwind n)
  (if (= n 0)
    (error "deep-unwind")
    (unwind-protect (nest-unwind (- n 1))
      (set! cleanup-trail (cons n cleanup-trail)))))

(assert-equal 'caught
 (condition-case e (nest-unwind 200) (error 'caught))
 "deep unwind-protect propagates the error")
(assert-equal 200 (length cleanup-trail)
 "every nested unwind-protect cleanup ran once")

(define expected-trail
  (let loop ((i 1) (acc '())) (if (> i 200) acc (loop (+ i 1) (cons i acc)))))

(assert-equal expected-trail cleanup-trail
 "nested cleanups ran innermost to outermost")

;; A cleanup that raises replaces the pending error, and the replacement still
;; unwinds the remaining frames.
(define outer-cleanups 0)

(assert-equal 'cleanup-error
 (condition-case e
   (unwind-protect
     (unwind-protect (error "original") (signal 'cleanup-error "replacement"))
     (set! outer-cleanups (+ outer-cleanups 1)))
   (error (error-type e)))
 "a raising cleanup replaces the pending error")
(assert-equal 1 outer-cleanups
 "outer cleanup runs after an inner cleanup replaces the error")

;; A cleanup that catches its own error does not disturb the pending one.
(assert-equal "still-original"
 (condition-case e
   (unwind-protect (error "still-original")
     (condition-case inner (error "cleanup-internal") (error nil)))
   (error (error-message e)))
 "a cleanup's own caught error leaves the pending error intact")

;; ===========================================
;; Macro-expansion context restoration
;; ===========================================
(defmacro machine-boom-macro () (error "macro-boom"))

(assert-equal 'caught
 (condition-case e (machine-boom-macro) (error 'caught))
 "a macro body raise is catchable")

;; If the raise left a dangling MacroExpansion context behind, this ordinary
;; backquote (and the hygiene check below) would touch freed C-stack memory;
;; ASan catches that in the default build.
(assert-equal '(a 2 b) `(a ,(+ 1 1) b)
 "ordinary backquote works after a caught macro-expansion error")

(define (hyg-square x) (* x x))

(defmacro hyg-sq (v) `(hyg-square ,v))

(assert-equal 9 (hyg-sq 3) "macro hygiene still resolves after a macro error")
(assert-equal 4 (let ((hyg-square (lambda (x) (+ x 100)))) (hyg-sq 2))
 "template names still resolve at the definition environment")

(defmacro inner-boom () (error "inner-boom"))

(defmacro outer-catching (x)
  (condition-case e (inner-boom) (error nil))
  `(list ,x))

(assert-equal '(5) (outer-catching 5)
 "an outer expansion keeps working after catching an inner expansion error")
(assert-equal '(7)
 (let ((list (lambda (&rest xs) 'shadowed)))
   (outer-catching 7))
 "outer expansion hygiene survives a caught inner expansion error")

;; ===========================================
;; eval / apply machine jumps (no C island)
;; ===========================================
(assert-equal 5 (eval '(+ 2 3)) "eval builtin evaluates in the current machine")
(assert-equal 10 (apply + '(4 6))
 "apply builtin applies in the current machine")

(define (eval-in-handler)
  (condition-case e (error "x") (error (eval '(+ 20 22)))))

(assert-equal 42 (eval-in-handler) "eval works inside a condition handler")

(define (deep-apply n)
  (if (= n 0) 0 (+ 1 (apply (lambda (x) (deep-apply x)) (list (- n 1))))))

(assert-equal 200 (deep-apply 200) "deep apply at depth 200")

;; ===========================================
;; Corner semantics preserved
;; ===========================================
(assert-nil (case 'a ((a)) (else 'no))
 "case matched clause with empty body returns nil")

(assert-equal 5 (cond (5) (else 6))
 "cond clause with empty body returns the test value")

(assert-nil (cond (#f 1))
 "cond with no matching clause returns nil")

;; do never propagates tail position: the result expression still evaluates
;; and returns through the loop.
(assert-equal 10 (do ((i 0 (+ i 1))) ((= i 10) i))
 "do result expression returns through the loop")
