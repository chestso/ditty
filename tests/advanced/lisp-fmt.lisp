;;; Lisp Source Code Formatter Tests
;;; Tests for telnet-lisp/lisp/lisp-fmt.lisp
(fs:load "tests/test-helpers.lisp")
(fs:load "lisp/lisp-fmt.lisp")

(use-package 'lisp-fmt)

;; ============================================================
;; Basic Atom Formatting
;; ============================================================
(assert-equal "42" (sexp-to-string 42) "integer formatting")
(assert-equal "3.14" (sexp-to-string 3.14) "float formatting")
(assert-equal "\"hello\"" (sexp-to-string "hello") "string formatting")
(assert-equal "foo" (sexp-to-string 'foo) "symbol formatting")
(assert-equal "pkg::name" (sexp-to-string 'pkg::name)
 "private package-qualified symbol formatting")
(assert-equal "(pkg:name pkg::name)\n"
 (format-source-string "(pkg:name pkg::name)\n")
 "formatter preserves qualified symbol syntax")
(assert-equal "#t" (sexp-to-string #t) "true formatting")
;; Note: In this Lisp, #f and nil are the same value
(assert-equal "nil" (sexp-to-string nil) "nil/false formatting")
;; ============================================================
;; Simple List Formatting
;; ============================================================
;; Note: '() equals nil in this Lisp, which formats as "nil"
(assert-equal "nil" (sexp-to-string 'nil) "empty list is nil")
(assert-equal "(a)" (sexp-to-string '(a)) "single element list")
(assert-equal "(a b c)" (sexp-to-string '(a b c)) "simple list")
(assert-equal "(+ 1 2)" (sexp-to-string '(+ 1 2)) "function call list")
(assert-equal "((a b) (c d))" (sexp-to-string '((a b) (c d))) "nested lists")
;; ============================================================
;; Vector Formatting
;; ============================================================
(assert-equal "#()" (sexp-to-string #()) "empty vector")
(assert-equal "#(1 2 3)" (sexp-to-string #(1 2 3)) "simple vector")
;; ============================================================
;; Bytevector Formatting
;; ============================================================
(assert-equal "#u8()" (sexp-to-string #u8()) "empty bytevector")
(assert-equal "#u8(1 2 255)" (sexp-to-string #u8(1 2 255))
 "simple bytevector")
(assert-equal "#u8(72 105 0 255)\n"
 (format-source-string "#u8(72 105 0 255)\n")
 "format-source-string keeps #u8 literal")
(assert-equal "(define bv #u8(1 2 3))\n"
 (format-source-string "(define  bv   #u8(1 2 3))\n")
 "define with bytevector literal formatted with #u8")

(let ((once (format-source-string "#u8(1 2 3)\n#(4 5)\n")))
  (assert-equal once (format-source-string once)
   "bytevector formatting is idempotent"))
;; ============================================================
;; Quote/Quasiquote Shorthand
;; ============================================================
;; Quote shorthand
(assert-equal "'x" (sexp-to-string '(quote x)) "quote outputs as apostrophe")
(assert-equal "'(a b c)" (sexp-to-string '(quote (a b c))) "quoted list")
(assert-equal "'(a b c)" (format-sexp '(quote (a b c)) 0)
 "format-sexp uses quote shorthand")
;; Quasiquote shorthand
(assert-equal "`x" (sexp-to-string '(quasiquote x))
 "quasiquote outputs as backtick")
(assert-equal "`(a b c)" (sexp-to-string '(quasiquote (a b c)))
 "quasiquoted list")
;; Unquote shorthand
(assert-equal ",x" (sexp-to-string '(unquote x)) "unquote outputs as comma")
(assert-equal ",@x" (sexp-to-string '(unquote-splicing x))
 "unquote-splicing outputs as comma-at")
;; Nested quasiquote with unquote
(assert-equal "`(a ,b c)" (sexp-to-string '(quasiquote (a (unquote b) c)))
 "quasiquote with nested unquote")
;; Complex quasiquote
(assert-equal
 (sexp-to-string '(quasiquote (list (unquote a) (unquote-splicing b))))
 "`(list ,a ,@b)" "quasiquote with unquote and unquote-splicing")
;; ============================================================
;; Format-sexp Tests (with indentation)
;; ============================================================
;; Simple expressions stay on one line
(assert-equal "(+ 1 2)" (format-sexp '(+ 1 2) 0) "simple expr on one line")
;; Nested short expressions
(assert-equal "(+ (* 2 3) 4)" (format-sexp '(+ (* 2 3) 4) 0)
 "nested expr on one line")
;; ============================================================
;; Special Form Indentation
;; ============================================================
;; Short defun stays on one line
(assert-equal
 "(defun foo (x) (+ x 1))" (format-sexp '(defun foo (x) (+ x 1)) 0)
 "short defun on one line")
;; simple define
(assert-equal "(define x 42)" (format-sexp '(define x 42) 0)
 "simple define on one line")
;; Longer defun uses multi-line (via format-special-form)
;; Build a defun that's too long for one line
(assert-equal
 (format-sexp
  '(defun calculate-something-complex (first-param second-param)
     (+ first-param second-param)) 0)
 "(defun calculate-something-complex (first-param second-param)\n  (+ first-param second-param))"
 "long defun gets body indent")
;; ============================================================
;; Let Form Formatting
;; ============================================================
;; Short let stays on one line
(assert-equal "(let ((x 1)) x)" (format-sexp '(let ((x 1)) x) 0)
 "short let on one line")
;; Longer let* forces multi-line
(assert-equal
 (format-sexp
  '(let* ((first-variable 100)
          (second-variable 200))
     (+ first-variable second-variable)) 0)
 "(let* ((first-variable 100)\n       (second-variable 200))\n  (+ first-variable second-variable))"
 "longer let* with multiple bindings")
;; ============================================================
;; Cond Form Formatting
;; ============================================================
;; Short cond stays on one line
(assert-equal
 "(cond ((= x 1) \"one\") (#t \"other\"))"
 (format-sexp '(cond ((= x 1) "one") (#t "other")) 0) "short cond on one line")
;; ============================================================
;; If Form Formatting
;; ============================================================
;; Short if stays on one line
(assert-equal "(if test then else)" (format-sexp '(if test then else) 0)
 "short if on one line")
;; ============================================================
;; Dotted Pair Formatting
;; ============================================================
(assert-equal "(a . b)" (sexp-to-string (cons 'a 'b)) "dotted pair")
(assert-equal "(a b . c)" (sexp-to-string '(a b . c)) "improper list")

;; ============================================================
;; Round-trip Formatting (idempotence)
;; ============================================================
;; Format twice should produce same result
(let ((expr '(defun test (a b) (+ a b))))
  (let ((once (format-sexp expr 0))
        (twice (format-sexp expr 0)))
    (assert-equal twice once "format is idempotent")))

;; ============================================================
;; Comment-Preservation Regression Tests
;; ============================================================
;; These use format-source-string which runs source text through the
;; full reader → parser → formatter pipeline so comment handling is
;; actually exercised.

;; Bug 1: comment immediately after ( in a quoted list must not be eaten.
(assert-equal
 (format-source-string "(define colors '(;; primary\n  a\n  b\n  c))\n")
 "(define colors\n  '(;; primary\n    a\n    b\n    c))\n"
 "comment immediately after ( in quoted list is preserved")

;; Bug 2: trailing comment before ) must not be eaten and ) must be on
;; its own line (otherwise ; swallows the )).
(assert-equal
 (format-source-string "(define z '(a b c\n  ;; trailing\n  ))\n")
 "(define z\n  '(a b c\n    ;; trailing\n   ))\n"
 "trailing comment before ) is preserved and ) is on its own line")

;; Bug 3: a quoted list with a mid-list comment aligns continuation
;; lines correctly under the first element (not two spaces extra).
;; b and c share a source line so they pack together; the alignment
;; check is that ;; mid and b are both at col 4 under a at col 4.
(assert-equal
 (format-source-string "(define y '(a\n  ;; mid\n  b c))\n")
 "(define y\n  '(a\n    ;; mid\n    b c))\n"
 "quoted list mid-comment aligns continuation lines correctly")

;; Bug 4: a quoted list with comments is NOT squeezed inline.
(assert-equal
 (format-source-string "(define x '(;; first\n  a))\n")
 "(define x\n  '(;; first\n    a))\n"
 "quoted list with comment is rendered multi-line, not flattened")

;; Quasiquoted list with first-child comment
(assert-equal
 (format-source-string "(define w `(;; first\n  a b))\n")
 "(define w\n  `(;; first\n    a b))\n"
 "quasiquoted list with first-child comment is preserved")

;; Vertical intent: elements on different source lines stay on
;; different output lines, even when they would fit inline.
(assert-equal
 (format-source-string "'(a\n  b\n  c)\n")
 "'(a\n  b\n  c)\n"
 "vertical intent preserved: one element per line stays vertical")

;; Inline comment on let binding stays inline
(assert-equal
 (format-source-string "(let ((a 1) ;; inline\n      (b 2))\n  a)\n")
 "(let ((a 1) ;; inline\n      (b 2))\n  a)\n"
 "inline comment on let binding stays inline with the binding")

;; Leading comment on later let binding
(assert-equal
 (format-source-string
  "(let ((a 1)\n      ;; leading\n      (b 2))\n  a)\n")
 "(let ((a 1)\n      ;; leading\n      (b 2))\n  a)\n"
 "leading comment on later let binding is preserved above it")

;; Top-level comment between defines: blank line before, no blank after
(assert-equal
 (format-source-string
  "(define x 1)\n\n;; section header\n(define y 2)\n")
 "(define x 1)\n\n;; section header\n(define y 2)\n"
 "top-level section header has blank before, single newline after")

;; Top-level inline trailing comment does not consume blank line after
(assert-equal
 (format-source-string "(define x 1) ;; note\n\n(define y 2)\n")
 "(define x 1) ;; note\n\n(define y 2)\n"
 "top-level inline trailing comment preserves blank line to next form")

;; Two consecutive comment lines stay contiguous
(assert-equal
 (format-source-string "(define x 1)\n\n;; line 1\n;; line 2\n(define y 2)\n")
 "(define x 1)\n\n;; line 1\n;; line 2\n(define y 2)\n"
 "consecutive comment lines stay tight-clustered")

;; Format-source-string is idempotent on every comment case
(let ((cases
       (list "(define colors '(;; primary\n  a\n  b\n  c))\n"
        "(define z '(a b c\n  ;; trailing\n  ))\n"
        "(define y '(a\n  ;; mid\n  b c))\n"
        "(let ((a 1) ;; inline\n      (b 2))\n  a)\n"
        "(define x 1)\n\n;; section\n(define y 2)\n")))
  (do ((remaining cases (cdr remaining))) ((null? remaining))
    (let* ((src (car remaining))
           (once (format-source-string src))
           (twice (format-source-string once)))
      (assert-equal twice once "format-source-string is idempotent"))))

;; Self-format smoke: formatting lisp-fmt.lisp must be byte-identical to
;; the on-disk source. Catches any regression in one line.
(let* ((source (read-file-to-string "lisp/lisp-fmt.lisp"))
       (formatted (format-source-string source)))
  (assert-equal (string-trim formatted) (string-trim source)
   "lisp-fmt.lisp self-format is byte-identical"))

;; ============================================================
;; EOF newline and CRLF preservation
;; ============================================================
;; These tests exercise the C I/O layer's EOL awareness directly and
;; then confirm the round-trip through format-file-inplace.
(define tmpdir (fs:temp-directory))

;; stream-eol auto-detects CRLF on open.
(let ((tmp (string-append tmpdir "/ditty-fmt-detect-crlf.lisp")))
  (let ((out (fs:open tmp "w" "\r\n")))
    (write-string out "(foo)\n(bar)\n")
    (close out))
  (let ((in (fs:open tmp "r")))
    (assert-equal (stream-eol in) "\r\n" "stream-eol detects CRLF on open")
    (close in))
  (fs:delete tmp))

;; stream-eol reports LF for LF files.
(let ((tmp (string-append tmpdir "/ditty-fmt-detect-lf.lisp")))
  (let ((out (fs:open tmp "w")))
    (write-string out "(foo)\n(bar)\n")
    (close out))
  (let ((in (fs:open tmp "r")))
    (assert-equal (stream-eol in) "\n" "stream-eol detects LF on open")
    (close in))
  (fs:delete tmp))

;; write-string translates embedded \n to the stream's EOL.
(let ((tmp (string-append tmpdir "/ditty-fmt-ws-crlf.lisp")))
  (let ((out (fs:open tmp "w" "\r\n")))
    (write-string out "line1\nline2\n")
    (close out))
  (assert-equal (utf8->string-lossy (fs:read-file tmp)) "line1\r\nline2\r\n"
   "write-string translates \\n to \\r\\n on a CRLF stream")
  (fs:delete tmp))
(let ((tmp (string-append tmpdir "/ditty-fmt-ws-lf.lisp")))
  (let ((out (fs:open tmp "w")))
    (write-string out "line1\nline2\n")
    (close out))
  (assert-equal (utf8->string-lossy (fs:read-file tmp)) "line1\nline2\n"
   "write-string writes verbatim on an LF stream")
  (fs:delete tmp))

;; write-string does NOT add a trailing terminator.
(let ((tmp (string-append tmpdir "/ditty-fmt-ws-noterm.lisp")))
  (let ((out (fs:open tmp "w")))
    (write-string out "abc")
    (close out))
  (assert-equal (utf8->string-lossy (fs:read-file tmp)) "abc"
   "write-string does not append a trailing newline")
  (fs:delete tmp))

;; File-level round-trip (LF): format-file-inplace preserves LF.
(let ((tmp (string-append tmpdir "/ditty-fmt-eol-lf.lisp")))
  (let ((file (fs:open tmp "w")))
    (write-line file "(define  x  1)")
    (close file))
  (format-file-inplace tmp)
  (assert-equal (utf8->string-lossy (fs:read-file tmp)) "(define x 1)\n"
   "LF file round-trip ends with exactly one \\n")
  (format-file-inplace tmp)
  (assert-equal (utf8->string-lossy (fs:read-file tmp)) "(define x 1)\n"
   "LF file round-trip is idempotent")
  (fs:delete tmp))

;; File-level round-trip (CRLF): format-file-inplace preserves CRLF.
(let ((tmp (string-append tmpdir "/ditty-fmt-eol-crlf.lisp")))
  (let ((out (fs:open tmp "w" "\r\n")))
    (write-string out "(define  x  1)\n")
    (close out))
  (format-file-inplace tmp)
  (assert-equal (utf8->string-lossy (fs:read-file tmp)) "(define x 1)\r\n"
   "CRLF file round-trip ends with exactly one \\r\\n")
  (format-file-inplace tmp)
  (assert-equal (utf8->string-lossy (fs:read-file tmp)) "(define x 1)\r\n"
   "CRLF file round-trip is idempotent")
  (fs:delete tmp))

;; Multi-trailing-newlines collapse to one (LF and CRLF).
(let ((tmp (string-append tmpdir "/ditty-fmt-multi-lf.lisp")))
  (let ((out (fs:open tmp "w")))
    (write-string out "(define  x  1)\n\n\n")
    (close out))
  (format-file-inplace tmp)
  (assert-equal (utf8->string-lossy (fs:read-file tmp)) "(define x 1)\n"
   "LF multiple trailing newlines collapse to one")
  (fs:delete tmp))
(let ((tmp (string-append tmpdir "/ditty-fmt-multi-crlf.lisp")))
  (let ((out (fs:open tmp "w" "\r\n")))
    (write-string out "(define  x  1)\n\n\n")
    (close out))
  (format-file-inplace tmp)
  (assert-equal (utf8->string-lossy (fs:read-file tmp)) "(define x 1)\r\n"
   "CRLF multiple trailing newlines collapse to one")
  (fs:delete tmp))

;; No trailing newline on source → formatter adds exactly one.
(let ((tmp (string-append tmpdir "/ditty-fmt-notrail.lisp")))
  (let ((out (fs:open tmp "w")))
    (write-string out "(define  x  1)")
    (close out))
  (format-file-inplace tmp)
  (assert-equal (utf8->string-lossy (fs:read-file tmp)) "(define x 1)\n"
   "missing trailing newline gets added")
  (fs:delete tmp))

;; ============================================================
;; Success message
;; ============================================================
(princ "All formatter tests passed!\n")
