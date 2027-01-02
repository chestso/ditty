;; Net module offline behavior: bindings, predicates, option validation and
;; error kinds. Loopback TCP/TLS behavior lives in tests/test_net.c.
(fs:load "tests/test-helpers.lisp")

;; The CLI grants the net module, and its names stay qualified.
(assert-true (bound? 'net:connect) "net:connect is bound")
(assert-true (bound? 'net:write) "net:write is bound")
(assert-true (bound? 'net:write-step) "net:write-step is bound")
(assert-true (bound? 'net:read) "net:read is bound")
(assert-true (bound? 'net:read-line) "net:read-line is bound")
(assert-true (bound? 'net:wait) "net:wait is bound")
(assert-true (bound? 'net:step) "net:step is bound")
(assert-true (bound? 'net:start-tls) "net:start-tls is bound")
(assert-true (bound? 'net:connecting?) "net:connecting? is bound")
(assert-true (bound? 'net:cancel) "net:cancel is bound")
(assert-true (bound? 'net:close) "net:close is bound")
(assert-true (bound? 'net:connection?) "net:connection? is bound")
(assert-true (bound? 'net:tls-backend) "net:tls-backend is bound")

(assert-false (bound? 'connect) "module names are not imported unqualified")

(assert-true (string? (documentation 'net:connect))
 "net:connect has a docstring")
(assert-true (string? (documentation 'net:wait))
 "net:wait has a docstring")
(assert-true (string? (documentation 'net:step))
 "net:step has a docstring")
(assert-true (string? (documentation 'net:write-step))
 "net:write-step has a docstring")
(assert-true (string? (documentation 'net:connecting?))
 "net:connecting? has a docstring")
(assert-true (string? (documentation 'net:cancel))
 "net:cancel has a docstring")

;; tls-backend reports "mbedtls" or nil when built without TLS.
(define backend (net:tls-backend))

(assert-true (or (null? backend) (string=? "mbedtls" backend))
 "net:tls-backend is mbedtls or nil")

;; connection? is a type predicate.
(assert-nil (net:connection? 42) "connection? rejects an integer")
(assert-nil (net:connection? "net") "connection? rejects a string")
(assert-nil (net:connection? nil) "connection? rejects nil")

(assert-error (net:connection?) "connection? requires an argument")

;; Argument validation.
(assert-error (net:connect) "net:connect requires a host and port")
(assert-error (net:connect "127.0.0.1") "net:connect requires a port")
(assert-error (net:connect 123 80) "host must be a string")
(assert-error (net:connect "127.0.0.1" "80") "port must be an integer")
(assert-error (net:connect "127.0.0.1" 0) "port 0 is invalid")
(assert-error (net:connect "127.0.0.1" 65536) "port above 65535 is invalid")
(assert-error (net:connect "127.0.0.1" 80 :bogus #t) "unknown keyword signals")
(assert-error (net:connect "127.0.0.1" 80 :timeout)
 "missing keyword value signals")
(assert-error (net:connect "127.0.0.1" 80 :timeout -1)
 "negative timeout signals")
(assert-error (net:connect "127.0.0.1" 80 :timeout "5")
 "non-integer timeout signals")
(assert-error (net:connecting?) "net:connecting? requires an argument")
(assert-error (net:connecting? 42) "net:connecting? requires a net connection")
(assert-error (net:cancel) "net:cancel requires an argument")
(assert-error (net:cancel 42) "net:cancel requires a net connection")
(assert-error (net:close 42) "net:close requires a net connection")
(assert-error (net:read 42) "net:read requires a net connection")
(assert-error (net:read-line 42) "net:read-line requires a net connection")
(assert-error (net:write 42 "x") "net:write requires a net connection")
(assert-error (net:start-tls 42) "net:start-tls requires a net connection")

;; net:write-step validation uses net:write's messages; the continuation form
;; needs a pending write.
(assert-error (net:write-step) "net:write-step requires a connection and data")
(assert-error (net:write-step 42 "x")
 "net:write-step requires a net connection")

(assert-equal "net:write requires a net connection"
 (condition-case e (net:write-step 42 "x")
   (type-error (error-message e)))
 "net:write-step non-connection message matches net:write")

(assert-error (net:write-step 42) "net:write-step requires a net connection")

(define ws-open (net:connect "127.0.0.1" 1 :async #t :timeout 0))

(assert-equal "net:write: data must be a string or bytevector"
 (condition-case e (net:write-step ws-open 42)
   (type-error (error-message e)))
 "net:write-step data type message matches net:write")
(assert-equal 0 (net:write-step ws-open "")
 "empty write-step data returns 0 without pending state")
(assert-equal "net:write-step: no write is pending"
 (condition-case e (net:write-step ws-open)
   (program-error (error-message e)))
 "continuation without a pending write signals")

(net:close ws-open)

(assert-equal :closed
 (condition-case e (net:write-step ws-open "x")
   (network-error (error-data e)))
 "write-step on a closed handle signals :closed")

;; net:wait validation and the empty-list timeout.
(assert-error (net:wait) "net:wait requires a list of handles")
(assert-error (net:wait 42 0) "handles must be a list")
(assert-error (net:wait (list 42) 0) "handles must be handles")
(assert-error (net:wait nil -1) "negative timeout signals")
(assert-error (net:wait nil "x") "non-integer timeout signals")
(assert-error (net:wait nil 0 0) "too many arguments signals")

;; net:step validation.
(assert-error (net:step) "net:step requires an argument")
(assert-error (net:step 42) "net:step requires a net connection")

(assert-equal 'type-error
 (condition-case e (net:step 42) (error (error-type e)))
 "net:step rejects a non-connection with type-error")

(assert-nil (net:wait nil 0) "net:wait with no handles times out")

;; Network errors carry a kind keyword in error-data.
(define net-err nil)

(condition-case e (net:connect "" 80)
  (network-error (set! net-err e)))

(assert-true (error? net-err) "empty host signals network-error")

(assert-equal 'network-error (error-type net-err)
 "connect failure type is network-error")

(assert-true (eq? :dns (error-data net-err))
 "empty host error kind is :dns")

;; Malformed labels fail IDN encoding (kind :dns).
(assert-equal ':dns
 (condition-case e (net:connect "a..b" 80)
   (network-error (error-data e)))
 "invalid host name signals :dns")

;; :public-only filters loopback before dialing (no server is needed).
(assert-equal ':socket
 (condition-case e (net:connect "127.0.0.1" 1 :public-only #t)
   (network-error (error-data e)))
 "loopback refused under :public-only")

;; Without a TLS backend, asking for TLS fails before connecting.
(if (null? backend)
  (assert-equal ':tls
   (condition-case e (net:connect "127.0.0.1" 1 :tls #t)
     (network-error (error-data e)))
   "TLS request without backend signals :tls")
  (assert-equal "mbedtls" backend "TLS backend name when compiled in"))

;; :async returns a connecting handle without any I/O; closing it ends that
;; state and cancel/read on the closed handle signal :closed.
(define ac (net:connect "127.0.0.1" 1 :async #t))

(assert-true (net:connection? ac) ":async returns a connection handle")
(assert-true (net:connecting? ac) ":async handle starts connecting")

(assert-nil (net:close ac) "closing an async handle returns nil")
(assert-nil (net:connecting? ac) "a closed handle is not connecting")

(assert-equal ':closed
 (condition-case e (net:cancel ac)
   (network-error (error-data e)))
 "cancel on a closed handle signals :closed")
(assert-equal ':closed
 (condition-case e (net:read ac)
   (network-error (error-data e)))
 "read on a closed handle signals :closed")
(assert-equal ':closed
 (condition-case e (net:step ac)
   (network-error (error-data e)))
 "step on a closed handle signals :closed")

;; A refused async dial latches :socket: the handle is a tombstone that every
;; operation reports and cancel does not overwrite until it is closed. The
;; refusal is asynchronous and slower on some systems (Windows retries the
;; SYN), so wait on the clock rather than a fixed number of turns.
(define rc (net:connect "127.0.0.1" 1 :async #t :timeout 10000))

(define refused
  (let loop ((t0 (current-time-ms)))
    (if (>= (- (current-time-ms) t0) 6000)
      'still-connecting
      (let ((r
             (condition-case e (net:read rc :max 10 :timeout 0)
               (network-error (error-data e)))))
        (if (eq? r 'timeout)
          (progn (net:wait (list rc) 20) (loop t0))
          r)))))

(assert-equal ':socket refused "refused async dial signals :socket")

(assert-nil (net:connecting? rc) "a failed dial is no longer connecting")
(assert-nil (net:cancel rc) "cancel does not overwrite a latched error")

(assert-equal ':socket
 (condition-case e (net:read rc)
   (network-error (error-data e)))
 "the latched error persists until close")
(assert-equal ':socket
 (condition-case e (net:step rc)
   (network-error (error-data e)))
 "net:step reports the latched error without changing it")

(assert-nil (net:connecting? rc)
 "net:step leaves a terminal handle terminal")
(assert-nil (net:close rc) "closing the tombstone frees it")
