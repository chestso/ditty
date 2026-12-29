;; Print one "name|" per key event. Used by regression/terminal_utf8_pipe.sh
;; to exercise the real tty:read-byte/tty:wait path over a pipe.
(require 'terminal)

(use-package 'terminal)

(event-loop
 (lambda (ev)
   (when (terminal:key-event? ev) (princ (terminal:key-name ev))
     (princ "|")))
 '((:probe)))
