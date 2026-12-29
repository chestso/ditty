;; Bytevectors: literals, operations, UTF-8 conversions, base64 and binary I/O
(fs:load "tests/test-helpers.lisp")

;; ===========================================
;; Literals, printing and parsing
;; ===========================================
(assert-true (bytevector? #u8(72 105 0 255)) "#u8 literal is a bytevector")

(assert-false (bytevector? #(1 2 3)) "vector is not a bytevector")
(assert-false (bytevector? "abc") "string is not a bytevector")
(assert-false (bytevector? 42) "number is not a bytevector")

(assert-equal "#u8(72 105 0 255)" (format nil "~S" #u8(72 105 0 255))
 "bytevector prints as #u8(...)")
(assert-equal "#u8()" (format nil "~S" #u8())
 "empty bytevector prints as #u8()")
(assert-equal #u8() (read-from-string "#u8()") "read empty bytevector literal")
(assert-equal #u8(1 2 3) (read-from-string "#u8( 1 2 3 )")
 "read bytevector with whitespace")
(assert-equal #u8(72 105 0 255) (read-from-string "#u8(72 105 0 255)")
 "read bytevector literal")
(assert-equal 'incomplete
 (condition-case err (read-from-string "#u8(1 2")
   (unclosed-input 'incomplete))
 "unclosed bytevector literal is unclosed-input")
(assert-equal 'malformed
 (condition-case err (read-from-string "#u8(256)")
   (unclosed-input 'wrong)
   (reader-error 'malformed))
 "out-of-range bytevector literal is reader-error")

(assert-error (read-from-string "#u8(-1)") "negative bytevector element")
(assert-error (read-from-string "#u8(1.5)") "non-integer bytevector element")
(assert-error (read-from-string "#u8(abc)") "symbol bytevector element")

;; ===========================================
;; Constructors and length
;; ===========================================
(assert-equal #u8(0 0 0 0) (make-bytevector 4) "make-bytevector zero fill")
(assert-equal #u8(7 7 7) (make-bytevector 3 7) "make-bytevector explicit fill")
(assert-equal #u8() (make-bytevector 0) "make-bytevector empty")

(assert-error (make-bytevector -1) "negative make-bytevector length")
(assert-error (make-bytevector 2 256) "make-bytevector fill out of range")
(assert-error (make-bytevector "x") "make-bytevector non-integer length")

(assert-equal #u8(72 105 0 255) (bytevector 72 105 0 255)
 "bytevector constructor")
(assert-equal #u8() (bytevector) "bytevector with no arguments")

(assert-error (bytevector 256) "bytevector argument above 255")
(assert-error (bytevector -1) "bytevector negative argument")
(assert-error (bytevector 1 "a") "bytevector non-integer argument")

(assert-equal 4 (bytevector-length #u8(1 2 3 4)) "bytevector-length")
(assert-equal 4 (length #u8(1 2 3 4)) "length of bytevector")
(assert-equal 0 (length #u8()) "length of empty bytevector")

(assert-error (bytevector-length #(1 2)) "bytevector-length rejects vector")

;; ===========================================
;; Access and mutation
;; ===========================================
(define bv #u8(10 20 30))

(assert-equal 10 (bytevector-u8-ref bv 0) "u8-ref first")
(assert-equal 30 (bytevector-u8-ref bv 2) "u8-ref last")

(assert-error (bytevector-u8-ref bv 3) "u8-ref out of bounds")
(assert-error (bytevector-u8-ref bv -1) "u8-ref negative index")
(assert-error (bytevector-u8-ref #(1 2) 0) "u8-ref non-bytevector")

(assert-equal 255 (bytevector-u8-set! bv 1 255) "u8-set! returns value")
(assert-equal #u8(10 255 30) bv "u8-set! mutates bytevector")

(assert-error (bytevector-u8-set! bv 0 256) "u8-set! byte out of range")
(assert-error (bytevector-u8-set! bv 5 1) "u8-set! index out of bounds")
(assert-error (bytevector-u8-set! bv 0 "x") "u8-set! non-integer byte")

;; ===========================================
;; Copy, copy! and append
;; ===========================================
(assert-equal #u8(1 2 3 4) (bytevector-copy #u8(1 2 3 4))
 "bytevector-copy full")
(assert-equal #u8(2 3) (bytevector-copy #u8(1 2 3 4) 1 3)
 "bytevector-copy range")
(assert-equal #u8(3 4) (bytevector-copy #u8(1 2 3 4) 2)
 "bytevector-copy start only")
(assert-equal #u8() (bytevector-copy #u8(1 2) 2 2)
 "bytevector-copy empty range")

(assert-error (bytevector-copy #u8(1 2) 2 1) "bytevector-copy reversed range")
(assert-error (bytevector-copy #u8(1 2) 0 3)
 "bytevector-copy end out of bounds")

(define dst (make-bytevector 5 0))

(assert-nil (bytevector-copy! dst 1 #u8(1 2 3)) "bytevector-copy! returns nil")

(assert-equal #u8(0 1 2 3 0) dst "bytevector-copy! writes range")

(bytevector-copy! dst 0 #u8(9 8) 0 2)

(assert-equal #u8(9 8 2 3 0) dst "bytevector-copy! source range")

(define ov #u8(1 2 3 4 5))

(bytevector-copy! ov 1 ov 0 4)

(assert-equal #u8(1 1 2 3 4) ov "bytevector-copy! overlapping range")

(assert-error (bytevector-copy! dst 4 #u8(1 2))
 "bytevector-copy! exceeds target")
(assert-error (bytevector-copy! dst 0 #u8(1 2) 0 3)
 "bytevector-copy! bad source range")
(assert-error (bytevector-copy! dst 0 #(1 2)) "bytevector-copy! non-bytevector")

(assert-equal #u8(1 2 3 4 5) (bytevector-append #u8(1 2) #u8(3) #u8(4 5))
 "bytevector-append")
(assert-equal #u8() (bytevector-append) "bytevector-append no arguments")
(assert-equal #u8(1 2) (bytevector-append #u8(1 2) #u8())
 "bytevector-append empty")

(assert-error (bytevector-append #u8(1) #(2))
 "bytevector-append non-bytevector")

;; ===========================================
;; UTF-8 conversions
;; ===========================================
(assert-equal #u8(72 105) (string->utf8 "Hi") "string->utf8 ASCII")
(assert-equal #u8() (string->utf8 "") "string->utf8 empty")
(assert-equal #u8(195 169) (string->utf8 "é") "string->utf8 2-byte char")
(assert-equal #u8(226 130 172) (string->utf8 "€") "string->utf8 3-byte char")
(assert-equal #u8(195 169) (string->utf8 "Héllo" 1 2)
 "string->utf8 character range")
(assert-equal #u8(108 108 111) (string->utf8 "Héllo" 2)
 "string->utf8 start index")

(assert-error (string->utf8 "abc" 2 1) "string->utf8 reversed range")
(assert-error (string->utf8 "abc" 0 4) "string->utf8 end out of bounds")
(assert-error (string->utf8 42) "string->utf8 non-string")

(assert-equal "Hi" (utf8->string #u8(72 105)) "utf8->string ASCII")
(assert-equal "" (utf8->string #u8()) "utf8->string empty")
(assert-equal "é" (utf8->string #u8(195 169)) "utf8->string 2-byte char")
(assert-equal "€" (utf8->string #u8(226 130 172)) "utf8->string 3-byte char")
(assert-equal "é" (utf8->string #u8(65 195 169 66) 1 3)
 "utf8->string byte range")

(assert-error (utf8->string #u8(255)) "utf8->string rejects invalid byte")
(assert-error (utf8->string #u8(226 130))
 "utf8->string rejects truncated sequence")
(assert-error (utf8->string #u8(192 175))
 "utf8->string rejects overlong sequence")
(assert-error (utf8->string #u8(237 160 128)) "utf8->string rejects surrogate")
(assert-error (utf8->string #u8(65 0 66)) "utf8->string rejects NUL")
(assert-error (utf8->string #(72)) "utf8->string requires bytevector")

(define replacement (make-string 1 (code-char #xFFFD)))

(assert-equal "Hi" (utf8->string-lossy #u8(72 105)) "lossy valid input")
(assert-equal (concat "A" replacement "B") (utf8->string-lossy #u8(65 255 66))
 "lossy replaces invalid byte")
(assert-equal (concat "A" replacement "B") (utf8->string-lossy #u8(65 0 66))
 "lossy replaces NUL with U+FFFD")
(assert-equal replacement (utf8->string-lossy #u8(0))
 "lossy NUL-only input")
(assert-equal replacement (utf8->string-lossy #u8(226 130))
 "lossy truncated sequence becomes one replacement")

(assert-error (utf8->string-lossy "abc") "lossy requires bytevector")

;; ===========================================
;; Base64
;; ===========================================
(assert-equal "Zm9v" (base64-encode #u8(102 111 111))
 "base64-encode bytevector")
(assert-equal "AP+A" (base64-encode #u8(0 255 128))
 "base64-encode binary bytes")
(assert-equal "Zg==" (base64-encode #u8(102)) "base64-encode one byte")
(assert-equal #u8() (base64-decode "") "base64-decode empty")
(assert-equal #u8(102) (base64-decode "Zg==") "base64-decode one byte")
(assert-equal #u8(102 111) (base64-decode "Zm8=") "base64-decode two bytes")
(assert-equal #u8(102 111 111) (base64-decode "Zm9v")
 "base64-decode three bytes")
(assert-equal #u8(0 255 128) (base64-decode "AP+A") "base64-decode binary")
(assert-equal #u8(102 111 111) (base64-decode "Zm9v\n")
 "base64-decode ignores newline")
(assert-equal #u8(0 1 2 3 4 5 6 7 8 9 250 251 252 253 254 255)
 (base64-decode
  (base64-encode #u8(0 1 2 3 4 5 6 7 8 9 250 251 252 253 254 255)))
 "base64 round-trip all byte values")

(assert-error (base64-decode "Zm9") "base64-decode bad length")
(assert-error (base64-decode "!!!!") "base64-decode invalid character")
(assert-error (base64-decode "Zg=a") "base64-decode misplaced padding")
(assert-error (base64-decode "Zg===") "base64-decode extra padding")
(assert-error (base64-decode 42) "base64-decode requires string")

;; ===========================================
;; Equality and hash keys
;; ===========================================
(assert-true (equal? #u8(1 2) #u8(1 2)) "bytevectors compare by content")

(assert-false (equal? #u8(1 2) #u8(1 3)) "different bytevectors not equal")
(assert-false (equal? #u8(1 2) #(1 2)) "bytevector not equal to vector")
(assert-false (eq? #u8(1 2) #u8(1 2)) "bytevector eq? is identity")

(define ht (make-hash-table))

(define key-bv #u8(1 2 3))

(hash-set! ht key-bv 'found)

(assert-equal 'found (hash-ref ht key-bv)
 "bytevector hash key works by identity")

(assert-nil (hash-ref ht #u8(1 2 3))
 "distinct equal bytevector hash key misses")

;; ===========================================
;; Binary file round-trip (NUL, 0xFF, CR LF)
;; ===========================================
(define bvfile (fs:make-temp-file "ditty-bv-"))

(unwind-protect
  (progn
    ;; Binary-mode open
    (define f (fs:open bvfile "wb")) (write-bytes f #u8(97 0 98 255 13 10 99))
    (close f)
    (define g (fs:open bvfile "rb"))
    (assert-equal #u8(97 0 98 255 13 10 99) (read-bytes g 7)
     "write-bytes/read-bytes round-trip NUL, 0xFF and CR LF")
    (assert-nil (read-bytes g 4) "read-bytes returns nil at EOF")
    (assert-equal #u8() (read-bytes g 0)
     "read-bytes 0 returns empty bytevector")
    (close g)
    ;; Short read at EOF and chunked reads
    (define g2 (fs:open bvfile "rb"))
    (assert-equal #u8(97 0) (read-bytes g2 2) "read-bytes first chunk")
    (assert-equal #u8(98 255) (read-bytes g2 2) "read-bytes second chunk")
    (assert-equal #u8(13 10 99) (read-bytes g2 100)
     "read-bytes short read at EOF")
    (assert-nil (read-bytes g2 1) "read-bytes EOF after short read")
    (close g2)
    ;; Text-mode open is still binary-safe for byte I/O (notably on Windows)
    (define t (fs:open bvfile "w"))
    (write-bytes t #u8(13 10 0 255))
    (close t)
    (define tr (fs:open bvfile "r"))
    (assert-equal #u8(13 10 0 255) (read-bytes tr 4)
     "byte I/O round-trips CR LF/NUL/0xFF through text-mode stream")
    (close tr)
    ;; Whole-file byte I/O: fs:write-file / fs:read-file
    (assert-true (fs:write-file bvfile #u8(97 0 255 13 10))
     "fs:write-file accepts a bytevector")
    (assert-equal #u8(97 0 255 13 10) (fs:read-file bvfile)
     "fs:read-file returns the exact bytes (NUL, 0xFF, CR LF)")
    (assert-true (fs:write-file bvfile "hi\n")
     "fs:write-file accepts a string")
    (assert-equal #u8(104 105 10) (fs:read-file bvfile)
     "fs:write-file writes the string's UTF-8 bytes, no NUL")
    (assert-equal "hi\n" (utf8->string (fs:read-file bvfile))
     "text round-trips through fs:write-file/fs:read-file"))
  (progn (fs:delete bvfile)))

(assert-error (fs:read-file "no-such-file-ditty-bv")
 "fs:read-file missing file")
(assert-error (fs:write-file "x" 42) "fs:write-file rejects non-string/bytes")

;; Errors
(assert-error (read-bytes 42 1) "read-bytes requires file stream")
(assert-error (read-bytes "x" 1) "read-bytes stream type")
(assert-error (write-bytes 42 #u8(1)) "write-bytes requires file stream")
(assert-error (write-bytes "x" #u8(1)) "write-bytes stream type")

(define cfpath (fs:make-temp-file "ditty-bv-closed-"))

(define cf (fs:open cfpath "wb"))

(close cf)

(assert-error (read-bytes cf 1) "read-bytes on closed stream")
(assert-error (write-bytes cf #u8(1)) "write-bytes on closed stream")

(fs:delete cfpath)
