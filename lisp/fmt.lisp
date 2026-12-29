;;; fmt.lisp --- command-line entry point for the lisp-fmt library.
;;;
;;; Usage:
;;;   ditty lisp/fmt.lisp -- file.lisp ...      # Format to stdout
;;;   ditty lisp/fmt.lisp -- -i file.lisp ...   # In-place edit
;;;
;;; The formatter itself is the `lisp-fmt` library (lisp/lisp-fmt.lisp);
;;; this script only parses arguments and dispatches. The script's own
;;; directory is on the load path, so (require 'lisp-fmt) finds it.
(require 'lisp-fmt)

(defun print-usage ()
  "Print usage information."
  (princ "Usage: ditty lisp/fmt.lisp -- [-i] file.lisp ...\n")
  (princ "  -i, --inplace  Edit files in place\n")
  (princ "  -h, --help     Show this help\n"))

(defun main ()
  "Main entry point - process command line arguments."
  (let ((args *command-line-args*)
        (inplace #f)
        (files '()))
    ;; Show usage if no arguments given
    (if (null? args)
      (print-usage)
      (progn
        ;; Parse arguments
        (do ((remaining args (cdr remaining))) ((null? remaining))
          (let ((arg (car remaining)))
            (cond
              ((or (string=? arg "-h") (string=? arg "--help")) (print-usage)
               (exit 0))
              ((string=? arg "-i") (set! inplace #t))
              ((string=? arg "--inplace") (set! inplace #t))
              (#t (set! files (cons arg files))))))
        ;; Process files (show usage if none given)
        (set! files (reverse files))
        (if (null? files)
          (print-usage)
          (do ((remaining files (cdr remaining))) ((null? remaining))
            (let ((file (car remaining)))
              (if inplace
                (lisp-fmt:format-file-inplace file)
                (princ (lisp-fmt:format-file file))))))))))

(main)
