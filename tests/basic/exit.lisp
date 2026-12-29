;; exit unwinds to the host instead of killing the process: unwind-protect
;; cleanups run, condition-case cannot catch it, and the CLI leaves with the
;; exit code. The C-side proofs (code value, cleanup order, reusability) are
;; in tests/test_modules.c; here we check the CLI plumbing end to end.
(fs:load "tests/test-helpers.lisp")

(define tmp (fs:make-temp-file "ditty-exit-test"))

(define cleaned nil)

(unwind-protect
  (progn
    ;; An exit is not a condition: the catch-all must not intercept it.
    (condition-case e (progn (assert-true #t "reached the exit form") (exit 0))
      (error (error "condition-case caught an exit")))
    ;; If exit ever returned instead of unwinding, this would fail the test.
    (error "exit returned instead of unwinding"))
  (set! cleaned #t)
  (when (fs:exists? tmp) (fs:delete tmp)))

;; Unreachable: the exit above unwound past everything to the host.
(error "code after exit ran")
