;; Macro hygiene: backquote renaming and gensym.
;; A name written literally in a macro's backquote template resolves where
;; the template was written; unquoted values resolve where the macro is used.
(fs:load "tests/test-helpers.lisp")

;; ===========================================
;; The prototype failures: caller locals do not capture template names
;; ===========================================
(define (square x) (* x x))

(defmacro sq (v) `(square ,v))

(assert-equal 4 (let ((square 5)) (sq 2))
 "template name resolves at the macro's definition, not the caller's let")

(defmacro my-or (a b) `(let ((v ,a)) (if v v ,b)))

(assert-equal 7 (let ((v 7)) (my-or #f v))
 "template binding does not capture the caller's variable")
(assert-equal 5 (let ((v 7)) (my-or 5 v))
 "my-or returns its truthy first argument")

;; A macro that writes a macro: aliases chain through the nested expansion.
(defmacro mk (name) `(defmacro ,name (x) `(list ,x ,,name)))

(mk hygiene-zz)

(assert-true (macro? hygiene-zz) "macro-writing macro defines a macro")

(assert-equal 5 (car (hygiene-zz 5))
 "macro written by a macro expands correctly")

;; ===========================================
;; Recursive macros and local macros
;; ===========================================
(defmacro repeat-n (n form)
  (if (= n 0)
    nil
    `(progn ,form (repeat-n ,(- n 1) ,form))))

(define repeat-count 0)

(repeat-n 4 (set! repeat-count (+ repeat-count 1)))

(assert-equal 4 repeat-count "a recursive macro's self-reference is hygienic")
(assert-equal 15
 (let ((factor 3))
   (defmacro scale (x) `(* ,x ,factor))
   (scale 5))
 "a macro defined in a local scope closes over it")
(assert-equal 8
 (let ()
   (define (local-scale-fn x) (* x 2))
   (defmacro local-scale (x) `(local-scale-fn ,x))
   (local-scale 4))
 "a template name resolves in the enclosing lexical scope")

;; A helper function's backquote renames from the helper's definition, not
;; from the macro's environment.
(define (hyg-helper x) (* x 10))

(define (hyg-make-code y) `(hyg-helper ,y))

(assert-equal 20
 (let ((hyg-helper (lambda (x) (+ x 100))))
   (defmacro use-hyg-helper (z) (hyg-make-code z))
   (use-hyg-helper 2))
 "helper backquote renames from the helper's own definition environment")

;; ===========================================
;; Private definitions, deliberate capture
;; ===========================================
(defmacro defsecret () `(define hygienic-secret 1))

(defsecret)

(assert-nil (bound? 'hygienic-secret)
 "a literal definition in a template is private to the expansion")

(defmacro defsecret-fn ()
  `(progn (define (hygienic-secret-fn) 42) (hygienic-secret-fn)))

(assert-equal 42 (defsecret-fn)
 "a private template function is callable inside its expansion")

(assert-nil (bound? 'hygienic-secret-fn) "and is not visible by its plain name")

(defmacro aif (c then) `(let ((,'it ,c)) (if ,'it ,then nil)))

(assert-equal 43 (aif 42 (+ it 1)) "deliberate capture with ,'it works")

(define it 99)

(assert-equal 42 (aif 42 it) "aif binds the caller-visible name on purpose")
(assert-equal 99 it "deliberate capture leaves the outer variable untouched")

(defmacro make-hyg-counter () `(define ,'hygiene-counter 0))

(make-hyg-counter)

(assert-true (bound? 'hygiene-counter) ",'name defines a caller-visible name")

(assert-equal 0 hygiene-counter "and the visible definition has its value")

;; ===========================================
;; Macros that generate definitions and binding forms
;; ===========================================
(defmacro mk-fn (name) `(define (,name x) (+ x 1)))

(mk-fn hyg-inc)

(assert-equal 6 (hyg-inc 5) "a macro-generated function shorthand works")

(defmacro mk-opt () `(lambda (a &optional (b 10) &rest rest) (list a b rest)))

(assert-equal '(1 10 nil) ((mk-opt) 1)
 "generated lambda handles &optional and &rest")
(assert-equal '(1 2 (3 4)) ((mk-opt) 1 2 3 4)
 "generated lambda collects rest arguments")

(defmacro sum-let (n)
  `(let loop ((i 0)
              (acc 0))
     (if (= i ,n) acc (loop (+ i 1) (+ acc i)))))

(assert-equal 10 (sum-let 5) "generated named let resolves its loop name")

(defmacro sum-do (n)
  `(do ((i 0 (+ i 1)) (s 0 (+ s i))) ((= i ,n) s)))

(assert-equal 15 (sum-do 5) "generated do loop resolves its variables")

;; ===========================================
;; Aliases as data: comparisons use original symbols
;; ===========================================
(defmacro hygiene-inner (x)
  `(list
    ,(if (eq? x 'probe) #t #f)
    ,(if (equal? x 'probe) #t #f)
    ,(if (memq x '(probe other)) #t #f)
    ,(if (member x '(probe other)) #t #f)
    ,(if (assq x '((probe . 1))) #t #f)
    ,(if (assoc x '((probe . 1))) #t #f)
    ,(if (hash-ref (let ((h (make-hash-table))) (hash-set! h 'probe 1) h) x)
       #t
       #f)
    ,(symbol->string x)
    ,(format nil "~A" x)))

(defmacro hygiene-outer () `(hygiene-inner probe))

(assert-equal '(#t #t #t #t #t #t #t "probe" "probe") (hygiene-outer)
 "an alias compares as its original symbol and prints its original name")

(defmacro dispatch-hyg (key)
  `(case ,key ((probe) 'matched) (else 'missed)))

(assert-equal 'matched (dispatch-hyg 'probe) "case matches an aliased literal")
(assert-equal 'missed (dispatch-hyg 'other) "case rejects a different value")

(defmacro catch-hyg-error (expr)
  `(condition-case e ,expr (error 'caught)))

(assert-equal 'caught (catch-hyg-error (error "boom"))
 "condition-case matches an aliased error type")

(defmacro quoted-type () `(quote type))

(assert-equal 'type (quoted-type)
 "a symbol under quote in a template stays plain")

(defmacro hygiene-quote-inner (x) `(quote ,x))

(defmacro hygiene-quote-outer () `(hygiene-quote-inner probe))

(assert-equal 'probe (hygiene-quote-outer)
 "quote removes aliases from quoted data")

(assert-true (eq? (hygiene-quote-outer) 'probe)
 "quoted alias becomes the interned symbol")

;; Unquoted values are inserted untouched.
(defmacro quote-arg (name) `(quote ,name))

(assert-true (eq? (quote-arg plain-arg) 'plain-arg)
 "unquoted values are not renamed")

;; bound? and documentation follow aliases.
(define hygiene-documented (lambda () 1))

(set-documentation! 'hygiene-documented "hygiene docs")

(defmacro hygiene-doc-inner (x)
  `(list
    ,(if (bound? x) #t #f)
    ,(if (equal? (documentation x) "hygiene docs") #t #f)))

(defmacro hygiene-doc-outer () `(hygiene-doc-inner hygiene-documented))

(assert-equal '(#t #t) (hygiene-doc-outer)
 "bound? and documentation follow aliases")

;; set! falls back through the alias to the template's scope.
(define hyg-counter 0)

(defmacro bump-hyg-counter () `(set! hyg-counter (+ hyg-counter 1)))

(bump-hyg-counter)
(bump-hyg-counter)

(assert-equal 2 hyg-counter
 "set! through a template alias updates the definition binding")

;; Template builtins are not shadowed by caller locals.
(defmacro with-format (x) `(format nil "~A" ,x))

(assert-equal "7" (let ((format 5)) (with-format 7))
 "a caller's local binding does not shadow a template's builtin")

;; ===========================================
;; Expansion context unwinds on signals
;; ===========================================
(defmacro exploding-macro () (error "macro failed"))

(assert-error (exploding-macro) "an error in a macro body propagates")

(defmacro inner-explode () (error "inner"))

(defmacro outer-explode () (inner-explode))

(assert-error (outer-explode) "a nested macro expansion error propagates")

;; Backquote outside a macro is plain data again after the unwind.
(assert-equal '(a b) `(a b) "backquote after an unwound expansion is plain")

(defmacro recovering-macro () (condition-case e (error "boom") (error 42)))

(assert-equal 42 (recovering-macro) "a macro body can catch its own error")

;; ===========================================
;; gensym
;; ===========================================
(assert-true (symbol? (gensym)) "gensym returns a symbol")

(assert-nil (eq? (gensym) (gensym)) "each gensym is a fresh symbol")
(assert-nil (equal? (gensym "p-") (gensym "p-"))
 "gensyms with the same prefix are not equal")

(define hyg-g (gensym "hyg-"))

(assert-true (string-prefix? "hyg-" (symbol->string hyg-g))
 "gensym uses the requested prefix")

(assert-nil (eq? hyg-g (string->symbol (symbol->string hyg-g)))
 "a gensym is not the interned symbol with the same name")

(assert-true (eq? hyg-g (eval (list 'quote hyg-g)))
 "quote keeps a gensym as itself")

(assert-error (gensym 42) "gensym prefix must be a string")

(assert-equal 1
 (let ((g (gensym "bind-")))
   (eval `(let ((,g 1)) ,g)))
 "a gensym symbol can name a binding in generated code")

(defmacro let-gensym-list (val)
  (let ((g (gensym "lg-")))
    (list 'let (list (list g val)) g)))

(assert-equal 9 (let-gensym-list 9)
 "code assembled with list uses gensym for its temporary")

(defmacro swap! (a b)
  (let ((tmp (gensym "tmp-")))
    `(let ((,tmp ,a)) (set! ,a ,b) (set! ,b ,tmp))))

(define hyg-x 1)

(define hyg-y 2)

(swap! hyg-x hyg-y)

(assert-equal 2 hyg-x "gensym macro swaps the first variable")
(assert-equal 1 hyg-y "gensym macro swaps the second variable")

(print "All macro hygiene tests passed.")
