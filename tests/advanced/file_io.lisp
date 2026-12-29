;; File I/O examples using standard Lisp functions
(fs:load "tests/test-helpers.lisp")

;; Test files will be cleaned up using unwind-protect
(unwind-protect
  (progn (define logfile (fs:open "output.log" "w"))
    ;; Write multiple lines
    (write-line logfile "Log entry 1")
    (write-line logfile "Log entry 2")
    (write-line logfile "Log entry 3")
    ;; Always close when done
    (close logfile)
    ;; ============================================
    ;; Example 2: Reading from a file
    ;; ============================================
    ;; Open for reading
    (define datafile (fs:open "output.log" "r"))
    ;; Read lines one by one
    (assert-equal "Log entry 1" (read-line datafile) "read first line")
    (assert-equal "Log entry 2" (read-line datafile) "read second line")
    (assert-equal "Log entry 3" (read-line datafile) "read third line")
    (assert-nil (read-line datafile) "EOF returns nil")
    (close datafile)
    ;; ============================================
    ;; Example 3: Writing different modes
    ;; ============================================
    ;; Write mode (creates or overwrites)
    (define f1 (fs:open "file1.txt" "w"))
    (write-line f1 "This creates or overwrites")
    (close f1)
    ;; Append mode
    (define f2 (fs:open "file1.txt" "a"))
    (write-line f2 "This appends to the file")
    (close f2)
    ;; Read mode (default)
    (define f3 (fs:open "file1.txt" "r"))
    (assert-equal "This creates or overwrites" (read-line f3)
     "read overwritten line")
    (assert-equal "This appends to the file" (read-line f3)
     "read appended line")
    (close f3)
    ;; ============================================
    ;; Example 6: Read S-expressions from file
    ;; ============================================
    ;; Create a test file with S-expressions
    (define sexp_file (fs:open "test.lisp" "w"))
    (write-line sexp_file "(define x 42)")
    (write-line sexp_file "(define y 10)")
    (write-line sexp_file "(+ x y)")
    (close sexp_file)
    ;; Read all S-expressions from a string port
    (read-sexp (open-input-string "(define x 42) (define y 10)"))
    ;; Read from file stream
    (define file (fs:open "test.lisp" "r"))
    (read-sexp file)
    (close file)
    ;; ============================================
    ;; Example 7: Read JSON from file
    ;; ============================================
    ;; Create a test JSON file
    (define json_file (fs:open "test.json" "w"))
    (write-line json_file
     "{\"name\": \"Alice\", \"age\": 30, \"active\": true}")
    (close json_file)
    ;; Read JSON from a string port
    (define data
      (read-json
       (open-input-string
        "{\"name\": \"Alice\", \"age\": 30, \"active\": true}")))
    (assert-equal "Alice" (hash-ref data "name") "JSON name field")
    (assert-equal 30 (hash-ref data "age") "JSON age field")
    (assert-true (hash-ref data "active") "JSON active field")
    ;; Read JSON from file stream
    (define file2 (fs:open "test.json" "r"))
    (define data2 (read-json file2))
    (close file2)
    ;; Simple JSON values
    (define json_str_file (fs:open "string.json" "w"))
    (write-line json_str_file "\"hello world\"")
    (close json_str_file)
    (assert-equal "hello world"
     (read-json (open-input-string "\"hello world\"")) "JSON string value")
    (define json_num_file (fs:open "number.json" "w"))
    (write-line json_num_file "42")
    (close json_num_file)
    (assert-equal 42 (read-json (open-input-string "42")) "JSON number value")
    (define json_bool_file (fs:open "bool.json" "w"))
    (write-line json_bool_file "true")
    (close json_bool_file)
    (assert-true (read-json (open-input-string "true")) "JSON boolean value"))
  ;; Cleanup code always runs; skip files a failed test never created so
  ;; the cleanup does not replace the original error.
  (do
    ((names
      '("output.log" "file1.txt" "test.lisp" "test.json"
        "string.json" "number.json" "bool.json")
      (cdr names)))
    ((null? names))
    (when (fs:exists? (car names)) (fs:delete (car names)))))
