;; Integration tests for require's load-path resolution.
;;
;; Covers two behaviors introduced by the load-path rework:
;;   1. The entry script's directory is prepended to *load-path* by the CLI,
;;      so (require 'x) finds a sibling library next to the script regardless
;;      of the current working directory (run-test.sh runs us from the
;;      project root, NOT from tests/advanced/).
;;   2. The load path is host-owned: Lisp cannot set! *load-path*, but
;;      fs:add-load-path extends it and require honors the new entry.
;;
;; Both tests rely on *load-pathname* / *load-path* to locate the script's
;; own directory at runtime, so they are independent of where they are
;; invoked from.
(fs:load "tests/test-helpers.lisp")

;; -------------------------------------------
;; Sanity: *load-path* is a non-empty list whose first element is the
;; directory of this script (absolute, since the CLI resolves it).
;; -------------------------------------------
(assert-true (list? *load-path*) "*load-path* is a list")
(assert-true (not (null? *load-path*)) "*load-path* is non-empty")
(assert-true (string? (car *load-path*))
 "*load-path* first element is a string")

;; The script dir is the directory of *load-pathname* (this file's abs path).
;; file-name-directory returns a trailing slash; (car *load-path*) does not,
;; so compare by checking that the pathname starts with the load-path entry.
(define script-dir (car *load-path*))

(define script-dir-len (length script-dir))

(define pathname-prefix (substring *load-pathname* 0 script-dir-len))

(assert-true (string=? script-dir pathname-prefix)
 "*load-path* first entry is this script's directory")

(unwind-protect
  (progn
    ;; ===========================================
    ;; Test 1: require finds a sibling library via the script's own
    ;; directory being on *load-path*. We write app-helper.lisp next to
    ;; this script (into script-dir) at runtime, then require it. CWD is
    ;; the project root, so a CWD-based search would NOT find it; only the
    ;; script-dir entry on *load-path* can.
    ;; ===========================================
    (define helper-path (concat script-dir "/app-helper.lisp"))
    (define f (fs:open helper-path "w"))
    (write-line f "(in-package 'app-helper)")
    (write-line f "(export 'app-helper-version 'app-helper-add)")
    (write-line f "(define app-helper-version \"1.0\")")
    (write-line f "(define app-helper-add (lambda (a b) (+ a b)))")
    (write-line f "(provide 'app-helper)")
    (close f)
    (assert-equal 'app-helper (require 'app-helper)
     "require finds sibling lib via script dir on *load-path*")
    (assert-true (provided? 'app-helper)
     "provide was called by the required sibling lib")
    (assert-equal "1.0" app-helper:app-helper-version
     "required sibling lib binding is accessible (version)")
    (assert-equal 42 (app-helper:app-helper-add 40 2)
     "required sibling lib function works")
    ;; ===========================================
    ;; Test 2: the load path is host-owned. set! on *load-path* signals;
    ;; fs:add-load-path is the Lisp-level extension point and require
    ;; honors the new entry. tests/fixtures/extra_lib/extra-lib.lisp is a
    ;; committed fixture that is NOT in this script's directory and NOT on
    ;; the startup search path.
    ;; ===========================================
    (assert-error (set! *load-path* (cons "x" *load-path*))
     "set! on the host-owned *load-path* signals")
    (define extra-dir (concat script-dir "/../fixtures/extra_lib"))
    (define new-path (fs:add-load-path extra-dir))
    (assert-true (eq? new-path *load-path*)
     "fs:add-load-path returns the new *load-path*")
    (assert-true (string=? (car *load-path*) extra-dir)
     "fs:add-load-path prepends the directory")
    (assert-equal 'extra-lib (require 'extra-lib)
     "require honors an fs:add-load-path entry")
    (assert-true (provided? 'extra-lib)
     "provide was called by the added-path lib")
    (assert-equal 4242 extra-lib:extra-lib-value
     "added-path lib binding is accessible"))
  ;; ============================================
  ;; Cleanup: remove the temp helper file written into the script dir.
  ;; ============================================
  (let ((helper (concat script-dir "/app-helper.lisp")))
    (when (fs:exists? helper) (fs:delete helper))))
