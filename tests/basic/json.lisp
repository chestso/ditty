;;; Tests for read-json: the full JSON grammar from file streams and string ports.
(fs:load "tests/test-helpers.lisp")

(define (json s) (read-json (open-input-string s)))

(define (json-error s)
  (condition-case e (progn (json s) nil) (reader-error #t)))

;; Objects: hash tables with string keys, nested objects nest.
(define o (json "{\"name\": \"Alice\", \"age\": 30, \"active\": true}"))

(assert-equal "Alice" (hash-ref o "name") "string field")
(assert-equal 30 (hash-ref o "age") "integer field")

(assert-true (hash-ref o "active") "true field")

(assert-nil (hash-ref o "missing") "absent key is nil")

(define nested (json "{\"user\": {\"id\": 7, \"roles\": [\"a\", \"b\"]}}"))

(assert-equal 7 (hash-ref (hash-ref nested "user") "id") "nested object")
(assert-equal '("a" "b") (hash-ref (hash-ref nested "user") "roles")
 "array inside a nested object")

(assert-nil (hash-ref (json "{}") "x") "empty object")

;; Arrays: lists, empty array is nil, elements of mixed types.
(assert-equal '(1 2 3) (json "[1, 2, 3]") "array of integers")

(assert-nil (json "[]") "empty array")

(assert-equal '((1 2) (3)) (json "[[1, 2], [3]]") "nested arrays")
(assert-equal '("x" 1 #t nil) (json "[\"x\", 1, true, null]") "mixed array")
(assert-equal 1 (hash-ref (car (json "[{\"k\": 1}]")) "k") "object in an array")

;; Numbers: integers stay integers, fractions/exponents are floats.
(assert-equal 0 (json "0") "zero")
(assert-equal -17 (json "-17") "negative integer")
(assert-equal 1.5 (json "1.5") "fraction")
(assert-equal 100.0 (json "1e2") "exponent")
(assert-equal 0.01 (json "1e-2") "negative exponent")
(assert-equal -2.5 (json "-2.5") "negative float")

(assert-true (> (json "1000000000000000000000") 0)
 "huge integer becomes a float")

;; Strings: escapes, control characters, unicode and surrogate pairs.
(assert-equal "hello" (json "\"hello\"") "plain string")
(assert-equal "a\"b" (json "\"a\\\"b\"") "escaped quote")
(assert-equal "a\\b" (json "\"a\\\\b\"") "escaped backslash")
(assert-equal "a/b" (json "\"a\\/b\"") "escaped slash")
(assert-equal "a\nb" (json "\"a\\nb\"") "newline escape")
(assert-equal "a\tb" (json "\"a\\tb\"") "tab escape")
(assert-equal "A" (json "\"\\u0041\"") "unicode escape")
(assert-equal "é" (json "\"\\u00e9\"") "non-ASCII escape")
(assert-equal (utf8->string (bytevector 240 159 152 128))
 (json "\"\\uD83D\\uDE00\"")
 "surrogate pair")
(assert-equal (concat "x" (utf8->string (bytevector 239 191 189)))
 (json "\"x\\uD800\"") "lone high surrogate is U+FFFD")
(assert-equal (concat (utf8->string (bytevector 239 191 189)) "x")
 (json "\"\\uDC00x\"") "lone low surrogate is U+FFFD")
(assert-equal (concat (utf8->string (bytevector 239 191 189)) "x")
 (json "\"\\uD800x\"") "unpaired high surrogate precedes a raw character")
(assert-equal (concat (utf8->string (bytevector 239 191 189)) "\n")
 (json "\"\\uD800\\n\"") "unpaired high surrogate precedes an escape")
(assert-equal (utf8->string (bytevector 239 191 189)) (json "\"\\u0000\"")
 "escaped NUL becomes U+FFFD instead of truncating")

;; Booleans and null.
(assert-true (json "true") "true")

(assert-nil (json "false") "false")
(assert-nil (json "null") "null")
(assert-nil (json "") "empty input")
(assert-nil (json "   \n\t ") "whitespace-only input")

(assert-equal 42 (json "  42  ") "surrounding whitespace")

;; Malformed input signals reader-error.
(assert-true (json-error "{") "unclosed object")
(assert-true (json-error "[1, 2") "unclosed array")
(assert-true (json-error "{\"a\" 1}") "missing colon")
(assert-true (json-error "{a: 1}") "unquoted key")
(assert-true (json-error "{\"a\": 1,}") "trailing comma in object")
(assert-true (json-error "[1,]") "trailing comma in array")
(assert-true (json-error "\"abc") "unterminated string")
(assert-true (json-error "\"a\\q\"") "unknown escape")
(assert-true (json-error "\"\\u12g4\"") "bad unicode escape")
(assert-true (json-error "\"abc\\") "truncated escape")
(assert-true (json-error "\"\\u12") "truncated unicode escape")
(assert-true (json-error "01") "leading zero")
(assert-true (json-error "1.") "fraction without digits")
(assert-true (json-error "1e") "exponent without digits")
(assert-true (json-error "1 2") "trailing content")
(assert-true (json-error "tru") "bad literal")
(assert-true (json-error "{\"a\": 1} extra") "content after object")

;; A string port is consumed by the read.
(define p (open-input-string "{\"a\": 1}"))

(read-json p)

(assert-true (port-eof? p) "read-json consumes the port")

;; Deep nesting is capped, not a stack overflow.
(assert-true (json-error (concat (make-string 300 #\[) (make-string 300 #\])))
 "excessive nesting signals")

;; From an open file stream, nested content included.
(define f (fs:open "json-test-tmp.json" "w"))

(write-string f "{\"items\": [1, {\"two\": 2}], \"ok\": true}")

(close f)

(define in (fs:open "json-test-tmp.json" "r"))

(define data (read-json in))

(close in)

(fs:delete "json-test-tmp.json")

(assert-equal '(1) (list (car (hash-ref data "items"))) "file array head")
(assert-equal 2 (hash-ref (car (cdr (hash-ref data "items"))) "two")
 "file nested object")

(assert-true (hash-ref data "ok") "file boolean")

(print "json tests passed")
