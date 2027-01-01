;; HTTP module offline behavior: bindings, option validation, error kinds
;; and read-json from a string port. Loopback HTTP behavior lives in
;; tests/test_http_lisp.c.
(fs:load "tests/test-helpers.lisp")

;; The CLI grants the http module, and its names stay qualified.
(assert-true (bound? 'http:request) "http:request is bound")
(assert-true (bound? 'http:open) "http:open is bound")
(assert-true (bound? 'http:response) "http:response is bound")
(assert-true (bound? 'http:read) "http:read is bound")
(assert-true (bound? 'http:close) "http:close is bound")
(assert-true (bound? 'http:cancel) "http:cancel is bound")

(assert-false (bound? 'request) "module names are not imported unqualified")

(assert-true (string? (documentation 'http:request))
 "http:request has a docstring")
(assert-true (string? (documentation 'http:cancel))
 "http:cancel has a docstring")

;; Argument validation.
(assert-error (http:request) "http:request requires a URL")
(assert-error (http:request 42) "URL must be a string")
(assert-error (http:request "http://x" :bogus 1) "unknown keyword signals")
(assert-error (http:request "http://x" :timeout)
 "missing keyword value signals")
(assert-error (http:request "http://x" :timeout -1) "negative timeout signals")
(assert-error (http:request "http://x" :timeout "5")
 "non-integer timeout signals")
(assert-error (http:request "http://x" :body 42)
 ":body must be a string or bytevector")
(assert-error (http:request "http://x" :headers 42)
 ":headers must be a list of string pairs")
(assert-error (http:request "http://x" :output 42)
 ":output must be an open output stream")
(assert-error (http:request "http://x" :output (open-input-string "x"))
 "input string port is not an output stream")
(assert-error (http:open) "http:open requires a URL")
(assert-error (http:open 42) "http:open URL must be a string")
(assert-error (http:close 42) "http:close requires an http stream")
(assert-error (http:cancel 42) "http:cancel requires an http stream")
(assert-error (http:cancel) "http:cancel requires an argument")
(assert-error (http:read 42) "http:read requires an http stream")
(assert-error (http:response 42) "http:response requires an http stream")

;; Invalid URLs signal network-error with :url.
(assert-equal ':url
 (condition-case e (http:request "not-a-url")
   (network-error (error-data e)))
 "invalid URL signals network-error :url")
(assert-equal ':url
 (condition-case e (http:open "not-a-url")
   (network-error (error-data e)))
 "http:open rejects an invalid URL immediately")

;; :public-only refuses loopback before connecting.
(assert-equal ':socket
 (condition-case e (http:request "http://127.0.0.1:1/" :public-only #t)
   (network-error (error-data e)))
 "loopback refused under :public-only")

;; :timeout validation on the streaming calls.
(define v (http:open "http://127.0.0.1:1/"))

(assert-error (http:response v :timeout "x")
 ":timeout must be an integer on http:response")
(assert-error (http:response v :timeout -1)
 "negative :timeout rejected on http:response")
(assert-error (http:response v :bogus 1)
 "unknown keyword rejected on http:response")
(assert-error (http:read v :timeout)
 "missing :timeout value rejected on http:read")
(assert-error (http:read v :bogus 1)
 "unknown keyword rejected on http:read")

(http:close v)

;; A closed stream stays closed; close is idempotent.
(define s (http:open "http://127.0.0.1:1/"))

(assert-nil (http:close s) "http:close returns nil")
(assert-nil (http:close s) "http:close is idempotent")

(assert-equal ':closed
 (condition-case e (http:read s)
   (network-error (error-data e)))
 "reading a closed stream signals :closed")
(assert-equal ':closed
 (condition-case e (http:response s)
   (network-error (error-data e)))
 "response on a closed stream signals :closed")
(assert-equal ':closed
 (condition-case e (http:cancel s)
   (network-error (error-data e)))
 "cancel on a closed stream signals :closed")

;; A failed stream keeps its outcome: cancel is a no-op and the original
;; error is still what operations report.
(define f (http:open "http://127.0.0.1:1/"))

(assert-equal ':socket
 (condition-case e (http:response f :timeout 1000)
   (network-error (error-data e)))
 "connect refused signals :socket")

(assert-nil (http:cancel f) "cancel of a finished stream returns nil")

(assert-equal ':socket
 (condition-case e (http:read f)
   (network-error (error-data e)))
 "a finished stream's error is not overwritten by cancel")

(http:close f)

;; read-json accepts an input string port and consumes its source.
(define p (open-input-string "{\"name\": \"Alice\", \"age\": 30}"))

(define obj (read-json p))

(assert-equal "Alice" (hash-ref obj "name") "read-json string port object")
(assert-equal 30 (hash-ref obj "age") "read-json string port number")

(assert-true (port-eof? p) "read-json consumes the string port")

(assert-equal 42 (read-json (open-input-string "42"))
 "read-json string port scalar")
(assert-equal "hi" (read-json (open-input-string "\"hi\""))
 "read-json string port string")

(assert-error (read-json (open-output-string))
 "read-json rejects an output string port")
