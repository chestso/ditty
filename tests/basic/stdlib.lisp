;; Standard-library conveniences: begin, newline, for-each, flush-output.
(fs:load "tests/test-helpers.lisp")

;; begin - alias for progn (Scheme/CL spelling)
(assert-equal 3 (begin 1 2 3) "begin returns the last value")
(assert-nil (begin) "empty begin evaluates to nil")
(assert-equal "hi" (begin "hi") "single-form begin")
(define begin-seq '())
(begin (set! begin-seq (cons 'a begin-seq))
       (set! begin-seq (cons 'b begin-seq))
       'ignored)
(assert-equal '(b a) begin-seq "begin evaluates forms in order")
(assert-true (string? (documentation 'begin)) "begin has a docstring")

;; newline - alias for terpri
(assert-true (eq? newline terpri) "newline aliases terpri")
(assert-nil (newline) "newline returns nil")
(assert-true (string? (documentation 'newline)) "newline has a docstring")

;; for-each - side-effecting traversal
(define seen '())
(assert-nil (for-each (lambda (x) (set! seen (cons x seen))) '(1 2 3))
 "for-each returns nil")
(assert-equal '(3 2 1) seen "for-each visits elements in order")
(assert-nil (for-each (lambda (x) x) '()) "for-each on empty list returns nil")
(assert-error (for-each 42 '(1 2)) "for-each requires a function")
(assert-error (for-each (lambda (x) x) 42) "for-each requires a list")
(assert-true (string? (documentation 'for-each)) "for-each has a docstring")

;; flush-output - output-sink flush plus optional stream/port
(assert-nil (flush-output) "flush-output returns nil")
(assert-nil (flush-output nil) "flush-output nil flushes the sink")
(assert-true (string? (documentation 'flush-output))
 "flush-output has a docstring")
(define out-str (open-output-string))
(assert-nil (flush-output out-str) "flush-output on a string port is a no-op")
(assert-error (flush-output 42) "flush-output rejects a number")
(assert-error (flush-output nil nil) "flush-output takes at most 1 argument")

(define fl-file (fs:make-temp-file "ditty-flush-"))
(unwind-protect
 (let ((f (fs:open fl-file "w")))
   (write-string f "abc")
   (assert-nil (flush-output f) "flush-output on a file stream returns nil")
   (close f)
   (assert-error (flush-output f) "flush-output rejects a closed stream"))
 (fs:delete fl-file))
