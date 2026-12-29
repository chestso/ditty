;; Mix princ and tty:write. Used by regression/terminal_output_pipe.sh to
;; check that the bytes arrive complete and in order: a princ before a
;; tty:write must not be overtaken, a long string and a string with
;; newlines must not be cut or reordered, and UTF-8 and escapes pass through.
(princ "a")

(tty:write "b")

(princ "c")

(tty:write (make-string 5000 #\x))
(tty:write (concat "l1\nl2" "é" "\033[0m"))
(tty:write "")

(princ "d")
