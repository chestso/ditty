;; Package namespaces: isolation, private/exported access, use-package,
;; sealed core/modules, per-binding docs, and package-aware macro hygiene.
(fs:load "tests/test-helpers.lisp")

;; ===========================================
;; Two packages may define the same name
;; ===========================================
(in-package 'ns-a)

(use-package 'user)

(define shared 'a)

(define (who) 'a)

(export 'shared 'who)

(in-package 'ns-b)

(use-package 'user)

(define shared 'b)

(define (who) 'b)

(export 'shared 'who)

(assert-equal 'b shared "each package sees its own binding")
(assert-equal 'a ns-a:shared
 "pkg:name reads the other package's exported value")
(assert-equal 'b ns-b:shared "pkg:name reads the own package's exported value")
(assert-equal 'a (ns-a:who) "exported function resolves in its package")
(assert-equal 'b (who) "unqualified function resolves in the code's package")

(in-package 'user)

(assert-nil (bound? 'shared) "neither package's name leaks into user")

(assert-equal 'a ns-a:shared "qualified access works from user")
(assert-equal 'b ns-b:shared "qualified access works for the other package")

;; ===========================================
;; Names are private unless exported
;; ===========================================
(in-package 'ns-a)

(define secret 42)

(define (internal) 'hidden)

(define public 7)

(define public-fn (lambda () 'public))

(export 'public 'public-fn)

(in-package 'user)

(assert-true (bound? 'ns-a:public) "pkg:name sees an exported value")
(assert-true (bound? 'ns-a:public-fn) "pkg:name sees an exported function")

(assert-nil (bound? 'ns-a:secret) "pkg:name refuses a private value")
(assert-nil (bound? 'ns-a:internal) "pkg:name refuses a private function")

(assert-error (eval 'ns-a:secret)
 "reading a private name with pkg:name signals")
(assert-error (eval '(ns-a:internal))
 "calling a private function with pkg:name signals")

(assert-equal 42 ns-a::secret "pkg::name reaches a private value")
(assert-equal 'hidden (ns-a::internal) "pkg::name reaches a private function")

(assert-true (bound? 'ns-a::secret) "bound? follows pkg::name")

(assert-nil (bound? 'ns-a::missing) "bound? on a missing private name is nil")

(assert-error (eval 'ns-a::missing) "missing pkg::name signals")

(set! ns-a::secret 43)

(assert-equal 43 ns-a::secret
 "set! updates a private binding through pkg::name")

(in-package 'ns-a)

(assert-equal 43 secret "the defining package sees the update")

(in-package 'user)

(assert-equal "ns-a::secret" (symbol->string 'ns-a::secret)
 "symbol->string preserves private qualified syntax")

(assert-true (eq? 'ns-a::secret (read-from-string "ns-a::secret"))
 "private qualified symbols round-trip through the reader")

;; ===========================================
;; Resolution order: own package, used packages, core
;; ===========================================
(in-package 'ns-provider)

(use-package 'user)

(define thing 'provider)

(define (helper) 'provider-helper)

(export 'thing 'helper)

(in-package 'ns-consumer)

(use-package 'user)
(use-package 'ns-provider)

(assert-equal 'provider thing "a used package's export resolves unqualified")
(assert-equal 'provider-helper (helper) "used exported functions resolve")

(define thing 'own)

(assert-equal 'own thing "the code's own package shadows a used package")
(assert-equal 'provider ns-provider:thing "the used package is unchanged")

;; Used packages shadow core, and core remains the fallback.
(in-package 'ns-shadow)

(use-package 'user)

(define (length x) 'shadowed-length)

(export 'length)

(in-package 'ns-shadow-user)

(use-package 'user)
(use-package 'ns-shadow)

(assert-equal 'shadowed-length (length '(1 2 3))
 "a used package's export shadows a core builtin")
(assert-equal 3 (core:length '(1 2 3))
 "core fallback still reaches the builtin")

;; ===========================================
;; use-package conflicts signal package-error
;; ===========================================
(in-package 'ns-c1)

(define dup 'c1)

(export 'dup)

(in-package 'ns-c2)

(define dup 'c2)

(export 'dup)

(in-package 'ns-conflict)

(use-package 'user)
(use-package 'ns-c1)

(assert-equal 'c1 dup "first use-package imports its export")

(assert-error (use-package 'ns-c2)
 "use-package signals package-error when two used packages export a name")

(assert-equal 'c1 dup "the failed use-package leaves the first import in place")

(in-package 'ns-conflict-own)

(use-package 'user)

(define dup 'own)

(export 'dup)

(assert-error (use-package 'ns-c1)
 "use-package signals on a conflict with an own binding")

(in-package 'user)

(assert-true (use-package 'ns-a) "use-package succeeds once")
(assert-true (use-package 'ns-a) "reusing the same package is idempotent")

;; ===========================================
;; core and host modules are sealed
;; ===========================================
(assert-error (set! car 1) "set! into core is refused")

(assert-equal 'core-refused
 (condition-case e (set! car 1) (package-error 'core-refused))
 "set! into core signals package-error")
(assert-equal 'package-error
 (condition-case e (progn (in-package 'core) (define car 1))
   (package-error (progn (in-package 'user) (error-type e))))
 "define in core signals package-error")
(assert-equal 'package-error
 (condition-case e (progn (in-package 'core) (set! car 1))
   (package-error (progn (in-package 'user) (error-type e))))
 "set! in core signals package-error")
(assert-equal 'package-error
 (condition-case e (progn (in-package 'core) (defmacro car (x) x))
   (package-error (progn (in-package 'user) (error-type e))))
 "defmacro in core signals package-error")

(assert-error (set! core:car 1) "qualified set! into core is refused")

(assert-equal 1 (core:car '(1 2)) "core:car still works")
(assert-equal 2 (core:length '(1 2)) "core builtins remain available")

(in-package 'ns-shadow-core)

(use-package 'user)

(define car (lambda (x) 'own-car))

(assert-equal 'own-car (car '(1 2)) "a package may shadow a core name")
(assert-equal 1 (core:car '(1 2)) "shadowing does not modify core")

(in-package 'user)

(assert-error (set! net:connect 1) "set! into a host module is refused")

(assert-equal 'module-refused
 (condition-case e (set! net:connect 1) (package-error 'module-refused))
 "host module set! signals package-error")

;; ===========================================
;; Exported macros use their package's private names
;; ===========================================
(in-package 'ns-macro-lib)

(use-package 'user)

(define (private-double x) (* x 2))

(define private-factor 3)

(defmacro double-arg (v) `(private-double ,v))

(defmacro times-factor (v) `(* ,v private-factor))

(export 'double-arg 'times-factor)

(in-package 'user)

(assert-nil (bound? 'private-double) "the macro helper stays private")

(assert-equal 10 (ns-macro-lib:double-arg 5)
 "an exported macro calls a private helper in its package")
(assert-equal 15 (ns-macro-lib:times-factor 5)
 "an exported macro reads a private variable in its package")

(use-package 'ns-macro-lib)

(assert-equal 12 (double-arg 6)
 "a used macro still resolves helpers in its defining package")

;; ===========================================
;; The code's package is captured at definition, not read from *package*
;; ===========================================
(in-package 'ns-closure)

(use-package 'user)

(define v 10)

(define (read-v) v)

(defmacro macro-v () `v)

(export 'read-v 'macro-v)

(in-package 'ns-other)

(use-package 'user)

(define v 99)

(assert-equal 10 (ns-closure:read-v)
 "a closure resolves names in its defining package, not the runtime package")
(assert-equal 10 (ns-closure:macro-v)
 "a macro template resolves names in its defining package, not the caller's")
(assert-equal 99 v "the caller's own package binding is unaffected")

;; ===========================================
;; Per-binding documentation
;; ===========================================
(in-package 'ns-doc-a)

(use-package 'user)

(define value 1)

(export 'value)

(in-package 'ns-doc-b)

(use-package 'user)

(define value 2)

(export 'value)

(in-package 'user)

(assert-equal 1 ns-doc-a:value "ns-doc-a value")
(assert-equal 2 ns-doc-b:value "ns-doc-b value")

(set-documentation! 'ns-doc-a:value "documentation A")
(set-documentation! 'ns-doc-b:value "documentation B")

(assert-equal "documentation A" (documentation 'ns-doc-a:value)
 "binding A has its own docstring")
(assert-equal "documentation B" (documentation 'ns-doc-b:value)
 "binding B has its own docstring even with the same symbol name")

(assert-true (string? (documentation 'net:read)) "net:read has docs")
(assert-true (string? (documentation 'http:read)) "http:read has docs")

(assert-nil (equal? (documentation 'net:read) (documentation 'http:read))
 "net:read and http:read do not share a docstring")

;; ===========================================
;; Granted modules and use-package
;; ===========================================
(in-package 'ns-module-user)

(use-package 'user)

(assert-equal 'dns (require 'dns) "a granted host module can be required")

(assert-true (provided? 'dns) "require marks the granted module provided")

(assert-nil (bound? 'resolve) "module names are not imported automatically")

(assert-true (bound? 'dns:resolve) "granted module exports are qualified")

(use-package 'dns)

(assert-true (bound? 'resolve) "use-package imports module exports")

(assert-equal "127.0.0.1" (car (resolve "127.0.0.1" :family :v4))
 "imported module function works")
(assert-equal (documentation 'dns:resolve) (documentation 'resolve)
 "imported binding uses the module's docstring")

(use-package 'net)

(assert-error (use-package 'http)
 "net and http conflict on shared export names")

(in-package 'user)

(print "All package namespace tests passed.")
