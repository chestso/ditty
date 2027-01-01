(fs:load "tests/test-helpers.lisp")

;; Simple optional default
(define f1 (lambda (x &optional (y 10)) (+ x y)))

(assert-equal (f1 3) 13 "optional default used")
(assert-equal (f1 3 4) 7 "optional default overridden")

;; Default expression referencing earlier param
(define f2 (lambda (a &optional (b (* a 2))) (+ a b)))

(assert-equal (f2 3) 9 "default references earlier param")
(assert-equal (f2 3 5) 8 "default overridden")

;; Multiple optional defaults
(define f3 (lambda (x &optional (y 10) (z 20)) (+ x y z)))

(assert-equal (f3 3) 33 "multiple defaults")
(assert-equal (f3 3 5) 28 "second default overridden")
(assert-equal (f3 3 5 7) 15 "all defaults overridden")

;; Required + optional + rest
(define f4 (lambda (a &optional (b 2) &rest rest) (list a b rest)))

(assert-equal (f4 1) (list 1 2 nil) "rest empty")
(assert-equal (f4 1 3 4 5) (list 1 3 (list 4 5)) "rest collected")

;; Error: default pair must be a symbol or (symbol default)
(assert-error (lambda (x &optional 5) x) "non-symbol optional param")

;; Optional defaults are evaluated on the tail-call path too. Before the
;; evaluator-machine rewrite the inline tail-call trampoline bound missing
;; optionals to nil without evaluating their defaults.
(define call-f1-tail (lambda (x) (f1 x)))

(define call-f1-tail2 (lambda (x y) (f1 x y)))

(assert-equal (call-f1-tail 3) 13 "optional default used via tail call")
(assert-equal (call-f1-tail2 3 4) 7 "supplied optional via tail call")

(define call-f2-tail (lambda (a) (f2 a)))

(define call-f2-tail2 (lambda (a b) (f2 a b)))

(assert-equal (call-f2-tail 3) 9 "tail-call default references earlier param")
(assert-equal (call-f2-tail2 3 5) 8 "tail-call supplied optional")

(define call-f3-tail (lambda (x) (f3 x)))

(assert-equal (call-f3-tail 3) 33 "tail-call multiple defaults")

(define call-f4-tail (lambda (a) (f4 a)))

(define call-f4-tail4 (lambda (a b c d) (f4 a b c d)))

(assert-equal (call-f4-tail 1) (list 1 2 nil) "tail-call rest empty")
(assert-equal (call-f4-tail4 1 3 4 5) (list 1 3 (list 4 5))
 "tail-call rest collected")

;; Tail positions through the other control forms.
(define f1-via-if (lambda (flag) (if flag (f1 3) (f1 3 4))))

(assert-equal (f1-via-if #t) 13 "optional default via if tail branch")
(assert-equal (f1-via-if nil) 7 "supplied optional via if else branch")

(define f1-via-progn (lambda () (progn (f1 3))))

(assert-equal (f1-via-progn) 13 "optional default via progn tail form")

(define f1-via-cond (lambda (flag) (cond (flag (f1 3)) (else (f1 3 4)))))

(assert-equal (f1-via-cond #t) 13 "optional default via cond clause")
(assert-equal (f1-via-cond nil) 7 "supplied optional via cond else")

(define f1-via-let (lambda (x) (let ((y x)) (f1 y))))

(assert-equal (f1-via-let 3) 13 "optional default via let tail form")

(define f1-via-named-let
  (lambda () (let loop ((i 0)) (if (= i 0) (loop 1) (f1 3)))))

(assert-equal (f1-via-named-let) 13 "optional default via named-let tail call")

(define f1-via-handler
  (lambda () (condition-case e (signal 'x "x") (error (f1 3)))))

(assert-equal (f1-via-handler) 13
 "optional default via condition-case handler tail")
