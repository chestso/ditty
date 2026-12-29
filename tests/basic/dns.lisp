;; DNS module (granted by the CLI), address classification and resolve.
(fs:load "tests/test-helpers.lisp")

;; The CLI grants the dns module, and its names stay qualified.
(assert-true (bound? 'dns:resolve) "dns:resolve is bound")
(assert-true (bound? 'dns:flush) "dns:flush is bound")
(assert-true (bound? 'dns:public?) "dns:public? is bound")

(assert-false (bound? 'resolve) "module names are not imported unqualified")

(assert-true (string? (documentation 'dns:resolve))
 "dns:resolve has a docstring")

;; Address classification.
(assert-true (dns:public? "8.8.8.8") "8.8.8.8 is public")
(assert-true (dns:public? "2606:4700:4700::1111") "public IPv6 is public")

(assert-false (dns:public? "10.0.0.1") "private IPv4 is not public")
(assert-false (dns:public? "127.0.0.1") "loopback is not public")
(assert-false (dns:public? "192.168.1.1") "192.168 is not public")
(assert-false (dns:public? "169.254.169.254") "link-local is not public")
(assert-false (dns:public? "::1") "IPv6 loopback is not public")
(assert-false (dns:public? "[::1]") "bracketed IPv6 loopback is not public")
(assert-false (dns:public? "not-an-address") "invalid text is not public")
(assert-false (dns:public? "") "empty text is not public")

(assert-error (dns:public? 42) "dns:public? requires a string")

;; Numeric resolution exercises the cache without touching the network.
(assert-equal '("127.0.0.1") (dns:resolve "127.0.0.1")
 "numeric resolve returns the address")
(assert-equal '("127.0.0.1") (dns:resolve "127.0.0.1" :family :v4)
 ":family :v4 filters to IPv4")

(assert-nil (dns:resolve "127.0.0.1" :family :v6)
 ":family :v6 has no match for an IPv4 literal")

(assert-equal '("127.0.0.1") (dns:resolve "127.0.0.1" :fresh #t)
 ":fresh skips the cached answer")

(assert-nil (dns:flush) "dns:flush returns nil")

(assert-error (dns:resolve "127.0.0.1" :family :v9)
 "unknown :family value signals")
(assert-error (dns:resolve "127.0.0.1" :bogus #t)
 "unknown keyword signals")

;; Resolution failures signal network-error with error-data :dns.
(define dns-err nil)

(condition-case e (dns:resolve "")
  (network-error (set! dns-err e)))

(assert-true (error? dns-err) "empty host signals network-error")

(assert-equal 'network-error (error-type dns-err)
 "network-error type is preserved")

(assert-true (eq? :dns (error-data dns-err))
 "network-error data is the :dns keyword")

(assert-equal 'caught
 (condition-case e (dns:resolve "bücher..example")
   (network-error 'caught))
 "invalid encoded host signals network-error")
(assert-equal 'caught
 (condition-case e (dns:resolve "127.0.0.1" :family)
   (program-error 'caught))
 "missing keyword value signals program-error")
