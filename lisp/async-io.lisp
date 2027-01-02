;; Async I/O library: fiber-blocking wrappers around the granted http, net and
;; tty module operations.
;;
;; Each wrapper accepts the blocking builtin's exact argument list and keyword
;; options, first makes one non-blocking step (appending its own :timeout 0 or
;; :async override after the caller's options), and only then suspends the
;; calling fiber through `await` on the handle's readiness.  The underlying C
;; builtin validates every argument and produces every error object and
;; message; the Lisp layer never parses keywords or rewords errors.
;;
;; Usage:
;;   (require 'async)
;;   (require 'async-io)
;;   (use-package 'async)
;;   (use-package 'async-io)
;;   (run (lambda () (let ((s (http:open url)))
;;                     (unwind-protect (http-read s) (http:close s)))))
;;
;; Exported from the `async-io` package:
;;   http-request, http-response, http-read,
;;   net-connect, net-read, net-read-line, net-start-tls, net-write,
;;   tty-read-byte, tty-wait-resize.
;;
;; Stage 3 invariants kept visible here (with lisp/async.lisp):
;;   I1  Suspension is still only `%fiber-suspend!`; wrappers await handles
;;       through `await`'s promise wait path.
;;   I4  One block per turn: a wrapper's loop only awaits a handle; the
;;       scheduler blocks in at most one provider call per turn.
;;   I5  Readiness, not stepping: `await HANDLE` never runs an operation;
;;       the wrapper's `:timeout 0` call is the step.
;;   I6  Closed handles are ready; the next step raises the module's exact
;;       network-error :closed.
;;   I8  No grant is needed to load this library; a missing module is a
;;       program-error at the wrapper call that needs it.
;;   I9  Wrappers preserve the blocking API's values, error objects/messages,
;;       :timeout defaults and :timeout 0 single-step behavior.  C validation
;;       runs first; option overrides are appended (last value wins).
;;       net-write's first net:write-step is the synchronous validation/step;
;;       continuation steps use the connection's C-owned deadline.
;;   I10 net-connect and net-start-tls close the handle they own in
;;       unwind-protect unless the wrapper returns it successfully; streaming
;;       wrappers never close the caller's handle.  net-write closes the
;;       caller's connection only when an external unwind (fiber cancel,
;;       with-timeout, exit) interrupts a pending write, matching the C
;;       builtin's close-on-I/O-failure/timeout rule.
;;   I12 Loading or using this file pulls in no network/TLS/HTTP C symbols.
;;
;; Stage 4 invariants:
;;   I14 A pending write is never abandoned silently: C frees the pending
;;       buffer on close/cancel/fail/timeout, and net-write's unwind-protect
;;       closes the connection when an unwind skips the continuation step.
;;   I15 net-write close points match blocking net:write: timeout and socket
;;       errors close; a latched connect tombstone or net:cancel stays open.
;;
;; Stage 5 invariants:
;;   I9  http-request preserves http:request's values and exact error
;;       objects/messages; C validation runs first and the appended :async #t
;;       only selects the request-handle path.
;;   I15 http-request owns its request handle and always closes it
;;       (unwind-protect: success, error, timeout, cancellation, exit); the
;;       result alist is independent of the request.
(in-package "async-io")

(require 'async)

(export 'http-request
 'http-response
 'http-read
 'net-connect
 'net-read
 'net-read-line
 'net-start-tls
 'net-write
 'tty-read-byte
 'tty-wait-resize)

;; ---------------------------------------------------------------------------
;; Validation and option helpers
;; ---------------------------------------------------------------------------
(define (program-fail name message)
  (signal 'program-error (format nil "async-io:~A: ~A" name message)))

(define (proper-even-opts? opts)
  "Return #t when OPTS is a proper list of keyword/value pairs."
  (let loop ((rest opts))
    (cond
      ((null? rest) #t)
      ((not (pair? rest)) #f)
      ((not (pair? (cdr rest))) #f)
      (#t (loop (cddr rest))))))

;; Split ARGS into N leading positional values and the option tail.  Returns
;; (cons positionals opts) when ARGS has at least N elements and opts is a
;; proper even-length list; nil otherwise, so the wrapper passes the original
;; arguments to the C builtin and lets it raise the exact validation error.
(define (positional-and-opts args n)
  (let loop ((rest args)
             (i n)
             (pos nil))
    (cond
      ((= i 0)
       (if (proper-even-opts? rest) (cons (reverse pos) rest) nil))
      ((pair? rest) (loop (cdr rest) (- i 1) (cons (car rest) pos)))
      (#t nil))))

;; Value of the last :timeout option in OPTS, or DEFAULT when absent.  Does
;; not validate the value: the C parser has already checked it before the
;; first non-blocking step returned 'timeout (or will check it on its own).
(define (last-timeout opts default)
  (let loop ((rest opts)
             (found default))
    (cond
      ((null? rest) found)
      ((and (pair? rest) (pair? (cdr rest)))
       (let ((kw (car rest))
             (val (car (cdr rest))))
         (loop (cddr rest) (if (eq? kw :timeout) val found))))
      (#t found))))

;; Step OP with the caller's ARGS plus a trailing :timeout 0 until it stops
;; returning 'timeout, suspending on HANDLE between steps.  TIMEOUT is the
;; effective total-call budget: nil (wait forever), 0 (single step, no
;; suspension) or a positive integer number of milliseconds.  When ARGS has a
;; malformed option tail it is passed verbatim so the C builtin raises its
;; exact error before any I/O.
(define (stream-poll-loop op handle args timeout)
  (let* ((split (positional-and-opts args 1))
         (extended (if (null? split) args (append args (list :timeout 0))))
         (v (apply op extended)))
    (if (not (eq? v 'timeout))
      v
      (if (and (integer? timeout) (= timeout 0))
        v
        (let ((deadline (if (null? timeout) nil (+ (async::now) timeout))))
          (let loop ((v v))
            (if (not (eq? v 'timeout))
              v
              (let* ((rem
                      (if (null? deadline)
                        nil
                        (let ((left (- deadline (async::now))))
                          (if (< left 0) 0 left))))
                     (ready (async:await handle rem)))
                (if (eq? ready 'timeout)
                  'timeout
                  (loop (apply op extended)))))))))))

;; ---------------------------------------------------------------------------
;; HTTP wrappers
;; ---------------------------------------------------------------------------
(defun http-request (&rest args)
  "Perform an HTTP(S) request without blocking the scheduler; returns the
   result alist.
   Takes the same arguments and keyword options as http:request, including
   :async (which the wrapper overrides), and returns the same result alist or
   signals the same error objects and messages. The request handle this
   wrapper owns is always closed (silent cancel while in flight): on success,
   error, :timeout (the request's own inactivity budget), cancellation,
   with-timeout, exit or interrupt. The wrapper adds no total-call deadline:
   :timeout remains the engine inactivity budget (default 30000 ms; 0
   disables it, it is not a single-step mode). Requires the http module."
  (unless (bound? 'http:request)
    (program-fail "http-request" "the http module is not granted"))
  (let ((split (positional-and-opts args 1)))
    (if (null? split)
      (apply http:request args) ;; C raises http:request's exact error
      (let ((h (apply http:request (append args (list :async #t)))))
        (unwind-protect
          (let loop ()
            (let ((r (http:step h)))
              (if (eq? r :pending)
                (progn (async:await h) (loop))
                r)))
          (http:close h))))))

(defun http-response (&rest args)
  "Wait for an HTTP stream's status and headers; returns the response alist.
   Takes the same arguments as http:response (STREAM [:timeout MS]).
   :timeout omitted waits for the head (the request's own inactivity timeout
   still applies); 0 makes one non-blocking attempt and returns 'timeout when
   the head is not ready. Never closes the caller's stream. Requires the http
   module."
  (unless (bound? 'http:response)
    (program-fail "http-response" "the http module is not granted"))
  (let* ((split (positional-and-opts args 1))
         (timeout (if (null? split) nil (last-timeout (cdr split) nil))))
    (stream-poll-loop http:response (if (pair? args) (car args) nil) args
     timeout)))

(defun http-read (&rest args)
  "Wait for the next body chunk of an HTTP stream.
   Takes the same arguments as http:read (STREAM [:timeout MS]). Returns a
   string (text), a bytevector (:binary), nil at end of stream, or 'timeout.
   :timeout omitted waits for a chunk (the request's own inactivity timeout
   still applies); 0 makes one non-blocking attempt and returns 'timeout when
   nothing is ready. Never closes the caller's stream. Requires the http
   module."
  (unless (bound? 'http:read)
    (program-fail "http-read" "the http module is not granted"))
  (let* ((split (positional-and-opts args 1))
         (timeout (if (null? split) nil (last-timeout (cdr split) nil))))
    (stream-poll-loop http:read (if (pair? args) (car args) nil) args
     timeout)))

;; ---------------------------------------------------------------------------
;; Net wrappers
;; ---------------------------------------------------------------------------
(defun net-connect (&rest args)
  "Connect to HOST and PORT without blocking the scheduler; returns the
   connection handle.
   Takes the same arguments as net:connect (HOST PORT [:tls BOOL]
   [:server-name NAME] [:ca PEM] [:public-only BOOL] [:timeout MS] [:async
   BOOL]). The default timeout is 30000 ms. :timeout 0 runs the blocking
   builtin's one-step connect path (returning the handle or signalling the
   exact error). Otherwise the wrapper steps the async dial with net:step and
   suspends the fiber until the handle is ready; a failed, timed-out,
   cancelled, interrupted or exited dial closes the handle this wrapper owns.
   :async is overridden by the wrapper. Requires the net module."
  (unless (bound? 'net:connect)
    (program-fail "net-connect" "the net module is not granted"))
  (let ((split (positional-and-opts args 2)))
    (if (null? split)
      (apply net:connect args)
      (let* ((opts (cdr split))
             (timeout (last-timeout opts 30000)))
        (if (and (integer? timeout) (= timeout 0))
          (apply net:connect (append args (list :async nil)))
          (let ((c (apply net:connect (append args (list :async #t)))))
            (let ((ok #f))
              (unwind-protect
                (let loop ()
                  (if (eq? (net:step c) :connected)
                    (progn (set! ok #t) c)
                    (progn (async:await c) (loop))))
                (unless ok (net:close c))))))))))

(defun net-read (&rest args)
  "Wait for bytes from a net connection; returns a bytevector, nil at EOF,
   or 'timeout.
   Takes the same arguments as net:read (CONNECTION [:max N] [:timeout MS]).
   The default timeout is 30000 ms; :timeout 0 makes one non-blocking attempt
   and returns 'timeout when nothing is ready. Never closes the connection
   (except through the underlying builtin's own socket-error behavior).
   Requires the net module."
  (unless (bound? 'net:read)
    (program-fail "net-read" "the net module is not granted"))
  (let* ((split (positional-and-opts args 1))
         (timeout (if (null? split) 30000 (last-timeout (cdr split) 30000))))
    (stream-poll-loop net:read (if (pair? args) (car args) nil) args
     timeout)))

(defun net-read-line (&rest args)
  "Wait for a line from a net connection; returns a string, nil at EOF, or
   'timeout.
   Takes the same arguments as net:read-line (CONNECTION [:timeout MS]).
   The default timeout is 30000 ms; :timeout 0 makes one non-blocking attempt
   and returns 'timeout when no complete line is ready. A partial line is
   kept in the connection across timeouts. Never closes the connection.
   Requires the net module."
  (unless (bound? 'net:read-line)
    (program-fail "net-read-line" "the net module is not granted"))
  (let* ((split (positional-and-opts args 1))
         (timeout (if (null? split) 30000 (last-timeout (cdr split) 30000))))
    (stream-poll-loop net:read-line (if (pair? args) (car args) nil) args
     timeout)))

(defun net-start-tls (&rest args)
  "Upgrade a net connection to TLS without blocking the scheduler; returns
   the connection handle.
   Takes the same arguments as net:start-tls (CONNECTION [:server-name NAME]
   [:ca PEM] [:timeout MS] [:async BOOL]). The default timeout is 30000 ms;
   :timeout 0 runs the blocking builtin's one-step handshake path. Otherwise
   a pending connect is finished cooperatively with await/net:step and the
   handshake is started with :async #t; from then on a failed, timed-out,
   cancelled, interrupted or exited handshake closes the handle. Pre-handshake
   validation and plaintext-guard errors leave the handle open. :async is
   overridden by the wrapper. Requires the net module."
  (unless (bound? 'net:start-tls)
    (program-fail "net-start-tls" "the net module is not granted"))
  (let ((split (positional-and-opts args 1)))
    (if (null? split)
      (apply net:start-tls args)
      (let* ((c (car (car split)))
             (opts (cdr split))
             (timeout (last-timeout opts 30000)))
        (if (and (integer? timeout) (= timeout 0))
          (apply net:start-tls (append args (list :async nil)))
          (progn
            ;; Finish a pending connect without blocking the scheduler loop;
            ;; net:step raises its latched connect error exactly like the
            ;; blocking builtin's require_connected, leaving the handle open.
            (when (and (net:connection? c) (net:connecting? c))
              (let loop ()
                (async:await c)
                (if (eq? (net:step c) :connecting)
                  (loop)
                  #t)))
            ;; Validation and STARTTLS plaintext guards still raise here,
            ;; before any handshake, and leave the handle open.
            (let ((handle
                   (apply net:start-tls (append args (list :async #t)))))
              ;; From here the handshake has started: a non-success exit
              ;; closes the handle.
              (let ((ok #f))
                (unwind-protect
                  (let loop ()
                    (if (eq? (net:step handle) :connected)
                      (progn (set! ok #t) handle)
                      (progn (async:await handle) (loop))))
                  (unless ok (net:close handle)))))))))))

(defun net-write (&rest args)
  "Write bytes to a net connection without blocking the scheduler; returns
   the number of bytes written.
   Takes the same arguments as net:write (CONNECTION DATA [:timeout MS]) and
   signals the same error objects and messages. The default timeout is 30000
   ms; :timeout 0 performs the blocking builtin's single non-blocking attempt
   (bytes written, or close + :timeout). The first step runs synchronously;
   while the write is pending the wrapper awaits the connection, driven by
   socket writability or the C-owned write deadline. A timeout or socket
   error closes the connection like net:write; a latched connect failure or
   net:cancel leaves the handle open as a tombstone. Cancelling the fiber,
   with-timeout or exit closes the connection (a partial write cannot be
   abandoned). Requires the net module."
  (unless (bound? 'net:write-step)
    (program-fail "net-write" "the net module is not granted"))
  (let ((split (positional-and-opts args 2)))
    ;; Malformed options/no data: C raises net:write's exact error. One
    ;; argument would be net:write-step's continuation form, so the
    ;; missing-data shape goes to net:write, which fails in validation before
    ;; any I/O.
    (if (null? split)
      (if (< (length args) 2)
        (apply net:write args)
        (apply net:write-step args))
      (let ((conn (car (car split)))
            (pending #f))
        (unwind-protect
          (let loop ((r (apply net:write-step args)))
            (if (not (eq? r :pending))
              r
              (progn (set! pending #t) (async:await conn)
                (set! pending #f)
                (loop (net:write-step conn)))))
          (when pending (net:close conn)))))))

;; ---------------------------------------------------------------------------
;; Terminal wrappers
;; ---------------------------------------------------------------------------
(defun tty-read-byte ()
  "Wait for one byte of terminal input and return it as an integer, or nil at
   EOF. Suspends the calling fiber through the scheduler's :input wait; use
   with-timeout for a bounded wait. Requires the tty module."
  (unless (bound? 'tty:wait)
    (program-fail "tty-read-byte" "the tty module is not granted"))
  (let loop ()
    (if (tty:input-available?)
      (tty:read-byte-timeout 0)
      (progn (async::await-tty :input) (loop)))))

(defun tty-wait-resize ()
  "Wait for the next terminal resize and return #t (immediately when one is
   already pending). Suspends the calling fiber through the scheduler's
   :resize wait; use with-timeout for a bounded wait. Requires the tty
   module."
  (unless (bound? 'tty:wait)
    (program-fail "tty-wait-resize" "the tty module is not granted"))
  (if (tty:resized?)
    #t
    (progn (async::await-tty :resize) #t)))

(provide 'async-io)
