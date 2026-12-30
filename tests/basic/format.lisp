;;; Test format and terpri functions
;; Load test helper macros
(fs:load "tests/test-helpers.lisp")

;; Test format with nil destination (returns string)
(assert-equal "Hello, world!" (format nil "Hello, world!")
 "format with no directives")
(assert-equal "The answer is 42" (format nil "The answer is ~A" 42)
 "format with ~A directive")
(assert-equal "2 + 3 = 5" (format nil "~A + ~A = ~A" 2 3 5)
 "format with multiple ~A directives")
;; Test format with ~S (S-expression, with quotes)
(assert-equal "String: \"hello\"" (format nil "String: ~S" "hello")
 "format with ~S for string")
(assert-equal "Number: 42" (format nil "Number: ~S" 42)
 "format with ~S for number")
(assert-equal "List: (1 2 3)" (format nil "List: ~S" '(1 2 3))
 "format with ~S for list")
;; Test format with ~A (aesthetic, no quotes)
(assert-equal "String: hello" (format nil "String: ~A" "hello")
 "format with ~A for string (no quotes)")
(assert-equal "Name: Alice" (format nil "Name: ~A" "Alice")
 "format ~A displays string without quotes")
;; Test format with ~% (newline)
(assert-equal "Line 1\nLine 2" (format nil "Line 1~%Line 2")
 "format with ~% newline")
(assert-equal "First\nSecond\nThird" (format nil "First~%Second~%Third")
 "format with multiple ~% newlines")
;; Test format with ~~ (literal tilde)
(assert-equal "Tilde: ~" (format nil "Tilde: ~~")
 "format with ~~ produces literal tilde")
(assert-equal "~A is not a directive" (format nil "~~A is not a directive")
 "format with ~~ escapes directive")
;; Test format with mixed directives
(assert-equal
 "Name: Bob, Age: 30\n" (format nil "Name: ~A, Age: ~A~%" "Bob" 30)
 "format with mixed ~A and ~%")
(assert-equal "Result: \"success\"" (format nil "~A: ~S" "Result" "success")
 "format with ~A and ~S together")
;; Test format with numbers
(assert-equal "Integer: 123" (format nil "Integer: ~A" 123)
 "format with integer")
(assert-equal "Float: 3.14" (format nil "Float: ~A" 3.14) "format with float")
;; Test format with booleans
(assert-equal "Boolean: #t" (format nil "Boolean: ~A" #t)
 "format with boolean true")
(assert-equal "Boolean: nil" (format nil "Boolean: ~A" nil)
 "format with boolean false (#f = nil)")
;; Test format with symbols
(assert-equal "Symbol: foo" (format nil "Symbol: ~A" 'foo)
 "format with symbol using ~A")
(assert-equal "Symbol: bar" (format nil "Symbol: ~S" 'bar)
 "format with symbol using ~S")
;; Test format with lists
(assert-equal "List: (a b c)" (format nil "List: ~A" '(a b c))
 "format with list")
(assert-equal "Empty: nil" (format nil "Empty: ~A" 'nil)
 "format with empty list")

;; Test format with variables
(define x 100)

(assert-equal "Value of x is 100" (format nil "Value of x is ~A" x)
 "format with variable value")

(define name "Alice")

(assert-equal "Hello, Alice!" (format nil "Hello, ~A!" name)
 "format with string variable")
;; Test format building complex strings
(assert-equal "Hello World" (format nil "~A~A~A" "Hello" " " "World")
 "format concatenates multiple values")
(assert-equal "Result: Done\n" (format nil "Result: ~A~%" "Done")
 "format with string and newline")

;; Test terpri (just prints newline, returns nil)
(assert-nil (terpri) "terpri returns nil")

;; Note: format with #t destination prints to stdout and returns nil
;; (format #t "Hello!~%")  ; This would print "Hello!" followed by newline and return nil
;; We can't easily test stdout output in test format, so those are commented
;; Test case sensitivity of directives
(assert-equal "42 lowercase" (format nil "~a lowercase" 42)
 "format ~a directive (lowercase)")
(assert-equal "\"test\" lowercase" (format nil "~s lowercase" "test")
 "format ~s directive (lowercase)")

;; Numeric directives and width/precision
(assert-equal "42" (format nil "~D" 42) "format ~D prints decimal")
(assert-equal "-7" (format nil "~d" -7) "format ~d handles negatives")
(assert-equal "    42" (format nil "~6D" 42) "format ~D pads on the left")
(assert-equal "12345" (format nil "~3D" 12345)
 "format width shorter than value does not truncate")
(assert-equal "FF" (format nil "~X" 255) "format ~X prints uppercase hex")
(assert-equal "FF" (format nil "~x" 255) "format ~x is case-insensitive")
(assert-equal "-FF" (format nil "~X" -255) "format ~X handles negatives")
(assert-equal "    FF" (format nil "~6X" 255) "format ~X pads on the left")
(assert-equal "  1.50" (format nil "~6,2F" 1.5) "format ~6,2F uses width and precision")
(assert-equal "1.50" (format nil "~,2F" 1.5) "format ~,2F uses precision without width")
(assert-equal "1.5" (format nil "~F" 1.5) "format ~F without precision prints like ~A")
(assert-equal "3" (format nil "~,0F" 3.14159) "format precision 0 rounds")
(assert-equal "    hi" (format nil "~6A" "hi") "format ~A pads on the left")
(assert-equal "    \"hi\"" (format nil "~8S" "hi") "format ~S pads on the left")
;; Bad argument types for numeric directives
(assert-error (format nil "~D" "x") "format ~D rejects a string")
(assert-error (format nil "~D" 1.5) "format ~D rejects a float")
(assert-error (format nil "~X" "x") "format ~X rejects a string")
(assert-error (format nil "~F" "x") "format ~F rejects a string")
(assert-error (format nil "~D") "format ~D needs an argument")
;; Unknown directives stay literal, including parameters
(assert-equal "~Q" (format nil "~Q") "unknown directive is literal")
(assert-equal "~6Q" (format nil "~6Q") "unknown directive keeps its params")
(assert-equal "~" (format nil "~") "trailing tilde is literal")
