;; Package system tests
(fs:load "tests/test-helpers.lisp")

;; Helper: read all lines from a file into a list
(defun read-all-lines (filename)
  (let ((f (fs:open filename "r"))
        (lines '()))
    (do ((line (read-line f) (read-line f)))
      ((null? line) (close f) (reverse lines))
      (set! lines (cons line lines)))))

;; Helper: read entire file as a single string
(defun read-file-string (filename) (join (read-all-lines filename) "\n"))

;; ===========================================
;; current-package defaults to "user"
;; ===========================================
(assert-equal 'user (current-package) "current-package returns user by default")

;; ===========================================
;; in-package changes current package
;; ===========================================
(in-package 'math)

(use-package 'user)

(assert-equal 'math (current-package) "in-package changes package to math")

(export 'math-add 'math-pi)

;; Define bindings in math package
(define math-add (lambda (a b) (+ a b)))

(define math-pi 3.14159)

;; ===========================================
;; package-symbols returns bindings
;; ===========================================
(let ((syms (package-symbols 'math)))
  (assert-true (list? syms) "package-symbols returns a list")
  ;; Should contain math-add and math-pi
  (assert-true (assoc 'math-add syms) "package-symbols contains math-add")
  (assert-true (assoc 'math-pi syms) "package-symbols contains math-pi"))
;; package-symbols accepts string argument
(let ((syms (package-symbols "math")))
  (assert-true (assoc 'math-add syms) "package-symbols accepts string arg"))

;; ===========================================
;; Qualified access with pkg:symbol
;; ===========================================
(in-package 'user)

(assert-equal 3.14159 math:math-pi "pkg:symbol resolves across packages")
(assert-equal 5 (math:math-add 2 3) "pkg:symbol resolves function in package")
;; ===========================================
;; core:+ resolves to addition
;; ===========================================
(assert-equal 30 (core:+ 10 20) "core:+ resolves to addition")

;; ===========================================
;; Undefined pkg:symbol is an error
;; ===========================================
(assert-error (eval 'math:nonexistent) "undefined pkg:symbol signals error")

;; ===========================================
;; list-packages includes core, user, math
;; ===========================================
(let ((pkgs (list-packages)))
  (assert-true (memq 'core pkgs) "list-packages includes core")
  (assert-true (memq 'user pkgs) "list-packages includes user")
  (assert-true (memq 'math pkgs) "list-packages includes math"))

;; ===========================================
;; Unqualified names are private unless used
;; ===========================================
(assert-equal 'user (current-package) "still in user package")

(assert-nil (bound? 'math-add)
 "an unexported/unused package name is not visible unqualified")

(use-package 'math)

(assert-equal 30 (math-add 10 20)
 "use-package makes exported names visible unqualified")

;; ===========================================
;; in-package accepts string argument
;; ===========================================
(in-package "user")

(assert-equal 'user (current-package) "in-package accepts string argument")

;; ===========================================
;; package- prefixed aliases
;; ===========================================
(package-set 'alias-test)

(use-package 'user)

(assert-equal 'alias-test (package-current)
 "package-set / package-current work")

(define alias-test-var 1)

(package-set 'user)

(let ((pkgs (package-list)))
  (assert-true (memq 'core pkgs) "package-list includes core")
  (assert-true (memq 'alias-test pkgs) "package-list includes alias-test"))

;; ===========================================
;; package-save roundtrip
;; ===========================================
(define save-file "tests/basic/_test_pkg_save.lisp")

;; Define various types for roundtrip
(define rt-int 42)

(define rt-float 3.14)

(define rt-string "hello world")

(define rt-char #\A)

(define rt-bool #t)

(define rt-nil nil)

(define rt-keyword :my-key)

(define rt-list '(1 2 3))

(define rt-nested-list '((a 1) (b 2)))

(define rt-vector #(10 20 30))

(define rt-lambda (lambda (a b) (+ a b)))

(define rt-ht
  (let ((ht (make-hash-table))) (hash-set! ht "x" 1) (hash-set! ht "y" 2) ht))

(defmacro rt-macro (x) `(+ ,x 1))

(define rt-alias +)

(define rt-doc-var 5)

(set-documentation! 'rt-doc-var "A variable with a docstring.")

(unwind-protect
  (progn (fs:save-package save-file)
    (define content-str (read-file-string save-file))
    (assert-true (> (length (split content-str "\n")) 0)
     "package-save file has content")
    (assert-true (regex-match? "\\(define rt-int 42\\)" content-str)
     "package-save has rt-int")
    (assert-true (regex-match? "\\(define rt-string" content-str)
     "package-save has rt-string")
    (assert-true (regex-match? "\\(define rt-lambda" content-str)
     "package-save has rt-lambda")
    (assert-true (regex-match? "\\(defmacro rt-macro" content-str)
     "package-save has rt-macro")
    (assert-true (regex-match? "\\(define rt-alias" content-str)
     "package-save has rt-alias")
    (assert-true (regex-match? "\\(define rt-ht" content-str)
     "package-save has rt-ht")
    (assert-true (regex-match? "\\(set-documentation! 'rt-doc-var" content-str)
     "package-save preserves a variable's binding docstring"))
  (fs:delete save-file))

;; ===========================================
;; package-save with specific package argument
;; ===========================================
(define pkg-save-file "tests/basic/_test_pkg_save2.lisp")

(unwind-protect
  (progn (fs:save-package pkg-save-file 'math)
    (define content-str (read-file-string pkg-save-file))
    (assert-true (regex-match? "math-pi" content-str)
     "package-save with package arg saves that package")
    (assert-false (regex-match? "rt-int" content-str)
     "package-save with package arg does not save other packages"))
  (fs:delete pkg-save-file))

;; ===========================================
;; Docstrings with special characters roundtrip
;; ===========================================
(define docstring-test-file "tests/basic/_test_docstrings.lisp")

(defun fn-with-quotes (x)
  "A function that mentions \"hello\" and backslash \\ and newline."
  (+ x 1))

(defmacro mac-with-quotes (x) "A macro with \"quotes\" inside." `(+ ,x 1))

(unwind-protect
  (progn (fs:save-package docstring-test-file)
    (let ((content (read-file-string docstring-test-file)))
      (assert-true (string-contains? content "\\\"hello\\\"")
       "docstring quotes are escaped in saved file")
      (assert-true (string-contains? content "\\\\")
       "docstring backslashes are escaped in saved file"))
    (fs:load docstring-test-file)
    (assert-equal 6 (fn-with-quotes 5)
     "function with quoted docstring works after reload"))
  (fs:delete docstring-test-file))

;; ===========================================
;; User shadowing a builtin in its own package
;; ===========================================
;; Defining a core name in the user package creates a user-package binding
;; that shadows core; core itself is sealed and unchanged. package-save
;; saves the user-package binding.
(define test-shadow-file "tests/basic/_test_shadow.lisp")

(unwind-protect
  (progn (define my-plus +) (define + 42)
    (assert-equal 42 + "shadowing a builtin in user package works")
    (assert-equal 3 (core:+ 1 2) "core's definition is unchanged")
    (fs:save-package test-shadow-file)
    (let ((content (read-file-string test-shadow-file)))
      (assert-true (regex-match? "\\(define \\+ 42\\)" content)
       "package-save includes the user-package shadowing binding"))
    (define + my-plus))
  (fs:delete test-shadow-file))
