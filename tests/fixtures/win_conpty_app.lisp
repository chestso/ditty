;; win_conpty_app.lisp - fixture for test_win_conpty.c.
;;
;; Runs ditty's terminal event loop under a ConPTY-backed Windows console and
;; logs one marker line per event to the file named by DITTY_WIN_CONPTY_LOG,
;; quitting on the "q" key. The C test drives the pty input (arrow keys, text,
;; Ctrl+C, a resize) and asserts on the log, so the log format is its API:
;;   SIZE <rows . cols>, TTYP <#t>, EVENT caps, EVENT key <name>,
;;   EVENT resize <rows> <cols>, BYE.
(require 'terminal)
(use-package 'terminal)

(define out (open (getenv "DITTY_WIN_CONPTY_LOG") "w"))
(define (say s) (write-string out s) (write-string out "\n"))

(say (format #f "SIZE ~a" (terminal-size)))
(say (format #f "TTYP ~a" (terminal-tty-p)))

(terminal-event-loop
 (lambda (ev)
   (cond
     ((terminal-key-event? ev)
      (say (format #f "EVENT key ~a" (terminal-key-name ev))))
     ((terminal-mouse-event? ev) (say "EVENT mouse"))
     ((terminal-focus-event? ev) (say "EVENT focus"))
     ((eq? (cdr (assoc 'type ev)) 'resize)
      (say (format #f "EVENT resize ~a ~a"
                   (cdr (assoc 'rows ev)) (cdr (assoc 'cols ev)))))
     ((eq? (cdr (assoc 'type ev)) 'capabilities) (say "EVENT caps"))
     (t (say "EVENT other")))
   (if (and (terminal-key-event? ev) (equal? (terminal-key-name ev) "q"))
     'stop
     nil))
 nil)

(say "BYE")
(close out)
