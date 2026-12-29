(fs:load "tests/test-helpers.lisp")

;; tty:write writes straight to the file descriptor. The bytes it emits
;; are checked end to end by regression/terminal_output_pipe.sh; this file
;; covers the return value and the argument checks. The empty string writes
;; nothing, so the test output stays clean.
(assert-equal "" (tty:write "")
 "tty:write returns the string it was given")

(assert-error (tty:write) "tty:write requires an argument")
(assert-error (tty:write 42) "tty:write rejects a number")
(assert-error (tty:write 'text) "tty:write rejects a symbol")
(assert-error (tty:write nil) "tty:write rejects nil")
(assert-error (tty:write "" "") "tty:write rejects extra arguments")
