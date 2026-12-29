;; Test for load built-in function
;;
;; Tests loading and evaluating Lisp files
(fs:load "tests/test-helpers.lisp")

(unwind-protect
  (progn (define test_file1 (fs:open "load_test1.lisp" "w"))
    (write-line test_file1 "(+ 1 2 3)")
    (close test_file1)
    ;; Load and evaluate the file
    (assert-equal 6 (fs:load "load_test1.lisp") "load single expression file")
    ;; ============================================
    ;; Test 2: Load a file with multiple expressions
    ;; ============================================
    ;; Create a test file with multiple expressions
    (define test_file2 (fs:open "load_test2.lisp" "w"))
    (write-line test_file2 "(define x 42)")
    (write-line test_file2 "(define y 10)")
    (write-line test_file2 "(+ x y)")
    (close test_file2)
    ;; Load and evaluate - should return result of last expression
    (assert-equal 52 (fs:load "load_test2.lisp")
     "load multiple expressions file")
    ;; Verify variables were defined
    (assert-equal 42 x "variable x defined from loaded file")
    (assert-equal 10 y "variable y defined from loaded file")
    ;; ============================================
    ;; Test 3: Load a file that defines functions
    ;; ============================================
    ;; Create a test file with function definitions
    (define test_file3 (fs:open "load_test3.lisp" "w"))
    (write-line test_file3 "(define square (lambda (n) (* n n)))")
    (write-line test_file3 "(square 5)")
    (close test_file3)
    ;; Load and evaluate
    (assert-equal 25 (fs:load "load_test3.lisp")
     "load function definition file")
    ;; Verify function was defined
    (assert-equal 49 (square 7) "function defined from loaded file")
    ;; ============================================
    ;; Test 4: Load a file with nested expressions
    ;; ============================================
    ;; Create a test file with nested expressions
    (define test_file4 (fs:open "load_test4.lisp" "w"))
    (write-line test_file4 "(define result (+ (* 2 3) (* 4 5)))")
    (write-line test_file4 "result")
    (close test_file4)
    ;; Load and evaluate
    (assert-equal 26 (fs:load "load_test4.lisp") "load nested expressions file")
    ;; Verify variable was defined
    (assert-equal 26 result "variable result defined from loaded file")
    ;; ============================================
    ;; Test 5: Load a file that returns a string
    ;; ============================================
    ;; Create a test file that returns a string
    (define test_file5 (fs:open "load_test5.lisp" "w"))
    (write-line test_file5 "(concat \"Hello\" \" \" \"World\")")
    (close test_file5)
    ;; Load and evaluate
    (assert-equal "Hello World" (fs:load "load_test5.lisp")
     "load file returning string")
    ;; ============================================
    ;; Test 6: Load a file with empty result
    ;; ============================================
    ;; Create a test file with only definitions (no return value)
    (define test_file6 (fs:open "load_test6.lisp" "w"))
    (write-line test_file6 "(define z 100)")
    (close test_file6)
    ;; Load and evaluate - should return value of last expression
    (assert-equal 100 (fs:load "load_test6.lisp")
     "load file with define returns last value")
    ;; Verify variable was defined
    (assert-equal 100 z "variable z defined from loaded file")
    ;; ============================================
    ;; Test 7: Load a file with list result
    ;; ============================================
    ;; Create a test file that returns a list
    (define test_file7 (fs:open "load_test7.lisp" "w"))
    (write-line test_file7 "(list 1 2 3 4 5)")
    (close test_file7)
    ;; Load and evaluate
    (assert-equal '(1 2 3 4 5) (fs:load "load_test7.lisp")
     "load file returning list")
    ;; ============================================
    ;; Test 8: Error handling - non-existent file
    ;; ============================================
    ;; Try to load a non-existent file - should return error
    (assert-error (fs:load "nonexistent_file.lisp") "load non-existent file")
    ;; ============================================
    ;; Test 9: Load a file that loads another file
    ;; ============================================
    ;; Create a helper file
    (define helper_file (fs:open "helper.lisp" "w"))
    (write-line helper_file "(define helper_var 999)")
    (write-line helper_file "helper_var")
    (close helper_file)
    ;; Create a main file that loads the helper
    (define main_file (fs:open "main.lisp" "w"))
    (write-line main_file "(fs:load \"helper.lisp\")")
    (write-line main_file "(+ helper_var 1)")
    (close main_file)
    ;; Load the main file
    (assert-equal 1000 (fs:load "main.lisp")
     "load file that loads another file")
    ;; Verify helper variable was defined
    (assert-equal 999 helper_var "helper variable defined")
    ;; ============================================
    ;; Test 10: Load a file with comments
    ;; ============================================
    ;; Create a test file with comments
    (define test_file10 (fs:open "load_test10.lisp" "w"))
    (write-line test_file10 "; This is a comment")
    (write-line test_file10 "(define commented 42)")
    (write-line test_file10 "; Another comment")
    (write-line test_file10 "commented")
    (close test_file10)
    ;; Load and evaluate - comments should be ignored
    (assert-equal 42 (fs:load "load_test10.lisp") "load file with comments")
    ;; Verify variable was defined
    (assert-equal 42 commented "variable commented defined"))
  ;; ============================================
  ;; Cleanup: Delete all temporary test files
  ;; This runs regardless of errors in the tests above
  ;; ============================================
  (progn (fs:delete "load_test1.lisp") (fs:delete "load_test2.lisp")
    (fs:delete "load_test3.lisp")
    (fs:delete "load_test4.lisp")
    (fs:delete "load_test5.lisp")
    (fs:delete "load_test6.lisp")
    (fs:delete "load_test7.lisp")
    (fs:delete "load_test10.lisp")
    (fs:delete "helper.lisp")
    (fs:delete "main.lisp")))
