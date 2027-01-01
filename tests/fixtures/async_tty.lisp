;; Pipe stdin end-to-end test for async-io:tty-read-byte and the scheduler's
;; terminal wait branch. Reads two bytes then EOF (=> 65 66 nil) and prints
;; them on one line. Used by regression/async_tty_pipe.sh.
(require 'async)
(require 'async-io)

(use-package 'async)
(use-package 'async-io)

(define vals
  (run
   (lambda () (list (tty-read-byte) (tty-read-byte) (tty-read-byte)))))

(princ (format nil "~A ~A ~A~%" (car vals) (cadr vals) (caddr vals)))
