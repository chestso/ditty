;; Filesystem Builtin Tests
(fs:load "tests/test-helpers.lisp")

;; ============================================================================
;; getenv Tests
;; ============================================================================
(assert-error (os:getenv) "getenv requires an argument")
(assert-error (os:getenv 42) "getenv requires a string")

;; HOME/USERPROFILE should be set on any test environment
(define home-dir (or (os:getenv "HOME") (os:getenv "USERPROFILE")))

(assert-true (string? home-dir) "home dir env is a string")
(assert-true (> (length home-dir) 0) "home dir env is non-empty")

;; Nonexistent variable returns nil
(assert-nil (os:getenv "DITTY_NONEXISTENT_VAR_12345")
 "nonexistent var returns nil")

;; ============================================================================
;; data-directory Tests
;; ============================================================================
(assert-error (fs:data-directory) "data-directory requires an argument")
(assert-error (fs:data-directory 42) "data-directory requires a string")

(define dd (fs:data-directory "test-app"))

(assert-true (string? dd) "data-directory returns a string")
(assert-true (string-contains? dd "test-app")
 "data-directory contains app name")
;; On Windows, data-directory uses LOCALAPPDATA/APPDATA which may use
;; different path style than HOME, so check the appropriate base dir.
(define dd-base (or (os:getenv "LOCALAPPDATA") (os:getenv "APPDATA") home-dir))

(assert-true (string-prefix? dd-base dd)
 "data-directory starts with expected base dir")

;; ============================================================================
;; config-directory Tests
;; ============================================================================
(assert-error (fs:config-directory) "config-directory requires an argument")
(assert-error (fs:config-directory 42) "config-directory requires a string")

(define cd (fs:config-directory "test-app"))

(assert-true (string? cd) "config-directory returns a string")
(assert-true (string-contains? cd "test-app")
 "config-directory contains app name")

(define cd-base (or (os:getenv "APPDATA") home-dir))

(assert-true (string-prefix? cd-base cd)
 "config-directory starts with expected base dir")

;; ============================================================================
;; file-exists? Tests
;; ============================================================================
(assert-error (fs:exists?) "file-exists? requires an argument")
(assert-error (fs:exists? 42) "file-exists? requires a string")

;; Home directory exists
(assert-true (fs:exists? home-dir) "home directory exists")

;; Nonexistent path returns nil
(assert-nil (fs:exists? (concat home-dir "/no/such/path/ditty-test-12345"))
 "nonexistent path returns nil")

;; ============================================================================
;; mkdir Tests
;; ============================================================================
(assert-error (fs:mkdir) "mkdir requires an argument")
(assert-error (fs:mkdir 42) "mkdir requires a string")

;; Create a temp directory with nested subdirs
(define temp-base (fs:temp-directory))

(define test-dir (concat temp-base "/ditty-test/nested/dir"))

(assert-true (fs:mkdir test-dir) "mkdir creates nested directories")
(assert-true (fs:exists? test-dir) "created directory exists")
;; Idempotent — succeeds if directory already exists
(assert-true (fs:mkdir test-dir) "mkdir succeeds on existing directory")

;; delete-directory tests
(assert-error (fs:delete test-dir) "delete-file refuses directories")

(assert-true (eq? (fs:delete-directory test-dir) nil)
 "delete-directory removes empty dir")

(assert-nil (fs:exists? test-dir) "deleted directory no longer exists")

;; delete-directory :recursive removes non-empty dirs
(fs:mkdir test-dir)
(fs:mkdir (concat temp-base "/ditty-test/nested/dir2"))

(assert-true (fs:exists? (concat temp-base "/ditty-test/nested/dir2"))
 "subdir exists")

(fs:delete-directory (concat temp-base "/ditty-test/nested") :recursive)

(assert-nil (fs:exists? (concat temp-base "/ditty-test/nested"))
 "recursive delete removed nested dir")

;; Clean up
(fs:delete-directory (concat temp-base "/ditty-test") :recursive)

;; ============================================================================
;; temporary-file-directory Tests
;; ============================================================================
(assert-true (string? (fs:temp-directory))
 "temporary-file-directory returns a string")
(assert-true (> (length (fs:temp-directory)) 0)
 "temporary-file-directory is non-empty")
(assert-true (fs:directory? (fs:temp-directory))
 "temporary-file-directory is an existing directory")

;; ============================================================================
;; make-temp-file Tests
;; ============================================================================
(assert-error (fs:make-temp-file) "make-temp-file requires an argument")
(assert-error (fs:make-temp-file 42) "make-temp-file requires a string prefix")

;; Basic temp file creation
(define tmp1 (fs:make-temp-file "ditty-test-"))

(assert-true (string? tmp1) "make-temp-file returns a string")
(assert-true (fs:exists? tmp1) "make-temp-file creates an existing file")
(assert-true (not (fs:directory? tmp1))
 "make-temp-file creates a regular file")
(assert-true (string-contains? tmp1 "ditty-test-")
 "make-temp-file path contains prefix")

(fs:delete tmp1)

(assert-nil (fs:exists? tmp1) "temp file cleaned up by delete-file")

;; Temp file with empty prefix
(define tmp2 (fs:make-temp-file ""))

(assert-true (fs:exists? tmp2) "make-temp-file works with empty prefix")

(fs:delete tmp2)

;; Temp directory creation with :directory keyword
(define tmpdir1 (fs:make-temp-file "ditty-dir-" :directory))

(assert-true (string? tmpdir1)
 "make-temp-file with :directory returns a string")
(assert-true (fs:exists? tmpdir1)
 "make-temp-file with :directory creates existing path")
(assert-true (fs:directory? tmpdir1)
 "make-temp-file with :directory creates a directory")
(assert-true (string-contains? tmpdir1 "ditty-dir-")
 "make-temp-file :directory path contains prefix")

(fs:delete-directory tmpdir1 :recursive)

(assert-nil (fs:exists? tmpdir1)
 "temp directory cleaned up by delete-directory")

(print "All tests passed!")
