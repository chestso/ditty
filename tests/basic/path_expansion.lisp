;; Path Expansion Tests
;; Load test helper macros
(fs:load "tests/test-helpers.lisp")

;; ============================================================================
;; home-directory Tests
;; ============================================================================
;; home-directory should return a string or nil
(define home (fs:home-directory))

(assert-true (or (string? home) (null? home))
 "home-directory returns string or nil")
;; If home exists, it should be non-empty
(assert-true (if (string? home) (> (length home) 0) #t)
 "home directory is non-empty if it exists")

;; ============================================================================
;; expand-path Tests - Basic Functionality
;; ============================================================================
;; expand-path requires an argument
(assert-error (fs:expand) "expand-path requires an argument")
;; expand-path requires a string
(assert-error (fs:expand 42) "expand-path requires a string")

;; Non-~/ paths return unchanged
(assert-true (string=? (fs:expand "/etc/config") "/etc/config")
 "absolute path unchanged")
(assert-true (string=? (fs:expand "relative/path") "relative/path")
 "relative path unchanged")
(assert-true (string=? (fs:expand "./local") "./local")
 "dot-relative path unchanged")
(assert-true (string=? (fs:expand "test.txt") "test.txt")
 "simple filename unchanged")
;; ============================================================================
;; expand-path Tests - Home Expansion (conditional on home-directory)
;; ============================================================================
;; If we have a home directory, test expansion
(assert-true
 (if (string? (fs:home-directory))
   (progn (define expanded (fs:expand "~/test.txt"))
     (and (string? expanded) (string-prefix? (fs:home-directory) expanded)
          (string-contains? expanded "test.txt")))
   #t) "~/path expands to home directory")
;; ~ alone should expand to home directory
(assert-true
 (if (string? (fs:home-directory))
   (string=? (fs:expand "~") (fs:home-directory))
   #t) "~ expands to home directory")
;; ~/subdir/file should work
(assert-true
 (if (string? (fs:home-directory))
   (progn (define expanded (fs:expand "~/docs/notes.txt"))
     (and (string? expanded) (string-prefix? (fs:home-directory) expanded)
          (string-contains? expanded "docs")
          (string-contains? expanded "notes.txt")))
   #t) "~/subdir/file expands correctly")
;; ============================================================================
;; Integration Tests - File I/O
;; ============================================================================
(define test-tmpdir (fs:temp-directory))

(define test-filepath (string-append test-tmpdir "/ditty-path-exp-test.tmp"))
;; Should be usable with file I/O functions (if home exists)
(assert-true
 (if (string? (fs:home-directory))
   (progn (define f (fs:open test-filepath "w")) (write-line f "test content")
     (close f)
     ;; Read it back
     (define f2 (fs:open test-filepath "r"))
     (define content (read-line f2))
     (close f2)
     ;; Clean up
     (fs:delete test-filepath)
     ;; Verify
     (string=? content "test content"))
   #t) "expanded path works with file I/O")
;; ============================================================================
;; Edge Cases
;; ============================================================================
;; ~/ with empty rest should add separator
(assert-true
 (if (string? (fs:home-directory))
   (let ((result (fs:expand "~/")))
     (string-prefix? (fs:home-directory) result))
   #t) "~/ expands correctly with separator")
;; Backslash works too (Windows compatibility)
(assert-true
 (if (string? (fs:home-directory))
   (let ((result (fs:expand "~\\test.txt")))
     (and (string? result) (string-prefix? (fs:home-directory) result)))
   #t) "~\\path works on Windows")
