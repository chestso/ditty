(fs:load "tests/test-helpers.lisp")

;; These tests exercise the terminal primitives on a real terminal. They are safe to
;; run in CI because they do not block: input-available-p returns immediately.

;; Terminal size should be available when running under a tty.
(define size (tty:size))

(assert-true
 (or (null? size)
     (and (pair? size) (integer? (car size)) (integer? (cdr size))))
 "tty:size should return nil or a pair of integers")

(when size (assert-true (> (car size) 0) "terminal rows should be positive")
  (assert-true (> (cdr size) 0) "terminal columns should be positive"))

;; The export docstring must match the returned (rows . cols) layout.
(assert-true
 (string-contains? (documentation 'tty:size) "(rows . cols)")
 "tty:size docstring documents (rows . cols)")

;; Pixel size is optional: many terminals report 0, which gives nil.
(define pixels (tty:pixel-size))

(assert-true
 (or (null? pixels)
     (and (pair? pixels) (integer? (car pixels)) (integer? (cdr pixels))))
 "tty:pixel-size should return nil or a pair of integers")

(when pixels (assert-true (> (car pixels) 0) "pixel width should be positive")
  (assert-true (> (cdr pixels) 0) "pixel height should be positive"))

;; Input should not be available in a test runner without a real stdin.
;; In ditty's boolean model #f is NIL, and boolean? only matches #t.
;; tty:input-available? returns #t or NIL, so the result is
;; either a boolean or nil (which is the canonical false value).
(assert-true
 (or (boolean? (tty:input-available?)) (null? (tty:input-available?)))
 "tty:input-available? should return #t or nil")

;; Raw mode toggling should return truthy and be idempotent.
(assert-true (tty:raw) "tty:raw should return truthy")
(assert-true (tty:restore) "tty:restore should return truthy")

;; Restoring an already-restored terminal is a no-op.
(assert-true (tty:restore) "tty:restore should be idempotent")

;; Resized flag starts false and flips true on SIGWINCH.  In ditty's
;; boolean model #f is NIL, so accept either #t or nil here (both are
;; valid initial states on a consoleless CI runner).
(assert-true
 (or (boolean? (tty:resized?)) (null? (tty:resized?)))
 "tty:resized? should return #t or nil")

(assert-false (tty:resized?)
 "tty:resized? should be false initially")
(assert-false (tty:resized?)
 "tty:resized? should stay false without a resize")

;; tty:tty? reports whether stdin and stdout are both terminals.  In
;; ditty's boolean model #f is NIL, so accept #t or nil.
(assert-true
 (or (boolean? (tty:tty?)) (null? (tty:tty?)))
 "tty:tty? should return #t or nil")

;; tty:wait must never block with a zero timeout, and must report one of
;; its three documented symbols whatever stdin happens to be.
(define waited (tty:wait 0))

(assert-true
 (or (eq? waited 'timeout) (eq? waited 'input) (eq? waited 'resize))
 "tty:wait 0 should return timeout, input, or resize")

;; Invalid timeouts are errors.
(assert-error (tty:wait -1)
 "tty:wait should reject a negative timeout")
(assert-error (tty:wait "x")
 "tty:wait should reject a non-integer timeout")

;; With a handle list, the return is still a symbol when no handle is ready,
;; and bad handle lists are rejected before waiting.
(assert-true
 (or (eq? (tty:wait 0 nil) 'timeout) (eq? (tty:wait 0 nil) 'input)
     (eq? (tty:wait 0 nil) 'resize))
 "tty:wait nil handles behaves like no handle list")

(assert-error (tty:wait 0 42) "tty:wait handles must be a list")
(assert-error (tty:wait 0 (list 42))
 "tty:wait handles must be waitable handles")
(assert-error (tty:wait 0 nil 0)
 "tty:wait takes at most 2 arguments")
