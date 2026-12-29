;; Test quasiquote (backquote) functionality
(load "tests/test-helpers.lisp")

;; Test 1: Simple quasiquote without unquote (same as quote)
(assert-equal '(1 2 3) `(1 2 3) "simple quasiquote")

;; Test 2: Unquote a single value
(define x 42)

(assert-equal '(1 42 3) `(1 ,x 3) "unquote single value")
;; Test 3: Multiple unquotes
(assert-equal '(42 3 6) `(,x ,(+ 1 2) ,(* 2 3)) "multiple unquotes")
;; Test 4: Nested lists with unquote
(assert-equal '(a (b 42 c) d) `(a (b ,x c) d) "nested lists with unquote")

;; Test 5: Unquote-splicing with a list
(define lst '(a b c))

(assert-equal '(1 a b c 4) `(1 ,@lst 4) "unquote-splicing")
;; Test 6: Multiple unquote-splicing
(assert-equal '(a b c a b c) `(,@lst ,@lst) "multiple unquote-splicing")
;; Test 7: Mixing unquote and unquote-splicing
(assert-equal '(start 42 middle a b c end) `(start ,x middle ,@lst end)
 "mixing unquote and unquote-splicing")

;; Test 8: Empty list unquote-splicing
(define empty 'nil)

(assert-equal '(1 2) `(1 ,@empty 2) "empty list unquote-splicing")

;; Test 9: Using quasiquote in a macro
(defmacro my-when (condition body) `(if ,condition ,body nil))

(assert-equal 99 (my-when #t 99) "macro with quasiquote returns value")

(assert-nil (my-when nil 99) "macro with quasiquote returns nil")

;; Test 10: Building code with quasiquote
(define make-adder (lambda (n) `(lambda (x) (+ x ,n))))

(assert-equal '(lambda (x) (+ x 5)) (make-adder 5)
 "building code with quasiquote")

;; Test 11: Nested backquote adds a level; unquotes belong to the inner form
(define x 42)
(assert-equal '(a (quasiquote (b (unquote x)))) `(a `(b ,x))
 "nested backquote keeps the inner unquote")
(assert-equal '(b 42) (eval (car (cdr `(a `(b ,x)))))
 "inner quasiquote evaluates when the produced form is evaluated")

;; Test 12: Unquote-splicing at both levels
(define xs '(1 2))
(assert-equal '(a 1 2) `(a ,@xs) "outer-level unquote-splicing")
(assert-equal (list 'a (list 'quasiquote (list 'b (list 'unquote-splicing 'xs))))
              `(a `(b ,@xs))
 "nested backquote keeps the inner unquote-splicing")
(assert-equal '(b 1 2) (eval (car (cdr `(a `(b ,@xs)))))
 "inner unquote-splicing works when the produced form is evaluated")

;; Test 13: An unquote inside an inner splice operand evaluates at the
;; outer level.
(define y 7)
(assert-equal (list 'a (list 'quasiquote
                             (list 'b (list 'unquote-splicing (list 'list 7)))))
              `(a `(b ,@(list ,y)))
 "nested splice operand processes inner unquotes one level down")
(assert-equal '(b 7) (eval (car (cdr `(a `(b ,@(list ,y))))))
 "the produced nested splice evaluates to the spliced value")

;; Test 14: A macro that writes a macro (nested backquote through expansion)
(defmacro mk (name) `(defmacro ,name (x) `(list ,x ,,name)))
(mk zz)
(assert-true (macro? zz) "nested-backquote macro defines a macro")
(assert-equal 5 (car (zz 5)) "macro written by a macro expands correctly")
