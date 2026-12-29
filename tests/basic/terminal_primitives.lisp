(load "tests/test-helpers.lisp")

;; These tests exercise the terminal primitives on a real terminal. They are safe to
;; run in CI because they do not block: input-available-p returns immediately.

;; Terminal size should be available when running under a tty.
(define size (terminal-size))

(assert-true
 (or (null? size)
     (and (pair? size) (integer? (car size)) (integer? (cdr size))))
 "terminal-size should return nil or a pair of integers")

(when size (assert-true (> (car size) 0) "terminal rows should be positive")
  (assert-true (> (cdr size) 0) "terminal columns should be positive"))

;; Pixel size is optional: many terminals report 0, which gives nil.
(define pixels (terminal-pixel-size))

(assert-true
 (or (null? pixels)
     (and (pair? pixels) (integer? (car pixels)) (integer? (cdr pixels))))
 "terminal-pixel-size should return nil or a pair of integers")

(when pixels (assert-true (> (car pixels) 0) "pixel width should be positive")
  (assert-true (> (cdr pixels) 0) "pixel height should be positive"))

;; Input should not be available in a test runner without a real stdin.
;; In ditty's boolean model #f is NIL, and boolean? only matches #t.
;; terminal-input-available-p returns #t or NIL, so the result is
;; either a boolean or nil (which is the canonical false value).
(assert-true
 (or (boolean? (terminal-input-available-p))
     (null? (terminal-input-available-p)))
 "terminal-input-available-p should return #t or nil")

;; Raw mode toggling should return truthy and be idempotent.
(assert-true (set-terminal-raw) "set-terminal-raw should return truthy")
(assert-true (restore-terminal) "restore-terminal should return truthy")

;; Restoring an already-restored terminal is a no-op.
(assert-true (restore-terminal) "restore-terminal should be idempotent")

;; Resized flag starts false and flips true on SIGWINCH.  In ditty's
;; boolean model #f is NIL, so accept either #t or nil here (both are
;; valid initial states on a consoleless CI runner).
(assert-true
 (or (boolean? (terminal-resized-p)) (null? (terminal-resized-p)))
 "terminal-resized-p should return #t or nil")

(assert-false (terminal-resized-p)
 "terminal-resized-p should be false initially")
(assert-false (terminal-resized-p)
 "terminal-resized-p should stay false without a resize")

;; terminal-tty-p reports whether stdin and stdout are both terminals.  In
;; ditty's boolean model #f is NIL, so accept #t or nil.
(assert-true
 (or (boolean? (terminal-tty-p)) (null? (terminal-tty-p)))
 "terminal-tty-p should return #t or nil")

;; terminal-wait must never block with a zero timeout, and must report one of
;; its three documented symbols whatever stdin happens to be.
(define waited (terminal-wait 0))

(assert-true
 (or (eq? waited 'timeout) (eq? waited 'input) (eq? waited 'resize))
 "terminal-wait 0 should return timeout, input, or resize")

;; Invalid timeouts are errors.
(assert-error (terminal-wait -1)
 "terminal-wait should reject a negative timeout")
(assert-error (terminal-wait "x")
 "terminal-wait should reject a non-integer timeout")

;; With a handle list, the return is still a symbol when no handle is ready,
;; and bad handle lists are rejected before waiting.
(assert-true
 (or (eq? (terminal-wait 0 nil) 'timeout) (eq? (terminal-wait 0 nil) 'input)
     (eq? (terminal-wait 0 nil) 'resize))
 "terminal-wait nil handles behaves like no handle list")

(assert-error (terminal-wait 0 42) "terminal-wait handles must be a list")
(assert-error (terminal-wait 0 (list 42))
 "terminal-wait handles must be waitable handles")
(assert-error (terminal-wait 0 nil 0)
 "terminal-wait takes at most 2 arguments")
