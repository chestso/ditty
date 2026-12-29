;; Net module offline behavior: bindings, predicates, option validation and
;; error kinds. Loopback TCP/TLS behavior lives in tests/test_net.c.
(fs:load "tests/test-helpers.lisp")

;; The CLI grants the net module, and its names stay qualified.
(assert-true (bound? 'net:connect) "net:connect is bound")
(assert-true (bound? 'net:write) "net:write is bound")
(assert-true (bound? 'net:read) "net:read is bound")
(assert-true (bound? 'net:read-line) "net:read-line is bound")
(assert-true (bound? 'net:wait) "net:wait is bound")
(assert-true (bound? 'net:start-tls) "net:start-tls is bound")
(assert-true (bound? 'net:close) "net:close is bound")
(assert-true (bound? 'net:connection?) "net:connection? is bound")
(assert-true (bound? 'net:tls-backend) "net:tls-backend is bound")

(assert-false (bound? 'connect) "module names are not imported unqualified")

(assert-true (string? (documentation 'net:connect))
 "net:connect has a docstring")
(assert-true (string? (documentation 'net:wait))
 "net:wait has a docstring")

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
(assert-error (net:close 42) "net:close requires a net connection")
(assert-error (net:read 42) "net:read requires a net connection")
(assert-error (net:read-line 42) "net:read-line requires a net connection")
(assert-error (net:write 42 "x") "net:write requires a net connection")
(assert-error (net:start-tls 42) "net:start-tls requires a net connection")

;; net:wait validation and the empty-list timeout.
(assert-error (net:wait) "net:wait requires a list of handles")
(assert-error (net:wait 42 0) "handles must be a list")
(assert-error (net:wait (list 42) 0) "handles must be handles")
(assert-error (net:wait nil -1) "negative timeout signals")
(assert-error (net:wait nil "x") "non-integer timeout signals")
(assert-error (net:wait nil 0 0) "too many arguments signals")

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
