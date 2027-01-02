# Built-in Function Reference

This reference is auto-generated from `docstrings/*.md`. Each section corresponds to a
documentation category, and each subsection documents a single built-in function,
macro, or variable. The source files in `docstrings/` are also used to generate runtime
docstrings via `scripts/gen-docstrings.sh`.

## Table of Contents

- [Arithmetic](#arithmetic)
  - `+`
  - `-`
  - `*`
  - `/`
  - `quotient`
  - `remainder`
  - `floor`
  - `modulo`
  - `even?`
  - `odd?`
  - `max`
  - `min`
  - `logand`
  - `logior`
  - `logxor`
  - `lognot`
  - `ash`
  - `logcount`
  - `abs`
  - `sqrt`
  - `sin`
  - `cos`
  - `tan`
  - `asin`
  - `acos`
  - `atan`
  - `atan2`
  - `exp`
  - `log`
  - `expt`
  - `float`
  - `truncate`
  - `ceiling`
  - `round`
  - `random`
  - `random-seed`
- [Async I/O](#async-io)
  - `async-io`
- [Async](#async)
  - `async`
- [Bytevectors](#bytevectors)
  - `make-bytevector`
  - `bytevector`
  - `bytevector?`
  - `bytevector-length`
  - `bytevector-u8-ref`
  - `bytevector-u8-set!`
  - `bytevector-copy`
  - `bytevector-copy!`
  - `bytevector-append`
  - `string->utf8`
  - `utf8->string`
  - `utf8->string-lossy`
- [Characters](#characters)
  - `char?`
  - `char-code`
  - `code-char`
  - `char->string`
  - `string->char`
  - `char=?`
  - `char<?`
  - `char>?`
  - `char<=?`
  - `char>=?`
  - `char-upcase`
  - `char-downcase`
  - `char-alphabetic?`
  - `char-numeric?`
  - `char-whitespace?`
- [Comparison](#comparison)
  - `>`
  - `<`
  - `=`
  - `>=`
  - `<=`
  - `not`
  - `eq?`
  - `equal?`
  - `string=?`
- [DNS](#dns)
  - `dns:resolve`
  - `dns:flush`
  - `dns:public?`
- [Errors](#errors)
  - `error?`
  - `error-type`
  - `error-message`
  - `error-stack`
  - `error-data`
  - `signal`
  - `error`
- [File I/O](#file-io)
  - `close`
  - `read-line`
  - `write-line`
  - `write-string`
  - `stream-eol`
  - `read-sexp`
  - `read-from-string`
  - `read-json`
  - `read-bytes`
  - `write-bytes`
- [Path Names](#path-names)
  - `file-name-directory`
  - `directory-file-name`
  - `file-name-nondirectory`
  - `system-type`
  - `*load-pathname*`
- [Filesystem (fs module)](#filesystem-fs-module)
  - `fs:open`
  - `fs:delete`
  - `fs:load`
  - `fs:read-file`
  - `fs:home-directory`
  - `fs:expand`
  - `fs:data-directory`
  - `fs:config-directory`
  - `fs:exists?`
  - `fs:mkdir`
  - `fs:delete-directory`
  - `fs:directory?`
  - `fs:temp-directory`
  - `fs:make-temp-file`
  - `fs:current-directory`
  - `fs:save-package`
  - `fs:write-file`
  - `fs:add-load-path`
- [Functions](#functions)
  - `function-params`
  - `function-body`
  - `function-name`
  - `documentation`
  - `bound?`
  - `set-documentation!`
  - `eval`
  - `exit`
  - `quit`
  - `interrupt-error?`
- [Hash Tables](#hash-tables)
  - `make-hash-table`
  - `hash-ref`
  - `hash-set!`
  - `hash-remove!`
  - `hash-clear!`
  - `hash-count`
  - `hash-keys`
  - `hash-values`
  - `hash-entries`
- [HTTP](#http)
  - `http:request`
  - `http:step`
  - `http:open`
  - `http:response`
  - `http:read`
  - `http:close`
  - `http:cancel`
- [Lists](#lists)
  - `car`
  - `cdr`
  - `caar`
  - `cadr`
  - `cdar`
  - `cddr`
  - `caddr`
  - `cadddr`
  - `cdddr`
  - `first`
  - `second`
  - `third`
  - `fourth`
  - `rest`
  - `set-car!`
  - `set-cdr!`
  - `cons`
  - `list`
  - `length`
  - `list-ref`
  - `reverse`
  - `append`
  - `assoc`
  - `assq`
  - `assv`
  - `alist-get`
  - `member`
  - `memq`
  - `map`
  - `mapcar`
  - `for-each`
  - `filter`
  - `apply`
- [Net](#net)
  - `net:connect`
  - `net:write`
  - `net:write-step`
  - `net:read`
  - `net:wait`
  - `net:step`
  - `net:read-line`
  - `net:start-tls`
  - `net:close`
  - `net:connecting?`
  - `net:cancel`
  - `net:connection?`
  - `net:tls-backend`
- [OS (os module)](#os-os-module)
  - `os:getenv`
  - `os:sleep`
- [Packages](#packages)
  - `in-package`
  - `current-package`
  - `package-symbols`
  - `list-packages`
  - `provide`
  - `require`
  - `provided?`
  - `export`
  - `package-exports`
  - `use-package`
  - `*features*`
  - `*load-path*`
  - `*command-line-args*`
- [Printing](#printing)
  - `princ`
  - `prin1`
  - `print`
  - `format`
  - `terpri`
  - `flush-output`
- [Regular Expressions](#regular-expressions)
  - `regex-compile`
  - `regex?`
  - `regex-match?`
  - `regex-find`
  - `regex-find-all`
  - `regex-extract`
  - `regex-replace`
  - `regex-replace-all`
  - `regex-split`
  - `regex-escape`
  - `regex-valid?`
- [Special Forms](#special-forms)
  - `quote`
  - `quasiquote`
  - `if`
  - `define`
  - `set!`
  - `lambda`
  - `defmacro`
  - `let`
  - `let*`
  - `progn`
  - `do`
  - `cond`
  - `case`
  - `and`
  - `or`
  - `condition-case`
  - `unwind-protect`
- [String Ports](#string-ports)
  - `open-input-string`
  - `port-peek-char`
  - `port-read-char`
  - `port-position`
  - `port-source`
  - `port-eof?`
  - `open-output-string`
  - `port-write-string`
  - `port-write-char`
  - `get-output-string`
  - `string-port?`
- [Strings](#strings)
  - `make-string`
  - `utf8-display-width`
  - `concat`
  - `substring`
  - `string-ref`
  - `split`
  - `join`
  - `number->string`
  - `string->number`
  - `string-contains?`
  - `string-index`
  - `string-match?`
  - `string-prefix?`
  - `string-replace`
  - `string-upcase`
  - `string-downcase`
  - `string-trim`
  - `string<?`
  - `string>?`
  - `string<=?`
  - `string>=?`
  - `base64-encode`
  - `base64-decode`
- [Symbols](#symbols)
  - `symbol->string`
  - `string->symbol`
  - `keyword-name`
  - `gensym`
- [Terminal](#terminal)
  - `terminal`
- [Time and Profiling](#time-and-profiling)
  - `current-time-ms`
  - `profile-start`
  - `profile-stop`
  - `profile-report`
  - `profile-reset`
- [TTY (tty module)](#tty-tty-module)
  - `tty:raw`
  - `tty:restore`
  - `tty:size`
  - `tty:pixel-size`
  - `tty:tty?`
  - `tty:wait`
  - `tty:input-available?`
  - `tty:resized?`
  - `tty:read-byte`
  - `tty:read-byte-timeout`
  - `tty:write`
- [Type Predicates](#type-predicates)
  - `null?`
  - `atom?`
  - `pair?`
  - `integer?`
  - `boolean?`
  - `number?`
  - `vector?`
  - `hash-table?`
  - `string?`
  - `symbol?`
  - `keyword?`
  - `list?`
  - `function?`
  - `macro?`
  - `builtin?`
  - `callable?`
- [Vectors](#vectors)
  - `make-vector`
  - `vector-ref`
  - `vector-set!`
  - `vector-push!`
  - `vector-pop!`

---

## Arithmetic

Functions for numerical operations.

### Integer literals

Integers can be written in decimal or with a radix prefix.

```lisp
#xFF     ; hexadecimal => 255
#xff     ; lowercase hex => 255
#o10     ; octal => 8
#b11     ; binary => 3
#d42     ; decimal => 42
```

Negative radix literals are written with a leading `-` before the radix prefix:

```lisp
(- #xFF)  ; => -255
```

### `+`

Add numbers together.

#### Parameters

- `numbers...` - Zero or more numbers to add

#### Returns

Sum of all numbers. Returns `0` if no arguments provided.
If all arguments are integers, returns integer; otherwise returns float.

#### Notes

Integer arithmetic is exact as long as the result fits in a signed 64-bit
integer, including intermediate results that cancel out. If the result
overflows, it is computed as a float.

#### Examples

```lisp
(+)              ; => 0
(+ 1 2 3)        ; => 6 (integer)
(+ 10 5)         ; => 15 (integer)
(+ 1.5 2.5)      ; => 4.0 (float)
(+ 1 2.5)        ; => 3.5 (mixed integer/float -> float)
```

### `-`

Subtract numbers or negate a single number.

#### Parameters

- `number` - With one argument, returns the negation
- `minuend subtrahends...` - With multiple arguments, subtracts all subsequent numbers from the first

#### Returns

Result of subtraction. Returns integer if all arguments are integers; otherwise returns float.

#### Notes

Integer arithmetic is exact as long as the result fits in a signed 64-bit
integer, including intermediate results that cancel out. If the result
overflows, it is computed as a float.

#### Examples

```lisp
(- 5)            ; => -5 (unary negation)
(- 10 3)         ; => 7 (integer)
(- 10 3.5)       ; => 6.5 (float - mixed types)
(- 100 20 30)    ; => 50 (multiple subtractions)
```

### `*`

Multiply numbers together.

#### Parameters

- `numbers...` - Zero or more numbers to multiply

#### Returns

Product of all numbers. Returns `1` if no arguments provided.
If all arguments are integers, returns integer; otherwise returns float.

#### Notes

Integer arithmetic is exact as long as the result fits in a signed 64-bit
integer, including intermediate results that later become zero. If the result
overflows, it is computed as a float.

#### Examples

```lisp
(*)              ; => 1
(* 2 3 4)        ; => 24 (integer)
(* 3 4.0)        ; => 12.0 (float - mixed types)
(* 5 -2)         ; => -10
```

### `/`

Divide numbers or compute reciprocal.

#### Parameters

- `number` - With one argument, returns the reciprocal (1/number)
- `dividend divisors...` - With multiple arguments, divides the first number by all subsequent numbers

#### Returns

Result of division. **Always returns a float**, even for integer arguments.

For integer division, use `quotient` instead.

#### Examples

```lisp
(/ 2)            ; => 0.5 (reciprocal: 1/2)
(/ 10 2)         ; => 5.0 (always float)
(/ 10 3)         ; => 3.333333...
(/ 100 2 5)      ; => 10.0 (multiple divisions: 100/2/5)
```

### `quotient`

Divide and truncate toward zero.

Use this instead of `/` when you need an integer result.

#### Parameters

- `dividend` - The number to be divided (integer or float)
- `divisor` - The number to divide by (integer or float)

#### Returns

Integer result of division, truncated toward zero. If either argument is a
float, the division is computed in floating point and then truncated. A
quotient too large for the integer range is returned as a float.

#### Examples

```lisp
(quotient 10 3)      ; => 3
(quotient 17 5)      ; => 3
(quotient -17 5)     ; => -3
(quotient 7 2.0)     ; => 3
(quotient 7.5 2)     ; => 3 (float operands, integer result)
(quotient 10.8 3.2)  ; => 3
```

#### Errors

Returns an error on division by zero, or if an argument is not a number.

#### Notes

Float operands are no longer truncated first: `(quotient 7.5 2)` used to be
computed as `7 / 2` and now truncates the real quotient `3.75`.

#### See Also

- `remainder` - Remainder of division (sign follows dividend)
- `/` - Regular division (returns float)

### `remainder`

Remainder of division. The result has the same sign as the dividend.

#### Parameters

- `dividend` - The number to be divided (integer or float)
- `divisor` - The number to divide by (integer or float)

#### Returns

Remainder after division, with the sign of the dividend. Integer arguments
return an integer; if either argument is a float, the result is a float.

#### Examples

```lisp
(remainder 17 5)     ; => 2
(remainder 10 3)     ; => 1
(remainder 20 5)     ; => 0
(remainder -17 5)    ; => -2
(remainder 7.5 2)    ; => 1.5 (float)
(remainder -7.5 2)   ; => -1.5 (float)
```

#### Errors

Returns an error on division by zero, or if an argument is not a number.

#### Notes

Float operands are no longer truncated first: `(remainder 7.5 2)` used to
return `1` and now returns `1.5`.

#### See Also

- `floor` - Floor division (rounds toward negative infinity)
- `modulo` - Modulo operation (result has same sign as divisor)
- `quotient` - Integer division
- `/` - Regular division (returns float)

### `floor`

Floor - round down, or divide and round toward negative infinity.

#### Parameters

- `number` - With one argument, rounds that number down to an integer
- `dividend divisor` - With two arguments, divides and rounds the quotient toward negative infinity

#### Returns

Integer result, rounded toward negative infinity. With two arguments, a float
quotient is computed first, then rounded. A value too large for the integer
range is returned as a float.

#### Examples

```lisp
(floor 7 3)      ; => 2
(floor -7 3)     ; => -3
(floor 7 -3)     ; => -3
(floor -7 -3)    ; => 2
(floor 7.5)      ; => 7 (one argument)
(floor -7.5)     ; => -8
(floor 7.5 2)    ; => 3
(floor -7.5 2)   ; => -4
(floor 6.9 2.5)  ; => 2
(floor 7 2.0)    ; => 3
```

#### Errors

Returns an error on division by zero, if the number of arguments is not one or
two, or if an argument is not a number.

#### Notes

Two-argument float operands are no longer truncated first: `(floor 6.9 2.5)`
used to be computed as `6 / 2` and now floors the real quotient `2.76`.

#### See Also

- `modulo` - Modulo operation (result has same sign as divisor)
- `quotient` - Integer division (truncates toward zero)
- `remainder` - Remainder of division (sign follows dividend)
- `ceiling` - Round up
- `/` - Regular division (returns float)

### `modulo`

Modulo operation - returns the remainder of division with the sign of the divisor.

#### Parameters

- `dividend` - The number to be divided (integer or float)
- `divisor` - The number to divide by (integer or float)

#### Returns

Remainder after division, with the sign of the divisor. Integer arguments
return an integer; if either argument is a float, the result is a float.

#### Examples

```lisp
(modulo 7 3)     ; => 1
(modulo -7 3)    ; => 2
(modulo 7 -3)    ; => -2
(modulo -7 -3)   ; => -1
(modulo 7.5 2)   ; => 1.5 (float)
(modulo -7.5 2)  ; => 0.5 (float)
(modulo 7 2.5)   ; => 2 (float)
(modulo 6.0 2)   ; => 0 (float)
```

#### Errors

Returns an error on division by zero, or if an argument is not a number.

#### Notes

Float operands are no longer truncated first: `(modulo -7.5 2)` used to return
`1` and now returns `0.5`.

#### See Also

- `floor` - Floor division (rounds toward negative infinity)
- `quotient` - Integer division (truncates toward zero)
- `remainder` - Remainder of division (sign follows dividend)
- `/` - Regular division (returns float)

### `even?`

Test if number is even.

#### Parameters

- `n` - Number to test (integer or float)

#### Returns

`#t` if number is even, `#f` if odd.

#### Examples

```lisp
(even? 4)    ; => #t
(even? 5)    ; => #f
(even? 0)    ; => #t
(even? -2)   ; => #t
(even? 3.0)  ; => #f (converts to integer)
```

#### Notes

Integer arguments are tested exactly across the full 64-bit range. Float
arguments are truncated to an integer before testing; a non-finite float is
an error.

#### See Also

- `odd?` - Test if number is odd
- `quotient` - Integer division
- `remainder` - Integer remainder

### `odd?`

Test if number is odd.

#### Parameters

- `n` - Number to test (integer or float)

#### Returns

`#t` if number is odd, `#f` if even.

#### Examples

```lisp
(odd? 5)     ; => #t
(odd? 4)     ; => #f
(odd? 1)     ; => #t
(odd? -3)    ; => #t
(odd? 2.0)   ; => #f (converts to integer)
```

#### Notes

Integer arguments are tested exactly across the full 64-bit range. Float
arguments are truncated to an integer before testing; a non-finite float is
an error.

#### See Also

- `even?` - Test if number is even
- `quotient` - Integer division
- `remainder` - Integer remainder

### `max`

Return the largest of the given numbers.

#### Parameters

- `numbers...` - One or more numbers to compare

#### Returns

The maximum argument. The result type follows the winning argument: an
integer if the largest value is an integer, a float if it is a float.

#### Examples

```lisp
(max 1 3 2)      ; => 3 (integer)
(max -5 -2 -10)  ; => -2 (integer)
(max 1 2.5 2)    ; => 2.5 (float)
(max 3 2.5)      ; => 3 (integer)
(max 42)         ; => 42 (single argument)
```

#### Errors

Returns error if no arguments are provided or if any argument is not a number.

#### See Also

- `min` - Return the smallest number
- `>` - Greater-than comparison

### `min`

Return the smallest of the given numbers.

#### Parameters

- `numbers...` - One or more numbers to compare

#### Returns

The minimum argument. The result type follows the winning argument: an
integer if the smallest value is an integer, a float if it is a float.

#### Examples

```lisp
(min 1 3 2)      ; => 1 (integer)
(min -5 -2 -10)  ; => -10 (integer)
(min 1 2.5 2)    ; => 1 (integer)
(min 2.5 3)      ; => 2.5 (float)
(min 42)         ; => 42 (single argument)
```

#### Errors

Returns error if no arguments are provided or if any argument is not a number.

#### See Also

- `max` - Return the largest number
- `<` - Less-than comparison

### `logand`

Bitwise AND of integers.

#### Parameters

- `integers...` - Zero or more integers

#### Returns

Bitwise AND of all arguments. With no arguments, returns -1 (all bits set, the identity element).

#### Examples

```lisp
(logand 15 7)        ; => 7  (0b1111 & 0b0111)
(logand 12 10)       ; => 8  (0b1100 & 0b1010 = 0b1000)
(logand)             ; => -1 (identity)
(logand 42)          ; => 42 (single argument)
(logand -1 6)        ; => 6  (-1 has all bits set)
```

#### Errors

Returns error if any argument is not an integer.

#### See Also

- `logior` - Bitwise inclusive OR
- `logxor` - Bitwise exclusive OR
- `lognot` - Bitwise NOT

### `logior`

Bitwise inclusive OR of integers.

#### Parameters

- `integers...` - Zero or more integers

#### Returns

Bitwise inclusive OR of all arguments. With no arguments, returns 0 (no bits set, the identity element).

#### Examples

```lisp
(logior 12 10)       ; => 14 (0b1100 | 0b1010 = 0b1110)
(logior 8 1)         ; => 9  (0b1000 | 0b0001 = 0b1001)
(logior)             ; => 0  (identity)
(logior 1 2 4 8)     ; => 15 (variadic)
```

#### Errors

Returns error if any argument is not an integer.

#### See Also

- `logand` - Bitwise AND
- `logxor` - Bitwise exclusive OR

### `logxor`

Bitwise exclusive OR (XOR) of integers.

#### Parameters

- `integers...` - Zero or more integers

#### Returns

Bitwise exclusive OR of all arguments. With no arguments, returns 0 (the identity element).

#### Examples

```lisp
(logxor 12 10)       ; => 6  (0b1100 ^ 0b1010 = 0b0110)
(logxor 8 1)         ; => 9  (0b1000 ^ 0b0001 = 0b1001)
(logxor 42 42)       ; => 0  (x ^ x = 0)
(logxor)             ; => 0  (identity)
```

#### Errors

Returns error if any argument is not an integer.

#### See Also

- `logand` - Bitwise AND
- `logior` - Bitwise inclusive OR

### `lognot`

Bitwise NOT (complement) of an integer.

#### Parameters

- `integer` - An integer

#### Returns

The bitwise complement of the integer. Equivalent to `-(n+1)` in two's complement.

#### Examples

```lisp
(lognot 0)           ; => -1  (all bits flipped to 1)
(lognot -1)          ; => 0   (all bits flipped to 0)
(lognot 5)           ; => -6
(lognot (lognot 42)) ; => 42  (double negation)
```

#### Errors

Returns error if the argument is not an integer.

#### See Also

- `logand` - Bitwise AND

### `ash`

Arithmetic shift - shift bits left or right.

#### Parameters

- `integer` - The integer to shift
- `count` - Number of bits to shift (positive = left, negative = right)

#### Returns

The value shifted by `count` bits. Left shift multiplies by 2^count. Right
shift divides by 2^count with sign extension (arithmetic shift).

The result is an exact integer while it fits in a signed 64-bit integer; a
larger left shift returns a float, and a shift too large for a float is an
error. Shifting right by 63 or more bits returns `0` or `-1` (the sign).

#### Examples

```lisp
(ash 1 3)            ; => 8   (1 << 3 = 8)
(ash 2 3)            ; => 16  (2 << 3 = 16)
(ash 8 -3)           ; => 1   (8 >> 3 = 1)
(ash 7 -1)           ; => 3   (7 >> 1 = 3, truncates)
(ash 42 0)           ; => 42  (no shift)
(ash -4 -1)          ; => -2  (sign-extending right shift)
```

#### Errors

Returns error if either argument is not an integer, or if a left shift
overflows the floating-point range.

#### See Also

- `logand` - Bitwise AND

### `logcount`

Count the number of 1-bits in an integer (Hamming weight).

#### Parameters

- `integer` - An integer

#### Returns

For non-negative integers: the number of 1-bits. For negative integers: the number of 0-bits in two's complement representation.

#### Examples

```lisp
(logcount 0)         ; => 0
(logcount 1)         ; => 1
(logcount 7)         ; => 3  (0b111)
(logcount 15)        ; => 4  (0b1111)
(logcount 42)        ; => 3  (0b101010)
```

#### Errors

Returns error if the argument is not an integer.

#### See Also

- `logand` - Bitwise AND

### `abs`

Absolute value of a number.

#### Parameters

- `number` - An integer or float

#### Returns

The absolute value. Integer input returns an integer; float input returns a float.

#### Examples

```lisp
(abs -3)     ; => 3
(abs 3)      ; => 3
(abs -2.5)   ; => 2.5 (float)
(abs 0)      ; => 0
```

#### Errors

Returns an error if the argument is not a number.

#### See Also

- `float` - Convert a number to a float

### `sqrt`

Square root.

#### Parameters

- `number` - A non-negative number

#### Returns

The square root as a float, even for perfect squares.

#### Examples

```lisp
(sqrt 16)   ; => 4 (float)
(sqrt 2)    ; => 1.4142135623730951
(sqrt 0)    ; => 0
```

#### Errors

Returns an error if the argument is negative or not a number.

#### See Also

- `expt` - Raise a number to a power

### `sin`

Sine of an angle in radians.

#### Parameters

- `number` - An angle in radians

#### Returns

The sine as a float.

#### Examples

```lisp
(sin 0)                   ; => 0
(sin 1.5707963267948966)  ; => 1
```

#### Errors

Returns an error if the argument is not a number or the result is not finite.

#### See Also

- `cos` - Cosine
- `tan` - Tangent

### `cos`

Cosine of an angle in radians.

#### Parameters

- `number` - An angle in radians

#### Returns

The cosine as a float.

#### Examples

```lisp
(cos 0)                   ; => 1
(cos 3.141592653589793)   ; => -1
```

#### Errors

Returns an error if the argument is not a number or the result is not finite.

#### See Also

- `sin` - Sine
- `tan` - Tangent

### `tan`

Tangent of an angle in radians.

#### Parameters

- `number` - An angle in radians

#### Returns

The tangent as a float.

#### Examples

```lisp
(tan 0)                   ; => 0
(tan 0.7853981633974483)  ; => 1
```

#### Errors

Returns an error if the argument is not a number or the result is not finite.

#### See Also

- `sin` - Sine
- `cos` - Cosine

### `asin`

Arcsine, in radians.

#### Parameters

- `number` - A number between -1 and 1 inclusive

#### Returns

The angle in radians as a float, in the range [-pi/2, pi/2].

#### Examples

```lisp
(asin 1)   ; => 1.5707963267948966
(asin 0)   ; => 0
```

#### Errors

Returns an error if the argument is outside [-1, 1] or not a number.

#### See Also

- `acos` - Arccosine
- `sin` - Sine

### `acos`

Arccosine, in radians.

#### Parameters

- `number` - A number between -1 and 1 inclusive

#### Returns

The angle in radians as a float, in the range [0, pi].

#### Examples

```lisp
(acos 1)    ; => 0
(acos -1)   ; => 3.141592653589793
```

#### Errors

Returns an error if the argument is outside [-1, 1] or not a number.

#### See Also

- `asin` - Arcsine
- `cos` - Cosine

### `atan`

Arctangent, in radians.

#### Parameters

- `number` - With one argument, the tangent value
- `y x` - With two arguments, the arctangent of `y / x` using the signs of both arguments (the `atan2` form)

#### Returns

The angle in radians as a float. The one-argument form is in the range
[-pi/2, pi/2]; the two-argument form is in the range [-pi, pi].

#### Examples

```lisp
(atan 1)      ; => 0.7853981633974483
(atan 1 1)    ; => 0.7853981633974483
(atan 1 -1)   ; => 2.356194490192345
```

#### Errors

Returns an error if the number of arguments is not one or two, or if an
argument is not a number.

#### See Also

- `atan2` - Two-argument arctangent
- `tan` - Tangent

### `atan2`

Two-argument arctangent.

#### Parameters

- `y` - The ordinate
- `x` - The abscissa

#### Returns

The angle in radians of the point (`x`, `y`) as a float, in the range
[-pi, pi]. Same as `(atan y x)`.

#### Examples

```lisp
(atan2 1 1)     ; => 0.7853981633974483
(atan2 -1 -1)   ; => -2.356194490192345
(atan2 0 -1)    ; => 3.141592653589793
```

#### Errors

Returns an error if either argument is not a number.

#### See Also

- `atan` - Arctangent

### `exp`

Exponential function, e raised to a power.

#### Parameters

- `number` - The exponent

#### Returns

e**number as a float.

#### Examples

```lisp
(exp 0)   ; => 1
(exp 1)   ; => 2.718281828459045
```

#### Errors

Returns an error if the argument is not a number or the result is not finite.

#### See Also

- `log` - Natural logarithm
- `expt` - Raise a number to a power

### `log`

Natural logarithm.

#### Parameters

- `number` - A positive number

#### Returns

The natural logarithm (base e) as a float.

#### Examples

```lisp
(log 1)                   ; => 0
(log 2.718281828459045)   ; => 1
```

#### Errors

Returns an error if the argument is not positive or not a number.

#### See Also

- `exp` - Exponential function
- `expt` - Raise a number to a power

### `expt`

Raise a number to a power.

#### Parameters

- `base` - The base (integer or float)
- `exponent` - The exponent (integer or float)

#### Returns

`base` raised to `exponent`. When both arguments are integers and the exponent
is non-negative, the result is computed exactly and is an integer unless it
overflows, in which case a float is returned. All other cases use floating
point and return a float.

#### Examples

```lisp
(expt 2 10)    ; => 1024 (integer)
(expt 2 0)     ; => 1
(expt 0 0)     ; => 1
(expt -2 3)    ; => -8
(expt 2 -1)    ; => 0.5 (float)
(expt 2.0 3)   ; => 8 (float)
(expt 4 0.5)   ; => 2 (float)
(expt 3 39)    ; => 4052555153018976267 (exact integer)
```

#### Errors

Returns an error on division by zero (`(expt 0 -1)`), if an argument is not a
number, or if the result is not finite.

#### See Also

- `exp` - e raised to a power
- `sqrt` - Square root

### `float`

Convert a number to a float.

#### Parameters

- `number` - An integer or float

#### Returns

The value as a float.

#### Examples

```lisp
(float 3)     ; => 3 (float)
(float 2.5)   ; => 2.5
```

#### Errors

Returns an error if the argument is not a number.

#### See Also

- `abs` - Absolute value

### `truncate`

Round a number toward zero.

#### Parameters

- `number` - An integer or float

#### Returns

The number rounded toward zero, as an integer. A value too large for the
integer range is returned as a float.

#### Examples

```lisp
(truncate 1.9)    ; => 1
(truncate -1.9)   ; => -1
(truncate 3)      ; => 3
```

#### Errors

Returns an error if the argument is not a number.

#### See Also

- `floor` - Round down
- `ceiling` - Round up
- `round` - Round to nearest

### `ceiling`

Round a number up toward positive infinity.

#### Parameters

- `number` - An integer or float

#### Returns

The number rounded up, as an integer. A value too large for the integer range
is returned as a float.

#### Examples

```lisp
(ceiling 1.2)    ; => 2
(ceiling -1.2)   ; => -1
(ceiling 3)      ; => 3
```

#### Errors

Returns an error if the argument is not a number.

#### See Also

- `floor` - Round down
- `truncate` - Round toward zero
- `round` - Round to nearest

### `round`

Round a number to the nearest integer, with ties going to even.

#### Parameters

- `number` - An integer or float

#### Returns

The nearest integer. Exact halves round to the nearest even integer. A value
too large for the integer range is returned as a float.

#### Examples

```lisp
(round 2.5)    ; => 2
(round 3.5)    ; => 4
(round -2.5)   ; => -2
(round 1.4)    ; => 1
(round 1.6)    ; => 2
(round 5)      ; => 5
```

#### Errors

Returns an error if the argument is not a number.

#### See Also

- `floor` - Round down
- `ceiling` - Round up
- `truncate` - Round toward zero

### `random`

Uniform pseudo-random number.

#### Parameters

- `number` - A positive integer bound, or a positive float bound

#### Returns

With a positive integer `n`, a uniformly distributed integer in `[0, n)`.
With a positive float `x`, a uniformly distributed float in `[0, x)`.

#### Examples

```lisp
(random 10)   ; => an integer from 0 to 9
(random 1.0)  ; => a float from 0 up to (but not including) 1
(random 1)    ; => 0
```

#### Errors

Returns an error if the argument is not a number or not positive.

#### Notes

The generator is seeded from the clock on first use. Use `random-seed` to
reproduce a sequence.

#### See Also

- `random-seed` - Reseed the generator

### `random-seed`

Reseed the pseudo-random number generator.

#### Parameters

- `seed` - An integer seed

#### Returns

`nil`.

#### Examples

```lisp
(random-seed 42)
(define a (random 1000))
(random-seed 42)
(define b (random 1000))
(= a b)   ; => #t (the same seed reproduces the sequence)
```

#### Errors

Returns an error if the seed is not an integer.

#### See Also

- `random` - Uniform pseudo-random number

---

## Async I/O

The `async-io` library (`lisp/async-io.lisp`, loaded with
`(require 'async-io)`) wraps the blocking `http`, `net` and `tty` module
operations as fiber-blocking functions. Each wrapper accepts the same
arguments and keyword options as its blocking counterpart and returns the
same values or signals the same errors. Instead of blocking the thread, a
wrapper steps the underlying handle with a zero-timeout operation and, when
that returns `'timeout`, suspends only the calling fiber through `await`
until the handle is ready again.

### `async-io` library

The library requires `async` and lives in its own `async-io` package. It
loads with no host grants; each wrapper checks lazily that its module was
granted and signals `program-error` naming the missing module otherwise.

```lisp
(require 'async)
(require 'async-io)
(use-package 'async)
(use-package 'async-io)

(run
  (lambda ()
    (let ((s (http:open "http://example.com/")))
      (unwind-protect
          (let ((head (http-response s)))
            (do ((chunk (http-read s) (http-read s))
                 (n 0 (+ n (string-length chunk))))
                ((null? chunk) (list (alist-get 'status head) n))))
        (http:close s)))))
```

Wrappers are ordinary functions: they return values, not promises. Use
`spawn`/`join`/`await`/`with-timeout` to run several of them concurrently.
Raw module builtins keep working unchanged: `http:read`, `http:request :async
#t` + `http:step`, `net:connect :async #t`, `net:wait` and `tty:wait` do not
suspend fibers.

#### Exports and timeout behavior

| Wrapper           | Underlying op                                                      | Returns                                                   | `:timeout` default                                        | `:timeout 0`                                                          | Handle ownership                                                                                                                         |
| ----------------- | ------------------------------------------------------------------ | --------------------------------------------------------- | --------------------------------------------------------- | --------------------------------------------------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------- |
| `http-request`    | `http:request :async #t` + `http:step`                             | result alist                                              | none (waits; request inactivity timeout applies)          | engine inactivity budget disabled (not a single-step mode)            | owns the request handle; always closes it (success, error, timeout, cancel, exit)                                                        |
| `http-response`   | `http:response` steps                                              | head alist or `'timeout`                                  | none (waits for head; request inactivity timeout applies) | one step, `'timeout` if not ready, never suspends                     | none (caller's stream)                                                                                                                   |
| `http-read`       | `http:read` steps                                                  | chunk (string or bytevector), `nil` at EOF, or `'timeout` | none (same)                                               | same                                                                  | none                                                                                                                                     |
| `net-connect`     | `net:connect :async #t` + `net:step`                               | connection handle                                         | 30000                                                     | blocking one-step connect: handle or exact error, closes on failure   | owns the new handle; closes unless it returns successfully                                                                               |
| `net-read`        | `net:read` steps                                                   | bytevector, `nil` at EOF, or `'timeout`                   | 30000                                                     | one step, `'timeout`                                                  | none                                                                                                                                     |
| `net-read-line`   | `net:read-line` steps                                              | string, `nil` at EOF, or `'timeout`                       | 30000                                                     | one step, `'timeout`                                                  | none                                                                                                                                     |
| `net-start-tls`   | connect finish + `net:start-tls :async #t` + `net:step`            | connection handle                                         | 30000                                                     | blocking one-step handshake: handle or exact error, closes on failure | closes on handshake failure/timeout/cancel; keeps on success and on pre-handshake errors                                                 |
| `net-write`       | `net:write-step` steps                                             | integer bytes written                                     | 30000                                                     | blocking single attempt: byte count or close + `:timeout`             | closes on timeout/socket error; closes on cancel/with-timeout/exit while pending; keeps tombstone on latched connect errors/`net:cancel` |
| `tty-read-byte`   | `tty:input-available?` + `tty:read-byte-timeout 0` + `:input` wait | byte integer, or `nil` at EOF                             | none (use `with-timeout`)                                 | —                                                                     | none                                                                                                                                     |
| `tty-wait-resize` | `tty:resized?` + `:resize` wait                                    | `#t`                                                      | none (use `with-timeout`)                                 | —                                                                     | none                                                                                                                                     |

Options are passed through verbatim; the wrapper appends its own override
(`:timeout 0`, `:async #t` or `:async nil`) at the end, relying on the C
parsers' last-value-wins rule. All argument and option validation is done by
the underlying C builtin, so error types, messages and timing match the
blocking call; the Lisp layer never parses keys. A malformed option list is
passed through so the C validator raises its exact error.

Read/response/read-line wrappers compute one absolute deadline from the
`async` clock seam for the whole call once the first zero-timeout step
returns `'timeout`. A positive timeout that expires returns `'timeout` and
leaves the handle open with its state retained. The handle's own deadlines
(a connect attempt or handshake budget, the HTTP request's inactivity
timeout) wake the scheduler through its wait interface; the next step raises
the module's exact `network-error` (`:timeout`, `:socket`, `:tls`,
`:cancelled`, ...). `net-connect` and `net-start-tls` report a positive
timeout as that latched `network-error :timeout` and close the handle, like
the blocking calls. Ready beats expiry: a final step that finds a ready
handle delivers its data/error before the wrapper's budget is considered
expired.

#### `http-request`

```
(http-request URL [OPTIONS...]) -> alist | (signals)
```

Perform a collected HTTP(S) request without blocking the scheduler. Takes
`http:request`'s exact arguments and keyword options (including `:async`,
which the wrapper overrides) and returns the same result alist or signals the
same error objects and messages. The first `http:step` runs synchronously
(validation and small/direct completions do not suspend); while `:pending`
the wrapper awaits the request handle, driven by its socket and its own
inactivity deadline, and steps again. The wrapper adds no total-call
deadline: `:timeout` remains the engine inactivity budget (default 30000 ms,
`0` disables it). The request handle it owns is always closed, including on
success, error, timeout, cancellation, `with-timeout`, `exit` and interrupt;
the returned result alist is independent of the handle. Requires the `http`
module.

```lisp
(run (lambda ()
  (list
    (alist-get 'status (http-request "https://example.com/a"))
    (alist-get 'status (http-request "https://example.org/b")))))
```

#### `http-response`

```
(http-response STREAM [:timeout MS]) -> alist | 'timeout
```

Wait for an HTTP stream's status and headers. Takes `http:response`'s exact
arguments. With `:timeout` omitted, waits for the head while the stream's own
inactivity timeout still applies. `:timeout 0` steps once and returns
`'timeout` without suspending. Never closes the caller's stream. Requires the
`http` module.

#### `http-read`

```
(http-read STREAM [:timeout MS]) -> string | bytevector | nil | 'timeout
```

Wait for the next body chunk. Takes `http:read`'s exact arguments. Returns a
string (text, UTF-8 boundaries preserved) or bytevector (`:binary`), `nil` at
end of stream, or `'timeout`. `:timeout 0` steps once and never suspends.
Never closes the caller's stream. Requires the `http` module.

#### `net-connect`

```
(net-connect HOST PORT [OPTIONS...]) -> connection | (signals)
```

Connect without blocking the scheduler. Takes `net:connect`'s exact
arguments and options (`:tls`, `:server-name`, `:ca`, `:public-only`,
`:timeout`, `:async`). The wrapper chooses the async strategy itself: a
user-supplied `:async` is overridden. With effective `:timeout 0` it runs the
blocking builtin's one-step connect path (returning the handle or signalling
its exact error). Otherwise it starts the dial with `:async #t`, advances it
with `net:step`, and awaits the handle between steps. A failed, timed-out,
cancelled, interrupted or exited dial closes the handle the wrapper created.
Requires the `net` module.

#### `net-read`

```
(net-read CONNECTION [:max N] [:timeout MS]) -> bytevector | nil | 'timeout
```

Wait for bytes from a connection. Takes `net:read`'s exact arguments. The
default total-call timeout is 30000 ms. `:timeout 0` steps once and returns
`'timeout` without suspending. Errors (including the underlying builtin
closing the connection on a socket failure) come from the C builtin
unchanged; a timeout leaves the connection open. Requires the `net` module.

#### `net-read-line`

```
(net-read-line CONNECTION [:timeout MS]) -> string | nil | 'timeout
```

Wait for a line. Takes `net:read-line`'s exact arguments. Default timeout
30000 ms; `:timeout 0` steps once. A partial line stays in the connection
across timeouts. Never closes the connection. Requires the `net` module.

#### `net-start-tls`

```
(net-start-tls CONNECTION [OPTIONS...]) -> connection | (signals)
```

Upgrade a connection to TLS without blocking the scheduler. Takes
`net:start-tls`'s exact arguments (`:server-name`, `:ca`, `:timeout`,
`:async`); `:async` is overridden. Effective `:timeout 0` runs the blocking
builtin's one-step handshake path. Otherwise a pending connect is finished
cooperatively with `await` + `net:step` (its latched connect error is raised
with the handle left open, like the blocking builtin's `require_connected`),
then the handshake starts with `:async #t`. Pre-handshake validation and
plaintext-guard errors leave the handle open; from the moment the handshake
starts, failure, timeout, cancellation, interrupt and `exit` close the
handle. Requires the `net` module.

#### `net-write`

```
(net-write CONNECTION DATA [:timeout MS]) -> integer | (signals)
```

Write all bytes of a string or bytevector without blocking the scheduler.
Takes `net:write`'s exact arguments and signals its exact error types,
messages and `error-data` (validation is the shared C `net:write` parser).
The first `net:write-step` runs synchronously: small writes complete without
suspending, and `:timeout 0` has the blocking builtin's single-attempt
semantics (bytes written, or close + `network-error :timeout`). While a write
is pending the wrapper awaits the connection; the C connection owns the write
deadline and reports writable-or-deadline-due readiness, so no Lisp timeout
arithmetic is involved. A timeout or socket error closes the connection like
`net:write`; a latched connect failure or `net:cancel` leaves the handle open
as a tombstone. Cancelling the fiber, `with-timeout` or `exit` while the write
is pending closes the connection (a partial write cannot be abandoned).
Requires the `net` module.

#### `tty-read-byte`

```
(tty-read-byte) -> byte | nil
```

Wait for one byte of terminal input and return it as an integer, or `nil` at
EOF. Checks `tty:input-available?` first (EOF counts as readable), reads with
`tty:read-byte-timeout 0`, and otherwise waits on an `:input` wait through the
scheduler. No timeout of its own; wrap in `with-timeout` for a bounded wait.
Requires the `tty` module.

#### `tty-wait-resize`

```
(tty-wait-resize) -> #t
```

Wait for the next terminal resize and return `#t`. Checks `tty:resized?`
first (which clears the flag) and otherwise waits on a `:resize` wait through
the scheduler. No timeout of its own; wrap in `with-timeout`. Requires the
`tty` module.

#### Grants and loading

Loading `async-io` requires no host module. Each wrapper signals
`program-error` `"async-io:<name>: the <module> module is not granted"` when
its module is missing. `http:open`, `http:step`, `http:close`, `http:cancel`,
`net:connecting?`, `net:close`, `net:cancel`, `net:connection?`,
`net:tls-backend`, `tty:size`, `tty:raw`, `tty:restore` and the other
immediate or non-blocking module builtins need no wrapper and remain
module-qualified calls.

#### Limits

- **Raw `net:write` stays blocking.** A fiber calling it can stall the
  scheduler on a full send window for up to its `:timeout` (default 30 s);
  `net:write` with `:timeout 0` is destructive (closes the connection and
  signals `:timeout`) and cannot be used as a step. Use `net:write-step` for a
  raw cooperative loop or `async-io:net-write` for the fiber-blocking wrapper;
  both share the blocking builtin's contract and close points.
- **Raw `http:request` stays blocking.** Use `async-io:http-request` for the
  collected fiber-blocking call, or `http:request :async #t` + `http:step` for
  a raw cooperative loop over a waitable request handle. Streaming
  (`http:open` + `http-response`/`http-read`) remains available for lazily
  pulled responses.
- **Raw builtins do not suspend.** `http:read`, `http:request :async #t`,
  `net:connect :async #t`, `net:read :timeout 0`, `net:wait` and `tty:wait`
  stay cooperative/blocking primitives. A pending raw blocking call inside a
  fiber blocks the scheduler until it returns.
- **Name resolution is synchronous** in `net-connect`, `http-request` and
  `http:open`.
- **Cancellation is cooperative**: a wrapper close runs through
  `unwind-protect`; streaming wrappers never close a caller's handle, so the
  caller's own `unwind-protect` must.

#### The concurrent fetch pattern

```lisp
(require 'async)
(require 'async-io)
(use-package 'async)
(use-package 'async-io)

(define (fetch url)
  (condition-case err
      (let ((s (http:open url)))
        (unwind-protect
            (let ((status (alist-get 'status (http-response s))))
              (do ((chunk (http-read s) (http-read s))
                   (n 0 (+ n (string-length chunk))))
                  ((null? chunk) (list url status n))))
          (http:close s)))
    (network-error (list url 'failed (error-message err)))))

(run
  (lambda ()
    (let ((f1 (spawn (lambda () (fetch "https://example.com"))))
          (f2 (spawn (lambda () (fetch "https://example.org")))))
      (with-timeout 5000
        (list (join f1) (join f2))))))
```

`http:open` and `http:close` stay immediate module builtins; the response and
read calls suspend only the calling fiber, and the `unwind-protect` closes
each stream on success, error and cancellation.

---

## Async

The `async` library (`lisp/async.lisp`, loaded with `(require 'async)`). It
provides promises as ordinary Lisp data, the callback and timer machinery
around them (`then`/`catch` chains, `all`/`any` combinators, deadline
promises and a `select` wait), and fibers that can `await` a pending promise
or a waitable handle without blocking other fibers. The scheduler `run`
drains the shared job queue, ticks timers and waits for pending handle and
terminal waits; a callback-style event loop remains the other way to drive
promises (for example inside `terminal:event-loop`).

### `async` library

The `async.lisp` library lives in its own `async` package, exports a public
API, and registers itself via `provide` so it can be loaded with `require`:

```lisp
(require 'async)
(use-package 'async)

(define p (make-promise))
(then p (lambda (v) (princ (format nil "got ~A~%" v))))
(resolve p 42)                         ; prints "got 42"
```

No host module is required to load the library or use promises. `select`
consults the `os` module's sleep only when it actually has to block and no
`:wait-fn` was supplied.

#### Design rules

- **Promises are data, not a C type.** A promise is a vector tagged with a
  private gensym holding its state (`:pending`, `:fulfilled`, `:rejected`),
  its outcome, its waiter list and an optional deadline. Compare promises
  with `eq?`: they are identity objects, not values to compare structurally.
- **Settlement never runs user code.** `resolve` and `reject` mark the
  promise and move its waiters onto a FIFO job queue; a single trampoline
  drains the queue. Every public entry that settles or registers callbacks
  drains once at its outer entry, so callbacks have run before the call
  returns — without recursive nesting. A callback that settles another
  promise only enqueues; the outer drain picks it up in order. A long
  `then` chain therefore settles iteratively rather than growing the stack.
- **Rejections hold error objects.** `reject` stores an error object
  verbatim (and wraps a non-error reason once in a `simple-error`), so a
  later handler or `await` sees the exact error: type, message, data and
  captured stack preserved. Re-signaling with `(signal err)` works directly.
- **Interrupts pass through.** A callback that signals `interrupt-error`
  re-signals it instead of turning it into a rejected promise; `exit`
  unwinds normally. If an interrupt aborts a drain, the remaining jobs stay
  queued and run on the next drain (or next `resolve`/`then`/`select`).
- **`select` is promise/timer-only; `run` owns the scheduler loop.** `select`
  never drives wait records and does not read stdin or poll handles. `run`
  gathers pending waits, computes one budget from timers and wait deadlines,
  blocks once per turn through the interpreter's wait provider (or
  `tty:wait` when terminal waits are pending, or a user `:poll-fn`), and
  settles ready or expired waits without running user code.
- **Waits are Lisp data owned by the awaiting fiber.** A wait record
  `{kind, handle, promise, deadline, owner}` lives in `*ops*`, a top-level
  binding in the `async` package (per interpreter). Settling a wait only
  fulfils its private promise through `settle-promise!`, which enqueues waiter
  jobs for the scheduler's next drain; it never resumes a fiber directly and
  never runs user code. A fiber's pending waits are dropped when it reaches
  `:fulfilled`, `:rejected` or `:aborted`.
- **Readiness, not stepping.** `await HANDLE` returns the handle when it can
  be operated on without waiting (or its next step is due), or when it is
  closed — the same readiness `net:wait` reports. `await` never calls an
  operation and never consumes data; callers such as the `async-io` wrappers
  step the handle afterwards with `:timeout 0`.
- **Closed handles are ready for `await`, not for `net:wait`/`tty:wait`.**
  Direct `net:wait` and `tty:wait` keep raising `network-error :closed` for a
  closed handle. The scheduler filters closed handles and settles their
  waits as ready, so the awaiting wrapper's next operation reports the
  module's exact `network-error :closed` without aborting another task.
- **Fibers suspend at `await`.** A fiber is a first-class object with a
  result promise. `spawn` queues a start job; `await` suspends the current
  fiber when its promise is pending and resumes it with the value (or raises
  the rejection at the await point). `condition-case` handlers and
  `unwind-protect` cleanups may themselves await.
- **C islands are barriers.** A pending `await` inside a C call boundary
  (macro expansion, `load`/`require`, a host builtin that calls Lisp)
  signals `program-error` naming the boundary. `await` on an already-settled
  promise never suspends and works anywhere.
- **Cancellation is a catchable, sticky condition.** `cancel` signals
  `cancel-error` at a parked await point so cleanups run; a later `await` in
  the same fiber raises it again without suspending. A `:new` fiber is
  rejected without running its thunk.
- **The scheduler is a library.** `run` drains the job queue, ticks timers
  and blocks through `:wait-fn` (default `os:sleep` slices) until the root
  fiber settles; it does not own handles or poll I/O yet. A deadlocked root
  signals `program-error`.

#### Public symbols exported from the `async` package

- `make-promise`, `promise?`, `pending?`, `settled?`
- `resolve`, `reject`
- `then`, `catch`
- `all`, `any`
- `delay`, `tick`
- `select`
- `drain`
- `await`, `spawn`, `join`, `cancel`
- `fiber?`, `fiber-state`
- `run`, `with-timeout`

Note: `join` is also the name of the core string-joining builtin. After
`(use-package 'async)`, unqualified `join` resolves to the fiber `join`;
use `core:join` (or do not `use-package` `async`) when you need string join.

Internal helpers (the private `async::` package syntax) hold the promise
layout, job queue and timer list; they are not part of the public API. The
core runtime primitives behind fibers are named `%fiber-...` and are internal
to `lisp/async.lisp`.

#### Promise lifecycle

```lisp
(define p (make-promise))      ; :pending
(pending? p)                   ; => #t
(then p (lambda (v) (+ v 1)))  ; derived promise, still pending
(resolve p 41)                 ; p is now :fulfilled
```

A promise settles at most once. `resolve` and `reject` on a settled promise
are no-ops returning the promise, so the first settlement always wins. This
is what lets multiple callback sources (a reply and a timeout) race safely.

#### `make-promise`

Return a new pending promise.

#### `promise?`

Return `#t` when the argument is a promise object, `#f` otherwise. Never
raises. Promises are identity objects: `(eq? p q)` compares them.

#### `pending?`

Return `#t` while the promise is pending. Signals `type-error` for a
non-promise.

#### `settled?`

Return `#t` when the promise is fulfilled or rejected. Signals `type-error`
for a non-promise. Does not advance timers: a `delay` promise settles only
when `tick` or `select` observes its deadline.

#### `resolve`

```
(resolve P VALUE) -> P
```

Fulfil promise `P` with `VALUE` and return `P`. `VALUE` is stored verbatim,
even when it is itself a promise (`resolve` never adopts). Signals
`type-error` for a non-promise. A no-op if `P` is already settled.

#### `reject`

```
(reject P REASON) -> P
```

Reject promise `P` and return `P`. `REASON` is stored verbatim when it is an
error object; any other value is wrapped once in a `simple-error` whose
message is `(format nil "~A" reason)`. Signals `type-error` for a
non-promise. A no-op if `P` is already settled.

#### `then`

```
(then P ON-FULFILLED [ON-REJECTED]) -> derived-promise
```

Attach callbacks to `P` and return a fresh derived promise. `ON-FULFILLED`
receives the value; `ON-REJECTED` receives the error object. Each handler
may be `nil` (or omitted), in which case that outcome passes through
verbatim.

- A handler that returns normally fulfils the derived promise with its
  return value. If that value is a promise, the derived promise adopts it
  (fulfils or rejects with its eventual outcome). Returning the derived
  promise itself rejects it with `program-error`.
- A handler that raises rejects the derived promise with that exact error
  object. `interrupt-error` is re-signaled instead.
- If `P` is already settled, the derived promise settles before `then`
  returns (outside a drain); inside a callback, the job runs later in the
  same drain.

#### `catch`

```
(catch P ON-REJECTED) -> derived-promise
```

Shorthand for `(then P nil ON-REJECTED)`: `ON-REJECTED` handles a rejection
and fulfilments pass through unchanged.

#### `all`

```
(all PROMISES) -> promise
```

Return a promise fulfilled with the list of input values in input order when
every promise in `PROMISES` fulfils. The first rejection rejects the derived
promise with that exact error object. `(all '())` fulfils immediately with
`nil`. Signals `type-error` for a non-list or a non-promise element.

#### `any`

```
(any PROMISES) -> promise
```

Return a promise fulfilled with the first input to fulfil. When every input
rejects, the derived promise is rejected with the first rejection in list
order. `(any '())` rejects with a `simple-error` object. Signals
`type-error` for a non-list or a non-promise element.

#### `delay`

```
(delay MS) -> promise
```

Return a promise fulfilled with `nil` after `MS` milliseconds. `MS` must be
a non-negative integer (`type-error` otherwise). `(delay 0)` returns an
already fulfilled promise. A positive delay records an absolute deadline and
fulfils when `tick` or `select` observes that the deadline has passed; a
pending delay is held in the library's timer list until then, and settling
it early (for example with `reject`) removes it.

#### `tick`

```
(tick) -> integer
```

Resolve every delay promise whose deadline has passed, drop already-settled
promises from the timer list, drain any callbacks the settlements queued,
and return how many delays were resolved. Call it from a loop's tick handler
when driving `delay` promises without `select`.

#### `select`

```
(select PROMISES [TIMEOUT-MS [OPTS]]) -> result | 'timeout
```

Wait until one of the promises settles or `TIMEOUT-MS` expires, returning
the first settled promise in input list order as an alist:

```lisp
((promise . P) (status . :fulfilled) (value . V))
((promise . P) (status . :rejected)  (error . E))
```

or the symbol `'timeout` when the timeout expires with nothing settled.

- `PROMISES` is a list of promise objects; an empty list is allowed only
  with a timeout (`program-error` otherwise).
- `TIMEOUT-MS` is `nil` (wait forever) or a non-negative integer. `0` polls
  without waiting.
- `OPTS` is an alist; `:wait-fn` overrides the blocking primitive. Wait
  functions have the same shape as `terminal:event-loop`'s `:wait-fn`:
  they are called with a millisecond budget (integer) or `nil` to wait
  forever, and their return value is ignored — `select` rechecks promises
  and timers after each call. With no `:wait-fn`, `select` sleeps in slices
  of at most 100 ms using `os:sleep` (sleeping in Lisp between slices keeps
  Ctrl-C responsive) and signals `program-error` when it would wait forever
  or the `os` module is not granted.

`select` ticks timers on every pass, so it also advances delays that are not
in its own promise list. Promises already settled when `select` is called
return immediately, even with a `0` timeout; a settlement made during the
final wait wins over an expired timeout.

#### `drain`

```
(drain) -> nil
```

Run queued promise callbacks to exhaustion. Every public entry that settles
or registers callbacks drains automatically, so `drain` is rarely needed in
user code; it is useful after an interrupted drain left jobs queued (or for
a host loop that wants an explicit turn). Calling it from inside a callback
is a no-op.

#### Fiber lifecycle and `await`

```lisp
(require 'async)
(use-package 'async)

(run (lambda ()                       ; root fiber
       (let ((p (make-promise)))
         (spawn (lambda () (resolve p 41)))
         (+ 1 (await p)))))           ; => 42
```

A fiber runs until its thunk returns (`:fulfilled`, result promise fulfilled
with the value), raises an uncaught ordinary error (`:rejected`, result
promise rejected with the exact error object), or suspends at an `await`
(`:suspended`). `interrupt-error` and `exit` are not converted into fiber
rejections: the fiber becomes `:aborted` with the error stored and the
condition propagates outward; `join` on an aborted fiber re-signals it.

#### `await`

```
(await WAITABLE [TIMEOUT-MS]) -> value | handle | 'timeout
```

Wait for a promise or a waitable handle. `WAITABLE` must be a promise
(`promise?`) or a generic handle (`%handle?`); anything else signals
`type-error` `"async:await: expected a promise or waitable handle"`.
`TIMEOUT-MS` is `nil`/omitted (no deadline), `0` (poll once without
suspending), or a positive integer; anything else signals `type-error`
`"async:await: timeout must be nil or a non-negative integer"`.

**Promises.** A fulfilled promise returns its value; a rejected promise
re-signals its exact error object at the await point. Both ignore the
timeout and work anywhere (including C islands). A pending promise:

- with no timeout: suspends the current fiber until it settles; resuming with
  a value returns it, resuming with an error raises it at the await point (so
  `condition-case` and `unwind-protect` around the await work);
- with `TIMEOUT-MS` `0`: returns `'timeout` without suspending;
- with a positive timeout: suspends after racing the promise against
  `(delay TIMEOUT-MS)`. The promise winning returns its value or re-signals
  its exact error and settles the losing timer away without draining; the
  timer winning returns `'timeout` (the promise's race waiter stays until it
  settles, as with `with-timeout`).

**Waitable handles.** `await` returns the handle itself when it is ready to
be operated on without waiting, or when it is closed. Readiness is exactly
what `net:wait` would report: the handle's own readiness callback, a due
step (`wait_ms() == 0`), or a readable/writable poll source. Readiness means
"step me": `await` never calls an operation and never consumes data. The
caller performs the operation after `await` returns (the `async-io` wrappers
do). A closed handle returns immediately anywhere; the next operation raises
the module's exact `network-error :closed`.

A pending handle returns `'timeout` without suspending when `TIMEOUT-MS` is
`0`. With no timeout or a positive one, `await` records a `:handle` wait for
the current fiber and suspends; the scheduler resumes it with the handle when
it becomes ready or closed, or with `'timeout` when its deadline expires
(ready/closed wins at the same instant). Cancellation resumes the await point
with `cancel-error`. A non-waitable handle signals `type-error` from the
shared wait validation, with `"async:await"` as the caller name. Several
fibers may await one handle; each gets its own wait and all settle on
readiness in registration order.

**Errors.** Pending `await` on a promise or handle outside a fiber signals
`program-error` `"async:await: no running fiber"`; inside a C island within a
fiber it signals `program-error` naming the boundary (`"async:await: cannot
suspend across C boundary '<name>'"`). No wait record is left behind when
that error is raised.

#### Scheduler waits and the default wait provider

Wait records live in `*ops*` (private to the `async` package, per
interpreter). Kinds are `:handle` (a waitable handle, settled with the handle
when ready or closed), `:input` and `:resize` (terminal waits without a
handle, settled with `#t`). A wait record's deadline is absolute clock time
from `*clock*`; expiry settles the wait with `'timeout` after that turn's
events have been processed, so readiness wins over an expired deadline.

The default wait provider depends on what is pending:

- With terminal waits pending, `run` calls `(tty:wait budget handles)` — one
  composite call watching stdin, resize events and handles, with input and
  resize keeping their usual priority. This requires the `tty` module; the
  scheduler signals `program-error` `"async:run: terminal waits need the tty
  module"` if it ever finds a terminal wait without the grant (the `async-io`
  wrappers check the grant when called).
- Otherwise it calls `(%wait-handles handles budget "async:run")`, which
  delegates to the interpreter's handle wait provider installed by the `net`
  or `http` grant. With no provider it signals `program-error`
  `"async:run: no handle wait provider; grant net or http"`. Loading or using
  `async` requires no grant; a missing grant is reported by the call that
  needs it.

Closed handles are filtered out before the provider is called and their
waits settle as ready. Direct `net:wait`/`tty:wait` callers still get
`network-error :closed` for a closed handle. `tty:wait` is consulted only
when a terminal wait is pending because it also consumes stdin and resize
events.

#### `spawn`

```
(spawn THUNK) -> fiber
```

Create a fiber around `THUNK` (a function or builtin, called with no
arguments; macros are rejected with `type-error`), enqueue its start job in
the promise job queue, and return the fiber. `spawn` does not drain: a
`:new` fiber starts on the next `drain`, `run`, or scheduler turn.

#### `join`

```
(join FIBER) -> value
```

Wait for `FIBER` and return its result value; if the fiber was rejected,
re-signal its exact error object at the join point. Repeatable: joins share
the fiber's result promise. A fiber in `:aborted` state re-signals its
stored interrupt/exit error. Signals `type-error` for a non-fiber.

#### `cancel`

```
(cancel FIBER) -> fiber
```

Request cancellation of `FIBER` and return it. A `:new` fiber becomes
`:rejected` with a `cancel-error` without running its thunk. A `:suspended`
fiber is resumed synchronously with a `cancel-error` at its await point, so
`condition-case` and `unwind-protect` run; cancellation is sticky, so a
later `await` in the same fiber raises the same condition without
suspending. Cancelling the currently running fiber arms its next await. A
terminal or `:aborted` fiber is a no-op. Signals `type-error` for a
non-fiber.

#### `fiber?`

```
(fiber? X) -> boolean
```

`#t` for a fiber object, `#f` otherwise; never raises. Compare fibers with
`eq?`.

#### `fiber-state`

```
(fiber-state FIBER) -> keyword
```

Return one of `:new`, `:running`, `:suspended`, `:fulfilled`, `:rejected`
or `:aborted`. Signals `type-error` for a non-fiber.

#### `run`

```
(run THUNK [OPTS]) -> value
```

Run `THUNK` as the root fiber and return its value, re-signalling its error
if it fails. `OPTS` is an alist:

- `:wait-fn` — `(fn ms-or-nil)` blocking primitive with the same contract as
  `select` (default `os:sleep` in ≤100 ms slices). It is used when no waits
  are pending (the timer-only path is unchanged, including the timer budgets
  it receives and the deadlock message). If explicitly supplied while waits
  are pending and no `:poll-fn` is, `run` calls it with the computed budget
  and then polls the default provider with a zero timeout.
- `:poll-fn` — `(fn handles ms-or-nil)` returning a ready-handle list,
  `'input`, `'resize`, `'timeout` or `nil`. When supplied it replaces the
  default provider whenever waits are pending. `handles` is the unique list
  of open handles in registration order; `ms` is the turn's budget: an
  integer (0 when some deadline is already due) or `nil` for no deadline.
  Validation is `type-error` `"async:run: :poll-fn must be a function"`.

The loop drains the job queue, checks the root, ticks timers, settles closed
handles (draining and re-checking the root if any settled), then blocks once
per turn through the wait provider with a budget equal to the earliest timer
or wait deadline (or without a deadline when neither has one). Events are
processed before expired waits, so a ready or closed handle wins over its
expired deadline; settlement only enqueues waiter jobs and the next turn's
drain resumes the fibers. Nested `run` inside a fiber or callback is
rejected. When the root settles, `run` returns its value (or re-signals its
error); background fibers and their waits stay registered for a later `run`.
A deadlocked root with no queued jobs, timers or waits signals `program-error`
`"async:run: deadlock: no queued jobs or pending timers"`.

Interrupts and `exit` propagate out of `run`; `lisp_check_interrupt` inside
the wait provider raises `interrupt-error` and leaves fibers suspended, jobs
queued and waits registered, so the interpreter is reusable and a later `run`
resumes the work. `exit` unwinds through fiber prompts (`:aborted`) and user/
wrapper `unwind-protect` cleanups (which close handles), drops the aborted
fiber's waits, and reaches the host boundary with the exit code.

`run` does not step handles: a resumed fiber's wrapper performs its operation
with `:timeout 0` or an explicit step call. Raw `net:write` and `http:request`
remain blocking C builtins inside fibers; use `net:write-step` or
`http:request :async #t` + `http:step` for raw cooperative loops, or the
`async-io` wrappers (`net-write`, `http-request`, ...) for scheduler-friendly
HTTP and network I/O.

#### `with-timeout`

```
(with-timeout MS BODY...) -> value          ; macro
```

Run `BODY` in a child fiber. If it does not finish within `MS` milliseconds
(`nil` or a non-negative integer), cancel it (running its `unwind-protect`
cleanups) and signal `timeout-error`. A body error or value completes
normally and is returned/re-raised. A numeric timeout requires a running
fiber (for example inside `run`); `nil` runs the body directly with no
timeout. Signals `type-error` for an invalid `MS`.

Around I/O, cancellation resumes the body's `await` with `cancel-error`, so
its `unwind-protect` runs (closing streams/handles as the code does), the
fiber's pending waits are dropped, and the `timeout-error` propagates to the
caller.

#### Error and edge semantics

| Situation                                        | Result                                                                        |
| ------------------------------------------------ | ----------------------------------------------------------------------------- |
| wrong argument type / non-promise / non-callable | `type-error` raised at the call                                               |
| `reject` with an error object                    | stored verbatim (identity preserved)                                          |
| `reject` with a non-error                        | wrapped in a `simple-error` object                                            |
| `resolve`/`reject` after settlement              | no-op, returns the promise                                                    |
| `then` handler raises an ordinary error          | derived promise rejected with that exact object                               |
| callback signals `interrupt-error`               | re-signaled; derived promise left pending; drain flag reset                   |
| `then` handler returns the derived promise       | rejected with `program-error`                                                 |
| `then` handler returns another promise           | adopted                                                                       |
| `then` handler absent                            | that outcome mirrors verbatim (no adoption)                                   |
| `all '()`                                        | fulfilled with `nil`                                                          |
| `any '()`                                        | rejected with a `simple-error` object                                         |
| `delay 0`                                        | already fulfilled with `nil`                                                  |
| `delay` deadline passed before `tick`/`select`   | still `:pending`; `settled?` does not tick                                    |
| no waiters on a rejected promise                 | silent (no unhandled-rejection reporting)                                     |
| `await` non-promise, non-handle value            | `type-error` "expected a promise or waitable handle"                          |
| `await` bad timeout                              | `type-error` "timeout must be nil or a non-negative integer"                  |
| `await` settled promise (any timeout)            | value / exact error re-signaled at the await point                            |
| `await` pending outside a fiber                  | `program-error` "no running fiber"                                            |
| `await` pending inside a C island                | `program-error` naming the C boundary                                         |
| `await` pending promise, timeout 0               | `'timeout` without suspending, anywhere                                       |
| `await` pending promise, timeout > 0             | suspends; promise wins → value/error, expiry → `'timeout`                     |
| `await` ready or closed handle                   | the handle, immediately, anywhere                                             |
| `await` non-waitable handle                      | `type-error` from the shared wait validation                                  |
| `await` pending handle, timeout 0                | `'timeout` without suspending, anywhere                                       |
| `await` pending handle, timeout nil/positive     | suspends; ready/closed → handle; expiry → `'timeout`; cancel → `cancel-error` |
| `await` rejected promise                         | exact error object re-signaled at the await point                             |
| fiber uncaught ordinary error                    | `:rejected`; `join` re-signals the exact error                                |
| fiber uncaught `interrupt-error` or `exit`       | `:aborted`; condition propagates outward; result pending                      |
| stale resume after cancel/done/re-await          | ignored (wait token mismatch)                                                 |
| `cancel` on a `:suspended` fiber                 | synchronous resume with `cancel-error`; cleanups run                          |
| `cancel` on a `:new` fiber                       | `:rejected` with `cancel-error`; thunk never runs                             |
| `run` root pending, no jobs/timers/waits         | `program-error` deadlock                                                      |
| `run` inside a fiber or callback                 | `program-error`                                                               |
| `run` waits pending, no `:poll-fn`/`:wait-fn`    | `%wait-handles` or `tty:wait` if a terminal wait is pending                   |
| `run` waits + legacy `:wait-fn` only             | `(wait-fn budget)` then a zero-timeout default poll                           |
| `run` with handles but no wait provider          | `program-error` "no handle wait provider; grant net or http"                  |
| `run` terminal wait without the tty grant        | `program-error` "terminal waits need the tty module"                          |
| closed handle while a wait is pending            | settles as ready with the handle; next operation signals `:closed`            |
| `run` interrupted during a wait                  | `interrupt-error` out of `run`; waits stay registered                         |
| `select` with promises/timers                    | unchanged; does not drive waits                                               |
| `with-timeout` expiry                            | cancels body fiber, then signals `timeout-error`                              |

#### Event-loop interop

Resolve promises from loop events; `then` callbacks run inline before
`resolve` returns. Drive delays with `:tick-ms` plus `tick`, or poll with
`(select ps 0)`:

```lisp
(require 'async) (use-package 'async)
(require 'terminal) (use-package 'terminal)

(define inbox (make-promise))
(define got nil)
(then inbox (lambda (ev) (set! got ev)))

(event-loop
  (lambda (ev)
    (cond
      ((key-event? ev) (resolve inbox ev) 'stop)
      ((equal? (cdr (assoc 'type ev)) 'tick) (tick) nil)
      (#t nil)))
  (list (cons :tick-ms 50) (cons :probe nil) (cons :tty-p nil)))
```

---

## Bytevectors

Fixed-length mutable arrays of bytes (integers 0–255). Byte vectors hold
binary data safely, including NUL bytes and 0xFF, unlike NUL-terminated
strings.

Literals use the R7RS `#u8(...)` syntax and print in the same form:

```lisp
#u8(72 105 0 255)   ; => #u8(72 105 0 255)
#u8()               ; => #u8()
```

`equal?` compares bytevector contents; hash-table keys use identity, as for
vectors.

### `make-bytevector`

Create a new bytevector of a given length.

#### Parameters

- `length` - Number of bytes (non-negative integer)
- `fill` - Optional byte value 0–255 to initialize every element (default 0)

#### Returns

A new mutable bytevector of `length` bytes.

#### Examples

```lisp
(make-bytevector 4)        ; => #u8(0 0 0 0)
(make-bytevector 3 255)    ; => #u8(255 255 255)
(make-bytevector 0)        ; => #u8()
```

#### Errors

Signals an error if `length` is negative or not an integer, or if `fill` is
not an integer between 0 and 255.

### `bytevector`

Create a bytevector from individual byte arguments.

#### Parameters

- `bytes...` - Zero or more integers between 0 and 255

#### Returns

A new bytevector containing the supplied bytes.

#### Examples

```lisp
(bytevector 72 105)             ; => #u8(72 105)
(bytevector)                    ; => #u8()
(bytevector 0 255 10)           ; => #u8(0 255 10)
```

#### Errors

Signals an error if any argument is not an integer between 0 and 255.

### `bytevector?`

Test whether a value is a bytevector.

#### Parameters

- `value` - Any value

#### Returns

`#t` if the value is a bytevector, `#f` otherwise.

#### Examples

```lisp
(bytevector? #u8(1 2 3))        ; => #t
(bytevector? #(1 2 3))          ; => #f
(bytevector? "abc")             ; => #f
```

### `bytevector-length`

Return the number of bytes in a bytevector.

#### Parameters

- `bytevector` - A bytevector

#### Returns

The length in bytes as an integer. The generic `length` function returns the
same value.

#### Examples

```lisp
(bytevector-length #u8(72 105 0 255))  ; => 4
(length #u8(72 105 0 255))             ; => 4
```

### `bytevector-u8-ref`

Return the byte at an index in a bytevector.

#### Parameters

- `bytevector` - A bytevector
- `index` - Zero-based byte index (integer)

#### Returns

The byte value (integer 0–255) at `index`.

#### Examples

```lisp
(define bv #u8(10 20 255))
(bytevector-u8-ref bv 0)   ; => 10
(bytevector-u8-ref bv 2)   ; => 255
```

#### Errors

Signals an error if the argument is not a bytevector or the index is out of
bounds.

### `bytevector-u8-set!`

Set the byte at an index in a bytevector (mutating operation).

#### Parameters

- `bytevector` - A bytevector
- `index` - Zero-based byte index (integer)
- `byte` - New value (integer 0–255)

#### Returns

The byte that was written.

#### Examples

```lisp
(define bv (make-bytevector 3 0))
(bytevector-u8-set! bv 1 255)   ; => 255
bv                              ; => #u8(0 255 0)
```

#### Errors

Signals an error if the index is out of bounds or the byte is not an integer
between 0 and 255.

### `bytevector-copy`

Copy a range of bytes from a bytevector into a new bytevector.

#### Parameters

- `bytevector` - A bytevector
- `start` - Optional start byte index (default 0)
- `end` - Optional exclusive end byte index (default length)

#### Returns

A new bytevector containing the selected bytes.

#### Examples

```lisp
(bytevector-copy #u8(1 2 3 4))       ; => #u8(1 2 3 4)
(bytevector-copy #u8(1 2 3 4) 1 3)   ; => #u8(2 3)
(bytevector-copy #u8(1 2 3 4) 2)     ; => #u8(3 4)
```

#### Errors

Signals an error if the index range is invalid or out of bounds.

### `bytevector-copy!`

Copy bytes between bytevectors, overwriting a range in the destination
(mutating operation).

#### Parameters

- `to` - Destination bytevector
- `at` - Destination start index (integer)
- `from` - Source bytevector
- `start` - Optional source start byte index (default 0)
- `end` - Optional source exclusive end byte index (default length)

#### Returns

`nil`.

#### Examples

```lisp
(define dst (make-bytevector 5 0))
(bytevector-copy! dst 1 #u8(1 2 3))
dst   ; => #u8(0 1 2 3 0)
```

#### Notes

The copy is safe when source and destination overlap (it behaves like
`memmove`).

#### Errors

Signals an error if the source or destination range is invalid or out of
bounds.

### `bytevector-append`

Concatenate bytevectors into a new bytevector.

#### Parameters

- `bytevectors...` - Zero or more bytevectors

#### Returns

A new bytevector with the contents of all arguments in order.

#### Examples

```lisp
(bytevector-append #u8(1 2) #u8(3 4))   ; => #u8(1 2 3 4)
(bytevector-append)                    ; => #u8()
```

#### Errors

Signals an error if any argument is not a bytevector.

### `string->utf8`

Convert a string (or substring) to its UTF-8 bytevector.

#### Parameters

- `string` - A string
- `start` - Optional start character index (default 0)
- `end` - Optional exclusive end character index (default length)

#### Returns

A bytevector containing the UTF-8 encoding of the selected substring.
Indices are character indices (as used by `substring`), not byte indices.

#### Examples

```lisp
(string->utf8 "Hi")          ; => #u8(72 105)
(string->utf8 "é")           ; => #u8(195 169)
(string->utf8 "Héllo" 1 2)   ; => #u8(195 169)
```

#### Errors

Signals an error if the argument is not a string or the range is invalid.

### `utf8->string`

Decode a UTF-8 bytevector (or slice) into a string.

#### Parameters

- `bytevector` - A bytevector
- `start` - Optional start byte index (default 0)
- `end` - Optional exclusive end byte index (default length)

#### Returns

A string decoded from the selected UTF-8 bytes. Indices are byte indices.

#### Examples

```lisp
(utf8->string #u8(72 105))       ; => "Hi"
(utf8->string #u8(195 169))      ; => "é"
```

#### Errors

Signals an error if the bytes are not valid UTF-8 or contain a NUL byte
(strings are NUL-terminated, so a NUL cannot be represented).

### `utf8->string-lossy`

Decode a UTF-8 bytevector into a string, replacing invalid bytes and NUL bytes
with U+FFFD.

#### Parameters

- `bytevector` - A bytevector

#### Returns

A string; each invalid UTF-8 sequence or NUL byte becomes the Unicode
replacement character U+FFFD.

#### Examples

```lisp
(utf8->string-lossy #u8(65 255 66))   ; => "A\uFFFD B" (three characters)
(utf8->string-lossy #u8(0))           ; => "\uFFFD"
```

#### Notes

This is the safe way to bring arbitrary byte data into string-based APIs
without losing the rest of the content.

---

## Characters

Character type predicates, comparisons, and conversions.

### `char?`

Check if a value is a character.

#### Parameters

- `value` - Any value to test

#### Returns

`#t` if the value is a character, `#f` otherwise.

#### Examples

```lisp
(char? #\a)          ; => #t
(char? #\space)      ; => #t
(char? "a")          ; => #f (string, not character)
(char? 65)           ; => #f (integer, not character)
```

### `char-code`

Return the Unicode code point of a character.

#### Parameters

- `char` - A character

#### Returns

Integer Unicode code point.

#### Examples

```lisp
(char-code #\a)      ; => 97
(char-code #\A)      ; => 65
(char-code #\space)  ; => 32
```

#### See Also

- `code-char` - Convert code point to character

### `code-char`

Convert a Unicode code point to a character.

#### Parameters

- `integer` - Unicode scalar value (integer): 0 to 0x10FFFF, excluding the
  surrogate range 0xD800-0xDFFF

#### Returns

The character with the given code point.

#### Errors

Returns an error if the argument is not an integer, is negative, is above
0x10FFFF, or is a surrogate code point. Surrogates are not Unicode scalar
values, so accepting one would mint a string that is not valid UTF-8.

#### Examples

```lisp
(code-char 97)       ; => #\a
(code-char 65)       ; => #\A
(code-char 32)       ; => #\space
(code-char 229)      ; => #\å
```

#### See Also

- `char-code` - Convert character to code point

### `char->string`

Convert a character to a one-character string.

#### Parameters

- `char` - A character

#### Returns

A string containing the single character.

#### Examples

```lisp
(char->string #\a)   ; => "a"
(char->string #\space) ; => " "
```

#### See Also

- `string->char` - Convert string to character

### `string->char`

Convert a one-character string to a character.

#### Parameters

- `string` - A string of length 1

#### Returns

The character from the string.

#### Examples

```lisp
(string->char "a")   ; => #\a
(string->char " ")   ; => #\space
```

#### See Also

- `char->string` - Convert character to string

### `char=?`

Test if two characters are equal.

#### Parameters

- `char1` - First character
- `char2` - Second character

#### Returns

`#t` if characters are equal, `#f` otherwise.

#### Examples

```lisp
(char=? #\a #\a)    ; => #t
(char=? #\a #\A)    ; => #f (case-sensitive)
(char=? #\space #\space) ; => #t
```

### `char<?`

Test if first character is less than second (by code point).

#### Parameters

- `char1` - First character
- `char2` - Second character

#### Returns

`#t` if `char1` has a lower code point than `char2`, `#f` otherwise.

#### Examples

```lisp
(char<? #\a #\b)    ; => #t
(char<? #\b #\a)    ; => #f
(char<? #\A #\a)    ; => #t (uppercase before lowercase in Unicode)
```

### `char>?`

Test if first character is greater than second (by code point).

#### Parameters

- `char1` - First character
- `char2` - Second character

#### Returns

`#t` if `char1` has a higher code point than `char2`, `#f` otherwise.

#### Examples

```lisp
(char>? #\b #\a)    ; => #t
(char>? #\a #\b)    ; => #f
(char>? #\a #\A)    ; => #t
```

### `char<=?`

Test if first character is less than or equal to second (by code point).

#### Parameters

- `char1` - First character
- `char2` - Second character

#### Returns

`#t` if `char1` code point is less than or equal to `char2`, `#f` otherwise.

#### Examples

```lisp
(char<=? #\a #\b)   ; => #t
(char<=? #\a #\a)   ; => #t
(char<=? #\b #\a)   ; => #f
```

### `char>=?`

Test if first character is greater than or equal to second (by code point).

#### Parameters

- `char1` - First character
- `char2` - Second character

#### Returns

`#t` if `char1` code point is greater than or equal to `char2`, `#f` otherwise.

#### Examples

```lisp
(char>=? #\b #\a)   ; => #t
(char>=? #\a #\a)   ; => #t
(char>=? #\a #\b)   ; => #f
```

### `char-upcase`

Convert a character to uppercase.

#### Parameters

- `char` - A character

#### Returns

The uppercase version of the character, or the character unchanged if not a letter.

#### Examples

```lisp
(char-upcase #\a)    ; => #\A
(char-upcase #\A)    ; => #\A
(char-upcase #\1)    ; => #\1 (unchanged)
```

#### See Also

- `char-downcase` - Convert to lowercase

### `char-downcase`

Convert a character to lowercase.

#### Parameters

- `char` - A character

#### Returns

The lowercase version of the character, or the character unchanged if not a letter.

#### Examples

```lisp
(char-downcase #\A)  ; => #\a
(char-downcase #\a)  ; => #\a
(char-downcase #\1)  ; => #\1 (unchanged)
```

#### See Also

- `char-upcase` - Convert to uppercase

### `char-alphabetic?`

Test if a character is alphabetic.

#### Parameters

- `char` - A character

#### Returns

`#t` if the character is a letter, `#f` otherwise.

#### Examples

```lisp
(char-alphabetic? #\a)    ; => #t
(char-alphabetic? #\Z)    ; => #t
(char-alphabetic? #\1)    ; => #f
(char-alphabetic? #\space) ; => #f
```

### `char-numeric?`

Test if a character is numeric (digit).

#### Parameters

- `char` - A character

#### Returns

`#t` if the character is a digit (0-9), `#f` otherwise.

#### Examples

```lisp
(char-numeric? #\5)       ; => #t
(char-numeric? #\0)       ; => #t
(char-numeric? #\a)       ; => #f
(char-numeric? #\space)   ; => #f
```

### `char-whitespace?`

Test if a character is whitespace.

#### Parameters

- `char` - A character

#### Returns

`#t` if the character is whitespace (space, tab, newline, etc.), `#f` otherwise.

#### Examples

```lisp
(char-whitespace? #\space)    ; => #t
(char-whitespace? #\newline)  ; => #t
(char-whitespace? #\tab)      ; => #t
(char-whitespace? #\a)        ; => #f
```

---

## Comparison

Comparison and equality predicates.

All five numeric comparisons are variadic and check every adjacent pair:
`(< 1 2 3)` means `1 < 2` and `2 < 3`. Integer operands are compared exactly
as 64-bit integers, and mixed integer/float comparisons are exact as well (the
integer is not rounded to a float first). NaN never satisfies any comparison.

The arithmetic predicates accept two or more numbers.

### `>`

Test if numbers are in strictly decreasing order.

#### Parameters

- `n1 n2 ...` - Two or more numbers to compare

#### Returns

`#t` if each number is strictly greater than the next, `#f` otherwise.

#### Examples

```lisp
(> 5 3)              ; => #t
(> 10 5 2)           ; => #t
(> 5 5)              ; => #f (not strictly greater)
(> 3 5)              ; => #f
```

### `<`

Test if numbers are in strictly increasing order.

#### Parameters

- `n1 n2 ...` - Two or more numbers to compare

#### Returns

`#t` if each number is strictly less than the next, `#f` otherwise.

#### Examples

```lisp
(< 3 5)              ; => #t
(< 1 2 3 4)          ; => #t
(< 5 5)              ; => #f (not strictly less)
(< 5 3)              ; => #f
```

### `=`

Test if numbers are all equal.

#### Parameters

- `n1 n2 ...` - Two or more numbers to compare

#### Returns

`#t` if all numbers are equal, `#f` otherwise. Works with integers and floats.

#### Examples

```lisp
(= 5 5)              ; => #t
(= 5 5 5)            ; => #t
(= 5.0 5)            ; => #t (cross-type comparison)
(= 5 3)              ; => #f
(= 5 5 3)            ; => #f (every pair must be equal)
```

### `>=`

Test if numbers are in non-increasing order (greater than or equal).

#### Parameters

- `n1 n2 ...` - Two or more numbers to compare

#### Returns

`#t` if each number is greater than or equal to the next, `#f` otherwise.

#### Examples

```lisp
(>= 5 3)             ; => #t
(>= 5 5)             ; => #t (equal is OK)
(>= 10 5 5 2)        ; => #t
(>= 3 5)             ; => #f
```

### `<=`

Test if numbers are in non-decreasing order (less than or equal).

#### Parameters

- `n1 n2 ...` - Two or more numbers to compare

#### Returns

`#t` if each number is less than or equal to the next, `#f` otherwise.

#### Examples

```lisp
(<= 3 5)             ; => #t
(<= 5 5)             ; => #t (equal is OK)
(<= 1 2 2 3)         ; => #t
(<= 5 3)             ; => #f
```

### `not`

Logical negation.

#### Parameters

- `value` - Value to negate

#### Returns

`#t` if value is falsy (nil), `#f` if value is truthy.

#### Examples

```lisp
(not nil)            ; => #t
(not #f)             ; => #t
(not #t)             ; => #f
(not 0)              ; => #f (0 is truthy!)
(not "")             ; => #f (empty string is truthy!)
```

#### Notes

Only `nil` (and `#f`) are falsy in ditty

### `eq?`

Test pointer equality (same object in memory).

#### Parameters

- `obj1` - First object
- `obj2` - Second object

#### Returns

`#t` if both objects are the same object in memory, `#f` otherwise.

#### Examples

```lisp
(eq? 'foo 'foo)          ; => #t (symbols are interned)
(eq? '(1 2) '(1 2))      ; => #f (different list objects)
(define x '(1 2))
(define y x)
(eq? x y)                ; => #t (same object)
```

#### Notes

- Fast pointer comparison (raw `==` on tagged pointers)
- Reliable for symbols (always interned — same name = same pointer)
- Reliable for small integers (fixnums are tagged immediates — same value = same bit pattern)
- NOT reliable for floats (heap-allocated — each construction is a distinct object)
- NOT reliable for strings (heap-allocated — each literal is a distinct object)
- Use `equal?` for structural equality

### `equal?`

Test deep structural equality.

#### Parameters

- `obj1` - First object
- `obj2` - Second object

#### Returns

`#t` if objects have the same structure and values, `#f` otherwise.

#### Examples

```lisp
(equal? '(1 2 3) '(1 2 3))      ; => #t (same values)
(equal? "abc" "abc")            ; => #t (same string)
(equal? '(1 (2 3)) '(1 (2 3)))  ; => #t (nested lists)
(equal? #u8(1 2) #u8(1 2))      ; => #t (bytevectors compare by content)
(equal? 1 1.0)                  ; => #f (different types)
```

#### Notes

- Recursive comparison of lists, vectors, hash tables
- Default choice for "are these values the same?" checks

### `string=?`

Test string equality.

#### Parameters

- `str1` - First string
- `str2` - Second string

#### Returns

`#t` if strings have identical character sequences, `#f` otherwise.

#### Examples

```lisp
(string=? "foo" "foo")     ; => #t
(string=? "foo" "bar")     ; => #f
(string=? "" "")           ; => #t
```

### Practical Usage Guide

- **`eq?`** - For symbols, checking if two variables point to same object
- **`=`** - For numeric comparisons (supports integers and floats)
- **`string=?`** - For string equality
- **`equal?`** - Default choice for "are these values the same?" checks (lists, vectors, hash tables, any data structures)

---

## DNS

Name resolution (the `dns` module). Granted by the host with
`lisp_register_dns(L, policy)`; the `ditty` CLI grants it by default.
With the host policy `LISP_NET_PUBLIC_ONLY`, `dns:resolve` lists only
public addresses; scripts cannot relax that floor.

Answers are cached per interpreter: a fixed table of 8 entries with up to
16 addresses each, keyed by host (case-insensitive) and port, expiring after
60 seconds. A failed resolve is not cached. The resolver order is preserved;
connect policy (`PUBLIC_ONLY`, family filters) is applied to every answer.

### `dns:resolve`

Resolve a host name to numeric address strings.

#### Parameters

- `host` - Host name or numeric address (string). Non-ASCII names are
  converted to their ASCII A-label (punycode) form first.
- `:family` (optional) - `:v4`, `:v6`, or `:any` (the default).
- `:fresh` (optional) - When truthy, skip the cached answer and ask the
  resolver again.

#### Returns

A list of numeric address strings (`"93.184.215.14"`,
`"2606:2800:..."`) in resolver order. Returns `nil` when the name resolved
but had no addresses of the requested family.

#### Errors

Signals `network-error` with `error-data` set to `:dns` when the name cannot
be encoded or resolved.

#### Examples

```lisp
(dns:resolve "example.com")
; => ("93.184.215.14" "2606:2800:...")

(dns:resolve "bücher.example" :family :v4)
(dns:resolve "example.com" :fresh #t)
```

### `dns:flush`

Drop every cached DNS answer for this interpreter.

#### Returns

`nil`.

#### Examples

```lisp
(dns:flush)
```

### `dns:public?`

Test whether a numeric address is globally routable unicast.

#### Parameters

- `address` - Numeric IPv4 or IPv6 address string (bracketed IPv6 accepted).

#### Returns

`#t` when the address is public (not loopback, private, link-local, CGNAT,
documentation, benchmarking, multicast or reserved), `#f` otherwise. Invalid
address text is not public.

#### Examples

```lisp
(dns:public? "10.0.0.1")      ; => nil
(dns:public? "127.0.0.1")    ; => nil
(dns:public? "8.8.8.8")      ; => #t
(dns:public? "::1")          ; => nil
(dns:public? "2606:4700::1111") ; => #t
```

---

## Errors

Error creation, signaling, and introspection.

Signaling and data are separate channels. `error`, `signal` and every runtime
failure _raise_: control transfers to the innermost matching `condition-case`
and nothing between the signal and the handler resumes. An error object,
once caught, is ordinary data: binding it, returning it from a handler,
putting it in a list, or passing it to `car`/`apply`/`eval` never re-signals.
Use `(signal ERR)` to re-raise one.

### `error?`

Test if value is an error object.

#### Parameters

- `value` - Value to test

#### Returns

`#t` if value is an error object, `#f` otherwise.

#### Examples

```lisp
(define err nil)
(condition-case e
    (signal 'test-error "boom")
  (error (set! err e)))

(error? err)            ; => #t
(error? 42)             ; => #f
(error? "string")       ; => #f
```

#### See Also

- `error-type` - Get error type symbol
- `error-message` - Get error message
- `signal` - Raise typed error

### `error-type`

Get error type symbol from error object.

#### Parameters

- `error` - Error object

#### Returns

Symbol representing the error type (e.g., `'simple-error`, `'division-by-zero`, `'file-error`).

#### Examples

```lisp
(define err nil)
(condition-case e
    (signal 'my-error "test")
  (error (set! err e)))

(error-type err)        ; => my-error

; Different error types
(condition-case e
    (/ 10 0)
  (error (error-type e)))  ; => division-by-zero
```

#### Errors

Returns error if argument is not an error object.

#### See Also

- `error?` - Test if value is error
- `error-message` - Get error message
- `signal` - Raise typed error

### `error-message`

Get error message string from error object.

#### Parameters

- `error` - Error object

#### Returns

String containing the human-readable error message.

#### Examples

```lisp
(define err nil)
(condition-case e
    (signal 'custom-error "Something went wrong")
  (error (set! err e)))

(error-message err)     ; => "Something went wrong"

; With division-by-zero error
(condition-case e
    (/ 10 0)
  (error (error-message e)))  ; => "Division by zero"
```

#### Errors

Returns error if argument is not an error object.

#### See Also

- `error-type` - Get error type
- `error-data` - Get error data
- `error-stack` - Get call stack

### `error-stack`

Get call stack trace from error object.

#### Parameters

- `error` - Error object

#### Returns

List of function names in the call stack, or `nil` if no stack trace.

#### Examples

```lisp
(define outer (lambda (x) (middle x)))
(define middle (lambda (x) (inner x)))
(define inner (lambda (x) (/ x 0)))

(define err nil)
(condition-case e
    (outer 10)
  (error (set! err e)))

(error-stack err)       ; => ("/" "inner" "middle" "outer")
```

#### Notes

Stack traces show the sequence of function calls from innermost (where error occurred) to outermost.

#### Errors

Returns error if argument is not an error object.

#### See Also

- `error-message` - Get error message
- `error-type` - Get error type

### `error-data`

Get error data payload from error object.

#### Parameters

- `error` - Error object

#### Returns

The data associated with the error, or `nil` if no data.

#### Examples

```lisp
; Error with simple data
(define err nil)
(condition-case e
    (signal 'test-error "message")
  (error (set! err e)))

(error-data err)        ; => "message"

; Error with complex data
(condition-case e
    (signal 'file-error '("cannot open" "file.txt" 404))
  (error (error-data e)))  ; => ("cannot open" "file.txt" 404)
```

#### Notes

Error data can be any Lisp value: string, number, list, etc.

#### Errors

Returns error if argument is not an error object.

#### See Also

- `error-message` - Get error message
- `error-type` - Get error type
- `signal` - Raise error with data

### `signal`

Raise an error (Emacs Lisp-style exception): control transfers to the
innermost matching `condition-case`.

#### Parameters

- `error-type` - Symbol identifying the error type, **or** an error object
- `data` - Optional data payload (any Lisp value)

#### Returns

Does not return (raises an error that must be caught with `condition-case`
or reported by the top level).

#### Forms

- `(signal TYPE DATA)` — signal a new error of type `TYPE`.
- `(signal ERROR)` — re-raise that exact error object: same type, message,
  data and the stack captured where it was first raised. This is how a
  handler re-signals an error it has inspected.

#### Examples

```lisp
; Simple error
(signal 'my-error "Something went wrong")
; => ERROR: [my-error] Something went wrong

; Error with structured data
(signal 'file-error '("cannot open" "file.txt" 404))
; => ERROR: [file-error] file-error: ("cannot open" "file.txt" 404)

; Catching errors
(condition-case e
    (signal 'division-by-zero "Cannot divide by zero")
  (division-by-zero "Caught division error")
  (error "Caught other error"))
; => "Caught division error"

; Re-signaling a caught error object keeps its identity
(condition-case outer
    (condition-case inner (error "boom") (error (signal inner)))
  (error (error-message outer)))   ; => "boom"
```

#### Runtime Error Types

The runtime signals a small, Common Lisp-leaning set of condition types.
Each type has a parent chain ending at `error`; `condition-case` matches a
handler against the whole chain, so a handler for a parent type catches its
children. Clauses are tried in order and the first match wins.

| Type               | Parent             | Signaled when                                                        |
| ------------------ | ------------------ | -------------------------------------------------------------------- |
| `simple-error`     | `error`            | Generic error (the type `error` signals); fallback                   |
| `type-error`       | `error`            | Wrong-type operand, or an index out of bounds                        |
| `program-error`    | `error`            | Arity mismatch or a malformed special form                           |
| `unbound-variable` | `error`            | Undefined symbol (data: the symbol)                                  |
| `arithmetic-error` | `error`            | Non-finite result or a math domain violation                         |
| `division-by-zero` | `arithmetic-error` | Integer division by zero                                             |
| `file-error`       | `error`            | File I/O failure (data: the pathname)                                |
| `stream-error`     | `error`            | Operation on a closed stream                                         |
| `reader-error`     | `error`            | Reader/parse syntax failure                                          |
| `unclosed-input`   | `reader-error`     | End-of-input inside an unclosed list/vector/string                   |
| `package-error`    | `error`            | Unknown package, use-package conflict or sealed package              |
| `network-error`    | `error`            | DNS, socket, TLS, HTTP or other network failure (data: kind keyword) |
| `interrupt-error`  | `error`            | Evaluation was interrupted (Ctrl-C in the REPL, `lisp_interrupt()`)  |
| `cancel-error`     | `error`            | A fiber was cancelled (`async:cancel` resumes an await with this)    |
| `timeout-error`    | `error`            | An `async:with-timeout` body did not finish in time                  |

`error` is the root of the hierarchy and the catch-all handler name. A
handler for `arithmetic-error` catches `division-by-zero`; a handler for
`reader-error` catches `unclosed-input`; `error` catches everything.

`interrupt-error` is the one type a catch-all should usually re-signal: it
means the user asked to abort (Ctrl-C), not that the program failed. Test
for it with `interrupt-error?`:

```lisp
(condition-case err
  (do-work)
  (error (if (interrupt-error? err)
           (signal err)     ; let the user's Ctrl-C through
         (recover-from err))))
```

An interrupt unwinds like any other signal: `unwind-protect` cleanups run,
and the next evaluation starts with the flag cleared. Unlike `exit` it is
catchable, because a REPL or a long-running loop may want to report it and
keep going; the predicate above is how a handler declines to swallow it.

`unclosed-input` is what the reader signals for incomplete input. The REPL
uses it to decide whether to keep reading another line; user code can catch
it (or its parent `reader-error`) the same way:

```lisp
(condition-case e
  (load "snippet-with-unclosed-paren.lisp")
  (unclosed-input "snippet was incomplete")
  (error (concat "other error: " (error-message e))))
```

You can signal a custom type with any symbol. An unregistered type is
treated as a direct child of `error`: it matches a handler of that exact
name, or the `error` catch-all, but no other registered type.

#### Notes

If `data` is a string, it's used as the error message. Otherwise, a message is constructed from the error type and data.

The stack trace (`error-stack`) is captured when the error is first raised,
not when it is constructed, so a re-signaled error keeps its original trace.

#### See Also

- `error` - Raise generic error (convenience function)
- `condition-case` - Catch and handle errors
- `error-type` - Get error type from error object

### `error`

Raise a generic error with given message (convenience function).

#### Parameters

- `message` - Error message string (or any value, will be converted to string)

#### Returns

Does not return (raises error that must be caught with `condition-case`).

#### Examples

```lisp
(error "Something went wrong")
; => ERROR: [simple-error] Something went wrong

; With non-string message
(error 404)
; => ERROR: [simple-error] 404

; Catching errors
(condition-case e
    (error "test error")
  (error (error-message e)))
; => "test error"
```

#### Notes

This is equivalent to `(signal 'simple-error message)`. For typed errors, use `signal` instead.

#### See Also

- `signal` - Raise typed error
- `condition-case` - Catch and handle errors
- `error-message` - Get error message from error object

---

## File I/O

Streams and ports you already hold. Obtaining a file stream is
`fs:open` (the `fs` module); these operations work on the stream value
and stay in core.

File reading, writing, and loading.

### `close`

Close a file stream.

#### Parameters

- `stream` - File stream object from `fs:open`

#### Returns

`nil`

#### Examples

```lisp
(define f (fs:open "test.txt" "r"))
(read-line f)
(close f)
```

#### Notes

Always close files when done. Closing an already-closed stream is safe (no-op).

#### See Also

- `fs:open` - Open file stream

### `read-line`

Read one line from file stream.

#### Parameters

- `stream` - File stream object from `fs:open`

#### Returns

String containing the line (without newline), or `nil` at end-of-file.

#### Examples

```lisp
(define f (fs:open "test.txt" "r"))
(define line (read-line f))  ; => "first line"
(read-line f)                ; => "second line"
(read-line f)                ; => nil (EOF)
(close f)
```

#### Notes

- Handles Unix (LF), Windows (CRLF), and old Mac (CR) line endings
- Returns `nil` at end-of-file
- Does not include the newline character in returned string

#### See Also

- `write-line` - Write line to file
- `read-sexp` - Read S-expressions from a stream or port

### `write-line`

Write string to file stream with a trailing newline.

#### Parameters

- `stream` - File stream object from `fs:open`
- `text` - String to write

#### Returns

The text that was written.

#### Examples

```lisp
(define f (fs:open "out.txt" "w"))
(write-line f "first line")
(write-line f "second line")
(close f)
```

#### Notes

- Automatically appends the stream's EOL after the text. This is
  `"\n"` by default for write-mode streams, `"\r\n"` for CRLF streams
  (auto-detected on read, or passed explicitly to `fs:open`).
- Any `\n` inside `text` is also translated to the stream's EOL.
- Flushes output immediately.

#### See Also

- `read-line` - Read line from file
- `write-string` - Write without appending a terminator

### `write-string`

Write a string to a file stream verbatim (no trailing terminator).
Any `\n` in the string is translated to the stream's stored EOL.

#### Parameters

- `stream` - File stream object from `fs:open`
- `text` - String to write

#### Returns

The text that was written.

#### Examples

```lisp
;; Round-trip a CRLF file without double newlines at EOF:
(let* ((in (fs:open "src.txt" "r"))           ; auto-detects CRLF
       (eol (stream-eol in)))
  (close in)
  (let ((out (fs:open "dest.txt" "w" eol)))   ; inherit the style
    (write-string out "line1\nline2\n")     ; "\n" becomes "\r\n"
    (close out)))                           ; file ends with exactly one \r\n
```

#### Notes

- Unlike `write-line`, does **not** append any terminator. Pair it with
  content that already ends in `\n` if you want a trailing EOL.
- Any `\n` bytes inside the text are translated to the stream's EOL,
  so an LF-internal string round-trips cleanly through a CRLF stream.
- Flushes output immediately.

#### See Also

- `write-line` - Write a line with a trailing terminator
- `stream-eol` - Query the stream's EOL style
- `fs:open` - Set the EOL style explicitly

### `stream-eol`

Return the EOL style stored on a file stream.

#### Parameters

- `stream` - File stream object from `fs:open`

#### Returns

`"\n"` for LF streams, `"\r\n"` for CRLF streams.

#### Examples

```lisp
(define f (fs:open "windows.txt" "r"))
(stream-eol f)  ; => "\r\n"  (auto-detected)
(close f)

(define g (fs:open "unix.txt" "r"))
(stream-eol g)  ; => "\n"
(close g)
```

#### Notes

- On read-mode streams the EOL is auto-detected at `fs:open` time by
  peeking the first 4 KB of the file for a `\r\n` pair.
- On write-mode streams the EOL is either `"\n"` (default) or the
  explicit string passed as the third argument to `fs:open`.
- The returned value is safe to pass as the third argument of `fs:open`
  when creating a matching write stream — this is the normal pattern
  for tools that want to round-trip a file's line-ending style.

#### See Also

- `fs:open` - Set the EOL explicitly via the third argument
- `write-line` / `write-string` - Both respect the stream's EOL

### `read-sexp`

Read S-expressions from a file stream or input string port, as data.

#### Parameters

- `stream-or-port` - File stream or input string port. Reading a string
  port consumes its remaining source.

#### Returns

Single S-expression if the source contains one, or list of all
S-expressions. Raises the reader's typed error if parsing fails.

#### Examples

```lisp
(read-sexp (open-input-string "(+ 1 2) (* 3 4)"))  ; => ((+ 1 2) (* 3 4))
(read-sexp (open-input-string "(define x 10)"))    ; => (define x 10)

(define f (fs:open "math.lisp" "r"))
(read-sexp f)
(close f)
```

#### Notes

- Obtaining a file stream is `fs:open` (the `fs` module); this function
  works on a stream you already hold, so it stays in core
- Returns single expr if the source has one, list if multiple

#### See Also

- `fs:load` - Load and evaluate file
- `read-json` - Read JSON from a stream or string port
- `read-from-string` - Read an S-expression from a string

### `read-from-string`

Read the first S-expression from a string, as data (unevaluated).

#### Parameters

- `text` - String containing Lisp source

#### Returns

The first S-expression in the string. Returns `nil` if the string is
empty or contains only whitespace and comments. Raises `reader-error`
(or its child `unclosed-input`) if parsing fails.

#### Examples

```lisp
(read-from-string "(+ 1 2)")        ; => (+ 1 2)
(eval (read-from-string "(+ 1 2)")) ; => 3
(read-from-string "42")             ; => 42
(read-from-string "hello")          ; => hello (a symbol)
(read-from-string "")               ; => nil
(read-from-string "; only a comment") ; => nil

(condition-case err (read-from-string "(unclosed")
  (unclosed-input 'incomplete))     ; => incomplete
```

#### Notes

- Only the first expression is read; any remaining text is ignored
- The result is not evaluated — pass it to `eval` to evaluate it
- Parse failures raise the reader's typed errors: `unclosed-input` for
  incomplete forms, `reader-error` for malformed ones

#### See Also

- `read-sexp` - Read S-expressions from a stream or port
- `eval` - Evaluate an expression

### `read-json`

Read one JSON value from a file stream or input string port.

#### Parameters

- `stream-or-port` - File stream or input string port. Reading a string
  port consumes its remaining source.

#### Returns

Lisp object representing JSON:

- JSON object → hash table with string keys (nested objects nest)
- JSON array → list (`[]` is `nil`)
- JSON string → string (escapes, including `\uXXXX` surrogate pairs, decoded)
- JSON number → integer or float
- JSON true → `#t`
- JSON false/null → `nil`

Empty or whitespace-only input returns `nil`.

#### Errors

Malformed input signals `reader-error` with the offending position; trailing
content after the value is an error. Nesting is capped at 256 levels. An
unpaired `\u` surrogate or an escaped NUL decodes as U+FFFD, since ditty
strings are NUL-terminated UTF-8.

#### Examples

```lisp
(define obj (read-json (open-input-string "{\"name\": \"Alice\", \"tags\": [\"a\", \"b\"]}")))
(hash-ref obj "name")           ; => "Alice"
(hash-ref obj "tags")           ; => ("a" "b")

;; An HTTP response body (see the http module)
(define r (http:request "https://example.com/api"))
(read-json (open-input-string (alist-get 'body r)))

;; From an open file stream
(define f (fs:open "data.json" "r"))
(define data (read-json f))
(close f)
```

#### See Also

- `read-sexp` - Read Lisp S-expressions from a stream or port

### `read-bytes`

Read up to N bytes from a file stream into a bytevector.

#### Parameters

- `stream` - File stream object from `fs:open`
- `n` - Maximum number of bytes to read (non-negative integer)

#### Returns

A bytevector containing the bytes read (length 1..N), an empty bytevector
when `n` is 0, or `nil` at end-of-file.

#### Examples

```lisp
(define f (fs:open "data.bin" "rb"))
(define chunk (read-bytes f 4))   ; => #u8(97 0 98 255)
(read-bytes f 4)                  ; => nil at EOF
(close f)
```

#### Notes

- Reads raw bytes with no newline or CRLF translation.
- On Windows, byte I/O switches the underlying stream to binary mode so NUL,
  0xFF and CR LF bytes round-trip unchanged.
- A short read at EOF returns a bytevector of the bytes that remained.

#### Errors

Returns an error if `stream` is not a file stream, is closed, `n` is negative,
or the read fails.

### `write-bytes`

Write a bytevector's bytes to a file stream verbatim.

#### Parameters

- `stream` - File stream object from `fs:open`
- `bytevector` - The bytes to write

#### Returns

The bytevector that was written.

#### Examples

```lisp
(define f (fs:open "data.bin" "wb"))
(write-bytes f #u8(97 0 98 255 13 10))
(close f)
```

#### Notes

- Writes raw bytes with no newline or CRLF translation.
- On Windows, byte I/O switches the underlying stream to binary mode.

#### Errors

Returns an error if `stream` is not a file stream, is closed, the argument is
not a bytevector, or the write fails.

---

## Path Names

Pure path-name manipulation and the platform identifier. These reach
nothing, so they stay in core; touching the filesystem itself is the
`fs` module.

Path expansion, environment variables, and filesystem operations.

### `file-name-directory`

Return the directory part of a path.

#### Parameters

- `path` - File path (string)

#### Returns

String with the directory component including the trailing separator, or `nil` if the path has no directory component.

#### Examples

```lisp
(file-name-directory "/home/user/file.txt")  ; => "/home/user/"
(file-name-directory "file.txt")             ; => nil
```

#### See Also

- `directory-file-name` - Emacs alias for `file-name-directory`
- `file-name-nondirectory` - Get the filename component

### `directory-file-name`

Emacs alias for `file-name-directory`. Return the directory part of a path.

#### Parameters

- `path` - File path (string)

#### Returns

String with the directory component including the trailing separator, or `nil` if the path has no directory component.

#### Examples

```lisp
(directory-file-name "/home/user/file.txt")  ; => "/home/user/"
(directory-file-name "file.txt")             ; => nil
```

### `file-name-nondirectory`

Return the filename component of a path.

#### Parameters

- `path` - File path (string)

#### Returns

String with the filename component after the last separator. Returns empty string if the path ends with a separator.

#### Examples

```lisp
(file-name-nondirectory "/home/user/file.txt")  ; => "file.txt"
(file-name-nondirectory "file.txt")             ; => "file.txt"
(file-name-nondirectory "/home/user/")            ; => ""
```

#### See Also

- `file-name-directory` - Get the directory component
- `directory-file-name` - Emacs alias for `file-name-directory`

Test whether a path is a directory.

#### Parameters

- `path` - File or directory path (string)

#### Returns

`#t` if the path exists and is a directory, `nil` otherwise (including if the path does not exist or is a regular file).

#### Examples

```lisp
(fs:directory? "/tmp")            ; => #t
(fs:directory? "/etc/hosts")      ; => nil (regular file)
(fs:directory? "/no/such/path")   ; => nil (does not exist)

; Use to check before calling delete-directory
(if (fs:directory? path)
    (fs:delete-directory path :recursive)
    (fs:delete path))
```

#### See Also

- `fs:exists?` - Check if path exists (file or directory)
- `fs:delete-directory` - Delete a directory
- `fs:mkdir` - Create a directory

### `system-type`

Return a symbol identifying the operating system family. Emacs Lisp style.

#### Parameters

None.

#### Returns

Symbol identifying the OS:

| Symbol       | Platform                             |
| ------------ | ------------------------------------ |
| `windows-nt` | Native Windows (MSVC/MinGW)          |
| `msys`       | MSYS2 / Cygwin (case-insensitive FS) |
| `darwin`     | macOS                                |
| `gnu/linux`  | Linux                                |
| `freebsd`    | FreeBSD                              |
| `netbsd`     | NetBSD                               |
| `openbsd`    | OpenBSD                              |
| `unknown`    | Unrecognized platform                |

#### Examples

```lisp
(system-type)        ; => gnu/linux (on Linux)
(system-type)        ; => windows-nt (on native Windows)
(system-type)        ; => msys (on MSYS2/Cygwin)

;; Branch on platform
(if (eq? (system-type) 'windows-nt)
    (fs:load "windows-init.lisp")
    (fs:load "unix-init.lisp"))

;; Guard case-sensitive-filesystem assertions
(unless (eq? (system-type) 'msys)
  (assert-false (fs:exists? "MIXED-CASE-File")
    "case-sensitive filesystem distinguishes case"))
```

#### Notes

- `msys` covers both Cygwin and MSYS2 (including UCRT64 and MINGW64
  shells). The filesystem is case-insensitive in these environments,
  which affects tests that assert file case sensitivity.
- On native Windows builds (not through MSYS2/Cygwin), `windows-nt` is
  returned instead.

#### See Also

- `fs:home-directory` - Get home directory (platform-specific)
- `fs:config-directory` - Get config directory (platform-specific)
- `fs:data-directory` - Get data directory (platform-specific)
- `fs:current-directory` - Get current working directory

### `*load-pathname*`

Return the path of the file currently being loaded. Common Lisp style variable.

#### Parameters

None.

#### Returns

String with the absolute or resolved path of the file currently being loaded, or `nil` when no file is being loaded (e.g., in the REPL or from `eval-string`).

#### Examples

```lisp
;; In a loaded file "foo.lisp":
*load-pathname*  ; => "/path/to/foo.lisp"

;; At the REPL
*load-pathname*  ; => nil
```

#### See Also

- `fs:load` - Load and evaluate a Lisp file
- `fs:current-directory` - Get current working directory

---

## Filesystem (fs module)

Files and directories. Granted by the host with `lisp_register_fs(L)`; the
`ditty` CLI grants it by default. A core-only interpreter has no way to
open a file or inspect the filesystem. Working with a stream you already
hold (`close`, `read-line`, `write-string`, `read-bytes`, ...) stays in
core — see the File I/O category.

### `fs:open`

Open a file for reading or writing.

#### Parameters

- `filename` - Path to file (string)
- `mode` - Optional mode: `"r"` (read, default), `"w"` (write), `"a"` (append).
  A `"b"` suffix (`"rb"`, `"wb"`, `"ab"`) is accepted and passed to `fopen`:
  on Windows it disables CRLF translation; on POSIX it changes nothing.
  Use binary modes with `read-bytes`/`write-bytes` so arbitrary bytes
  survive.
- `eol` - Optional explicit end-of-line style: `"\n"` or `"\r\n"`.
  If omitted, read-mode streams auto-detect the EOL by peeking up to
  4 KB of the file; write-mode streams default to `"\n"`.

#### Returns

File stream object for use with `read-line`, `write-line`, `write-string`,
`close`, etc. Returns error if file cannot be opened.

#### Examples

```lisp
(define f (fs:open "test.txt" "r"))          ; Open for reading, auto-detect EOL
(define f (fs:open "out.txt" "w"))           ; Open for writing, defaults to LF
(define f (fs:open "out.txt" "w" "\r\n"))    ; Open for writing with CRLF
(define f (fs:open "log.txt" "a"))           ; Open for appending
```

#### Notes

- Always close files with `(close stream)` when done. Files are not auto-closed.
- The EOL style is stored on the stream and drives `write-line` and
  `write-string`: both translate any `\n` in their input to the stored
  EOL, Emacs-Lisp-style.

#### See Also

- `close` - Close file stream
- `read-line` - Read line from file
- `write-line` - Write line to file
- `write-string` - Write string verbatim (with EOL translation)
- `stream-eol` - Query the stream's current EOL style

### `fs:delete`

Delete a file from filesystem. Refuses to delete directories — use `fs:delete-directory` instead.

#### Parameters

- `filename` - Path to file (string)

#### Returns

`nil` on success, error if deletion fails.

#### Examples

```lisp
(fs:delete "temp.txt")  ; => nil
(fs:delete "/no/such/file")  ; => Error: ...
```

#### Notes

Permanent operation - deleted files cannot be recovered.
If the path is a directory, an error is raised directing you to `fs:delete-directory`.

#### Errors

Returns error with system message if deletion fails (permission denied, file not found, is a directory, etc.)

#### See Also

- `fs:delete-directory` - Delete a directory

### `fs:load`

Load and evaluate Lisp file.

#### Parameters

- `filename` - Path to Lisp file (string)

#### Returns

Result of last expression in file, or error if load fails.

#### Examples

```lisp
(fs:load "utils.lisp")       ; Load utility functions
(fs:load "~/.lisprc")         ; Load config file
```

#### Notes

- Evaluates all expressions in file sequentially
- Returns value of last expression
- File must be valid Lisp syntax
- Definitions are added to current environment
- Use `fs:expand` to handle `~/` in paths

#### See Also

- `read-sexp` - Read without evaluating
- `fs:expand` - Expand `~/` paths

### `fs:read-file`

Read an entire file as exact bytes, preserving every byte including NUL,
0xFF and carriage returns.

#### Parameters

- `filename` - Path to file (string)

#### Returns

A bytevector with the exact file contents (no newline normalisation).

#### Errors

Signals `file-error` if the file cannot be opened or read.

#### Examples

```lisp
(fs:read-file "unix.txt")     ; => #u8(108 105 110 101 49 10 ...)
(fs:read-file "windows.txt")  ; => bytes with 13 10 pairs preserved
(utf8->string-lossy (fs:read-file "note.txt"))  ; text, decoded lossily
```

#### Notes

- Unlike `read-line`, this preserves CRLF sequences — useful for tools
  that need to detect or round-trip the original line-ending style.
- Opens the file in binary mode; the result is a bytevector, so binary
  files round-trip exactly. Decode text with `utf8->string` (strict) or
  `utf8->string-lossy`.
- Reads the entire file into memory; avoid on very large files.

#### See Also

- `fs:write-file` - Write a string or bytevector to a file
- `read-line` - Read line by line with newline normalisation
- `read-bytes` - Read bytes from an open stream

### `fs:home-directory`

Get the user's home directory path.

#### Parameters

None.

#### Returns

String with home directory path, or `nil` if home directory cannot be determined.

#### Examples

```lisp
(fs:home-directory)                    ; => "/home/alice" (Unix)
(fs:home-directory)                    ; => "C:\\Users\\Alice" (Windows)

; Use in paths
(define config-dir (concat (fs:home-directory) "/.config"))
; => "/home/alice/.config"
```

#### Platform Behavior

- **Unix/Linux/macOS**: Uses `$HOME` environment variable
- **Windows**: Uses `%USERPROFILE%` or `%HOMEDRIVE%%HOMEPATH%`

#### See Also

- `fs:expand` - Expand `~/` prefix in paths

### `fs:expand`

Expand `~/` prefix in file paths to the user's home directory.

#### Parameters

- `path` - File path (string), may start with `~/`

#### Returns

String with expanded path (if path starts with `~/`), or original string (if path does not start with `~/`).

#### Examples

```lisp
; Basic expansion
(fs:expand "~/config.lisp")
; => "/home/alice/config.lisp" (Unix)
; => "C:\\Users\\Alice\\config.lisp" (Windows)

; Subdirectories
(fs:expand "~/Documents/notes.txt")
; => "/home/alice/Documents/notes.txt" (Unix)

; No expansion (no ~/ prefix)
(fs:expand "/etc/config")         ; => "/etc/config"
(fs:expand "relative/path")       ; => "relative/path"
(fs:expand "./local.lisp")        ; => "./local.lisp"

; Just ~ expands to home directory
(fs:expand "~")                   ; => "/home/alice"

; Use with file I/O
(define file (fs:open (fs:expand "~/my-config.lisp") "r"))
(fs:load (fs:expand "~/scripts/init.lisp"))
```

#### Notes

- Detects `~/` at start of path
- Replaces `~/` with home directory from `fs:home-directory`
- Handles cross-platform path separators
- Works with both forward and backslashes after `~`

#### Errors

Returns error if:

- Home directory cannot be determined
- Argument is not a string

#### Use Cases

- Reading/writing user configuration files
- Loading user-specific scripts
- Saving data to user directories
- Cross-platform file operations

#### See Also

- `fs:home-directory` - Get home directory path
- `fs:open` - Open file
- `fs:load` - Load Lisp file

### `fs:data-directory`

Return the platform-specific user data directory for an application.

#### Parameters

- `app` - Application name (string)

#### Returns

String path. Does not create the directory.

#### Platform Behavior

- **Linux/macOS**: `$XDG_DATA_HOME/app` or `~/.local/share/app`
- **Windows**: `%LOCALAPPDATA%\app` or `%APPDATA%\app`

#### Examples

```lisp
(fs:data-directory "my-app")  ; => "/home/alice/.local/share/my-app"
(fs:mkdir (fs:data-directory "my-app"))  ; create it if needed
```

#### See Also

- `fs:config-directory` - Get platform config directory
- `fs:mkdir` - Create directories
- `os:getenv` - Read environment variables

### `fs:config-directory`

Return the platform-specific user config directory for an application.

#### Parameters

- `app` - Application name (string)

#### Returns

String path. Does not create the directory.

#### Platform Behavior

- **Linux/macOS**: `$XDG_CONFIG_HOME/app` or `~/.config/app`
- **Windows**: `%APPDATA%\app`

#### Examples

```lisp
(fs:config-directory "my-app")  ; => "/home/alice/.config/my-app"
(fs:mkdir (fs:config-directory "my-app"))  ; create it if needed
```

#### See Also

- `fs:data-directory` - Get platform data directory
- `fs:mkdir` - Create directories
- `os:getenv` - Read environment variables

### `fs:exists?`

Check if a file or directory exists.

#### Parameters

- `path` - File path (string)

#### Returns

#t if path exists, nil otherwise.

#### Examples

```lisp
(fs:exists? "/tmp")          ; => #t
(fs:exists? "/no/such/path") ; => nil
```

### `fs:mkdir`

Create a directory and all parent directories (like mkdir -p).

#### Parameters

- `path` - Directory path (string)

#### Returns

#t on success. Succeeds silently if directory already exists.

#### Examples

```lisp
(fs:mkdir "/tmp/my-app/data")  ; creates /tmp/my-app and /tmp/my-app/data
(fs:mkdir (fs:data-directory "my-app"))  ; create app data dir
```

#### See Also

- `fs:data-directory` - Get platform data directory
- `fs:config-directory` - Get platform config directory
- `fs:exists?` - Check if path exists

### `fs:delete-directory`

Delete a directory. Like Emacs Lisp's `fs:delete-directory`.

#### Parameters

- `path` - Directory path (string)
- `:recursive` - Optional keyword; if present, delete directory and all its contents

#### Returns

`nil` on success, error if deletion fails.

#### Examples

```lisp
(fs:delete-directory "/tmp/empty-dir")                  ; remove empty directory
(fs:delete-directory "/tmp/parent-dir" :recursive)     ; remove directory and all contents
```

#### Notes

Without `:recursive`, only empty directories can be removed (like `rmdir`).
With `:recursive`, the directory and all files and subdirectories inside it are deleted.
Use `fs:delete` for files — `fs:delete` will refuse to delete directories.

#### Errors

- Error if path is not a directory
- Error if directory is not empty and `:recursive` is not specified
- Error if deletion fails (permission denied, etc.)

#### See Also

- `fs:delete` - Delete a file
- `fs:mkdir` - Create a directory
- `fs:exists?` - Check if path exists

### `fs:directory?`

Check if a path is a directory.

#### Parameters

- `path` - File path (string)

#### Returns

`#t` if path is a directory, nil otherwise (or if path doesn't exist).

#### Examples

```lisp
(fs:directory? "/tmp")          ; => #t
(fs:directory? "/etc/passwd")   ; => nil
(fs:directory? "/no/such/path") ; => nil
```

### `fs:temp-directory`

Return the directory used for temporary files. Emacs Lisp style.

#### Parameters

None.

#### Returns

String with the system temporary directory path.

#### Platform Behavior

- **Unix/Linux/macOS**: `$TMPDIR` environment variable, or `/tmp` if unset
- **Windows**: `GetTempPath()` (checks `%TEMP%`, `%TMP%`, `%USERPROFILE%` in order)

#### Examples

```lisp
(fs:temp-directory)  ; => "/tmp" (Unix)
(fs:temp-directory)  ; => "C:\\Users\\Alice\\AppData\\Local\\Temp" (Windows)

;; Use with fs:make-temp-file for explicit temp path
(define tmp (fs:make-temp-file "myapp-"))
```

#### See Also

- `fs:make-temp-file` - Create a unique temporary file or directory

### `fs:make-temp-file`

Create a unique temporary file (or directory) and return its path. Emacs Lisp style.

The file or directory is created atomically with a unique name derived from the given prefix. The caller is responsible for deleting the file or directory when done (using `fs:delete` or `fs:delete-directory`).

#### Parameters

- `prefix` - String prefix for the generated name (may be empty)
- `:directory` - Optional keyword; if present, create a directory instead of a file

#### Returns

String with the path to the created file or directory.

#### Examples

```lisp
;; Create a temp file
(define tmp (fs:make-temp-file "ditty-"))
;; => "/tmp/ditty-a1B2c3"

;; Write and read
(define f (fs:open tmp "w"))
(write-line f "hello")
(close f)
(fs:delete tmp)

;; Create a temp directory
(define tmpdir (fs:make-temp-file "ditty-dir-" :directory))
;; => "/tmp/ditty-dir-Xy7z8q"
(fs:delete-directory tmpdir :recursive)
```

#### Notes

- The returned path includes the system temp directory prefix from `fs:temp-directory`
- On Unix, files are created with `0600` permissions and directories with `0700`
- The caller must clean up the created file or directory

#### Errors

Returns error if:

- No prefix argument is provided
- Prefix is not a string
- Temp file or directory cannot be created (permissions, disk full, etc.)

#### See Also

- `fs:temp-directory` - Get the system temp directory
- `fs:delete` - Delete a file
- `fs:delete-directory` - Delete a directory

### `fs:current-directory`

Return the current working directory. Racket style.

#### Parameters

None.

#### Returns

String with the current working directory path.

#### Platform Behavior

- **Unix/Linux/macOS**: Standard `getcwd()` system call
- **Windows**: `GetCurrentDirectoryA()` (ANSI path)

#### Examples

```lisp
(fs:current-directory)  ; => "/home/user/projects"
(fs:current-directory)  ; => "C:\\Users\\Alice\\Projects" (Windows)
```

#### See Also

- `fs:home-directory` - Get home directory (platform-specific)
- `fs:config-directory` - Get config directory (platform-specific)
- `fs:data-directory` - Get data directory (platform-specific)
- `*load-pathname*` - Get path of currently loading file

### `fs:save-package`

Save a package's own bindings to a file as valid Lisp source.

#### Parameters

- `filename` - Path to write (string)
- `package` (optional) - Package name (symbol). Defaults to current package.
- `:defun` (optional) - Extract lambdas into named `defun` forms for readability.
- `:format` (optional) - Pretty-print the output (requires `(require 'lisp-fmt)` first).

#### Returns

`#t` on success.

#### Examples

```lisp
(define x 42)
(fs:save-package "my-pkg.lisp")
(fs:save-package "math.lisp" 'math)
(fs:save-package "my-pkg.lisp" :defun)
(fs:save-package "math.lisp" 'math :defun)
(fs:save-package "my-pkg.lisp" :defun :format)
```

#### Notes

The output file can be loaded with `(fs:load filename)`. Strings are also accepted
for the package name and converted to symbols internally.

With `:defun`, top-level lambdas emit as `(defun name ...)` and nested lambdas
are extracted into separate defun forms referenced by name.

With `:format`, the output is pretty-printed using `lisp-fmt:format-file`
from the `lisp-fmt` library.
Load lisp-fmt.lisp first: `(fs:load "lisp/lisp-fmt.lisp")`.

### `fs:write-file`

Write a string (its UTF-8 bytes, without the terminating NUL) or a
bytevector to a file, replacing its contents. Binary: no EOL translation.

#### Parameters

- `path` - File path (string).
- `data` - String or bytevector.

#### Returns

`#t` on success.

#### Errors

Signals `file-error` when the file cannot be opened or written.

#### Examples

```lisp
(fs:write-file "out.bin" #u8(0 255 13 10))
(fs:write-file "note.txt" "hello\n")
```

### `fs:add-load-path`

Prepend a directory to the host-owned library load path. This is the
Lisp-level extension point: `require` searches `*load-path*`, which Lisp
code can read but not `set!`.

#### Parameters

- `dir` - Directory path (string).

#### Returns

The new `*load-path*` list.

#### Examples

```lisp
(fs:add-load-path "/opt/my-app/plugins")
(require 'my-plugin)
```

#### Notes

The host sets the initial path with `lisp_set_load_path`. The `ditty` CLI
derives it from `DITTY_LISP_PATH` and the platform data directories, and
prepends the entry script's directory.

---

## Functions

Function introspection and evaluation.

### `function-params`

Return the parameter list of a lambda or macro.

#### Parameters

- `func` - A lambda or macro

#### Returns

The parameter list of the function.

#### Examples

```lisp
(function-params (lambda (x y) (+ x y)))  ; => (x y)
```

### `function-body`

Return the body expression list of a lambda or macro.

#### Parameters

- `func` - A lambda or macro

#### Returns

The body expressions as a list.

#### Examples

```lisp
(function-body (lambda (x) (+ x 1)))  ; => ((+ x 1))
```

### `function-name`

Return the name of a lambda, macro, or builtin, or nil.

#### Parameters

- `func` - A lambda, macro, or builtin

#### Returns

The name as a string, or nil if anonymous.

#### Examples

```lisp
(function-name +)              ; => "+"
(function-name (lambda (x) x)) ; => nil
```

### `documentation`

Get the documentation string of a binding. The symbol is resolved with the same
lookup as evaluation: local scope, the code's package, used packages, then
`core`; `pkg:name`, `pkg::name`, and macro-hygiene aliases are followed.

#### Parameters

- `symbol` - Symbol name (quoted)

#### Returns

String containing the documentation, or `nil` if the binding has no docstring.

#### Examples

```lisp
; User-defined function
(define calculate-area
  (lambda (width height)
    "Calculate the area of a rectangle."
    (* width height)))

(documentation 'calculate-area)
; => "Calculate the area of a rectangle."

; Qualified and private package bindings
(documentation 'net:read)   ; => docs for the net module's read
(documentation 'net::read)  ; => same binding via private qualified syntax

; Unbound symbol without a docstring
(documentation 'nonexistent)  ; => nil

; Function without docstring
(define no-doc (lambda (x) (* x 2)))
(documentation 'no-doc)       ; => nil
```

#### Notes

- Similar to Emacs Lisp's `documentation` function
- Docstrings are stored per binding, so packages can define the same name with
  different documentation (`net:read` and `http:read` are distinct)
- Special forms keep their documentation on the syntax name
- Docstrings use CommonMark (Markdown) format

#### Errors

Returns error if:

- No argument is provided
- Argument is not a symbol

#### See Also

- `bound?` - Check if symbol is bound
- `set-documentation!` - Set documentation for symbol

### `bound?`

Check if a symbol resolves to a binding.

#### Parameters

- `symbol` - Symbol name (quoted)

#### Returns

`#t` if the symbol is bound, `#f` otherwise.

#### Examples

```lisp
(bound? 'car)              ; => #t (core fallback)
(bound? 'nonexistent)      ; => #f
(define my-var 42)
(bound? 'my-var)           ; => #t
(bound? 'net:read)         ; => #t when the net module is granted
(bound? 'net::private)     ; => #t only for private qualified names
```

#### Notes

- Used by `defvar` macro to conditionally define variables
- Follows the same package lookup as evaluation (`pkg:name` requires export,
  `pkg::name` reaches private bindings) and macro-hygiene aliases
- Checks local/parent scopes, the code's package, used packages and `core`

#### See Also

- `defvar` - Define variable only if unbound
- `documentation` - Get documentation for symbol

### `set-documentation!`

Set the documentation string of a binding. The symbol is resolved with the same
lookup as evaluation; the binding must exist.

#### Parameters

- `symbol` - Symbol name (quoted)
- `docstring` - Documentation string (CommonMark format)

#### Returns

`#t` on success.

#### Examples

```lisp
; Set docstring on a bound symbol
(define my-var 42)
(set-documentation! 'my-var "The answer to everything.")
(documentation 'my-var)  ; => "The answer to everything."

; Set a package binding's docstring
(set-documentation! 'mylib:helper "Internal helper.")
```

#### Notes

- Used by `defvar` and `defconst` macros
- Docstrings use CommonMark (Markdown) format
- Docstrings are stored per binding (not globally on the symbol), so two
  packages may document the same name differently
- Macro-hygiene aliases are followed

#### Errors

Signals an error if:

- First argument is not a symbol
- Second argument is not a string
- The symbol is unbound (`unbound-variable`)
- The resolved binding belongs to a sealed package (`package-error`)

#### See Also

- `documentation` - Get documentation for symbol
- `defvar` - Define variable with optional docstring
- `defconst` - Define constant with optional docstring

### `eval`

Evaluate an expression in the current environment.

#### Parameters

- `expression` - A Lisp expression to evaluate

#### Returns

The result of evaluating the expression.

#### Examples

```lisp
(eval '(+ 1 2))         ; => 3
(eval 'my-function)      ; => #<lambda my-function ...>
```

#### Notes

Useful for evaluating quoted expressions and symbols to get their bound values.

### `exit`

`(exit)` or `(exit code)`

Unwinds evaluation to the host with the given exit code (default 0).
`unwind-protect` cleanups run on the way out; `condition-case` cannot catch
an exit. At the C API boundary, `lisp_try_*` returns `LISP_EXIT` with the
code as an integer in `*out`; the `ditty` CLI leaves with that code after
the interpreter's cleanups. `quit` is an alias.

### `quit`

Alias for `exit`. See `exit`.

### `interrupt-error?`

`(interrupt-error? value)`

Returns `#t` when `value` is an error object of type `interrupt-error` —
the signal raised when evaluation is interrupted (Ctrl-C in the REPL, or the
host calling `lisp_interrupt()`), with the message `"Interrupted"`.

Use it in a catch-all `condition-case` handler so the user's abort is not
mistaken for a program failure:

```lisp
(condition-case err
  (do-work)
  (error (if (interrupt-error? err)
           (signal err)
         (recover-from err))))
```

### Standard Library Aliases

The following aliases are defined in the standard library via `defalias`. They resolve to the same function.

- `doc` - Alias for `documentation`
- `doc-set!` - Alias for `set-documentation!`

---

## Hash Tables

Mutable key-value hash table operations.

Hash tables support all key types: strings, symbols, keywords, integers, floats, characters, booleans, nil, lists, vectors, and other hash tables. Keys are compared by value (structural equality), so `(hash-ref ht '(1 2))` will find a key set with `(hash-set! ht '(1 2) val)`.

### `make-hash-table`

Create a new empty hash table.

#### Returns

A new hash table with no entries.

#### Examples

```lisp
(define ht (make-hash-table))
(hash-set! ht "key" "value")
(hash-ref ht "key")         ; => "value"
```

### `hash-ref`

Get value for key from hash table.

#### Parameters

- `hash-table` - The hash table to query
- `key` - The key to look up

#### Returns

The value associated with `key`, or `nil` if key not found.

#### Examples

```lisp
(define ht (make-hash-table))
(hash-set! ht "name" "Alice")
(hash-ref ht "name")        ; => "Alice"
(hash-ref ht "missing")     ; => nil
```

### `hash-set!`

Set key-value pair in hash table (mutating operation).

#### Parameters

- `hash-table` - The hash table to modify
- `key` - The key to set
- `value` - The value to associate with key

#### Returns

The value that was set.

#### Examples

```lisp
(define ht (make-hash-table))
(hash-set! ht "name" "Alice")    ; => "Alice"
(hash-set! ht "age" 30)           ; => 30
(hash-ref ht "name")              ; => "Alice"
```

#### Notes

Modifies hash table in place. If key already exists, value is updated.

### `hash-remove!`

Remove key-value pair from hash table (mutating operation).

#### Parameters

- `hash-table` - The hash table to modify
- `key` - The key to remove

#### Returns

`#t` if key was found and removed, `nil` if key wasn't present.

#### Examples

```lisp
(define ht (make-hash-table))
(hash-set! ht "key" "value")
(hash-remove! ht "key")       ; => #t
(hash-remove! ht "missing")   ; => nil
```

### `hash-clear!`

Remove all entries from hash table (mutating).

#### Parameters

- `table` - Hash table to clear

#### Returns

`nil`

#### Examples

```lisp
(define ht (make-hash-table))
(hash-set! ht "key1" 10)
(hash-set! ht "key2" 20)
(hash-count ht)         ; => 2
(hash-clear! ht)
(hash-count ht)         ; => 0
```

#### Notes

This is a mutating operation (note the `!` suffix). The hash table is modified in place.

#### See Also

- `hash-remove!` - Remove single entry
- `hash-count` - Get entry count
- `make-hash-table` - Create new hash table

### `hash-count`

Get the number of key-value pairs in hash table.

#### Parameters

- `hash-table` - The hash table to measure

#### Returns

Integer count of entries in the hash table.

#### Examples

```lisp
(define ht (make-hash-table))
(hash-count ht)                  ; => 0
(hash-set! ht "a" 1)
(hash-set! ht "b" 2)
(hash-count ht)                  ; => 2
```

### `hash-keys`

Get list of all keys in hash table.

#### Parameters

- `hash-table` - The hash table to query

#### Returns

List of all keys in the hash table. Order is not guaranteed.

#### Examples

```lisp
(define ht (make-hash-table))
(hash-set! ht "name" "Alice")
(hash-set! ht "age" 30)
(hash-keys ht)               ; => ("name" "age") or ("age" "name")
```

### `hash-values`

Get list of all values in hash table.

#### Parameters

- `hash-table` - The hash table to query

#### Returns

List of all values in the hash table. Order is not guaranteed.

#### Examples

```lisp
(define ht (make-hash-table))
(hash-set! ht "name" "Alice")
(hash-set! ht "age" 30)
(hash-values ht)             ; => ("Alice" 30) or (30 "Alice")
```

### `hash-entries`

Get list of all key-value pairs as cons cells.

#### Parameters

- `hash-table` - The hash table to query

#### Returns

List of `(key . value)` pairs. Order is not guaranteed.

#### Examples

```lisp
(define ht (make-hash-table))
(hash-set! ht "name" "Alice")
(hash-set! ht "age" 30)
(hash-entries ht)            ; => (("name" . "Alice") ("age" . 30))
```

#### Notes

Useful for iterating over hash tables with association list functions.

---

## HTTP

HTTP and HTTPS client requests (the `http` module). Granted by the host with
`lisp_register_http(L, policy)`; the `ditty` CLI grants it by default.
The host policy `LISP_NET_PUBLIC_ONLY` refuses private and loopback
addresses on every request and stream; scripts can tighten but never relax
it.

Each interpreter owns one HTTP client wired to its DNS cache and default TLS
trust configuration. Keep-alive is off: every request uses its own connection.
Certificate verification is always on.

A 404 or 500 is an ordinary result, not an error. Network failures signal
`network-error`; `error-data` is the kind keyword: `:dns` (name resolution),
`:socket` (connect or send), `:tls` (TLS unavailable or handshake failure),
`:timeout`, `:closed` (peer closed early or the stream was closed),
`:cancelled` (the stream or connection was cancelled), `:aborted` (a body
callback aborted the transfer), `:url` (invalid URL), `:body-limit` (the
`:max-body` cap was exceeded), `:redirect` (redirect failure), or `:protocol`
(invalid request options and other protocol errors).

Text bodies and header values decode lossily: invalid UTF-8 and NUL bytes
become U+FFFD. Use `:binary #t` when the response body must be exact bytes.

### `http:request`

Perform an HTTP(S) request and collect the response.

#### Parameters

- `url` - Absolute `http://` or `https://` URL (string).
- `:method` (optional) - Request method (default `"GET"`).
- `:headers` (optional) - List of `(name . value)` string pairs.
- `:body` (optional) - Request body: a string or a bytevector.
- `:binary` (optional) - When truthy, return the response body as a
  bytevector instead of a lossily decoded string.
- `:output` (optional) - An open output stream (file stream or output string
  port). The response body is written to it with no size cap, and no body is
  collected in memory.
- `:timeout` (optional) - Inactivity timeout in milliseconds (default 30000;
  0 disables it).
- `:max-redirects` (optional) - Redirect hop limit. Defaults to 5 for `GET`
  or `HEAD` without a body, otherwise 0. Only `GET`/`HEAD` without a body
  follow redirects; `:max-redirects` above 0 on other requests signals
  `network-error` `:protocol`. A `303` on `GET`/`HEAD` keeps its method.
- `:max-body` (optional) - Cap on the collected response body in bytes:
  a positive integer, or `nil` for no cap (default 4 MiB). Ignored with
  `:output`.
- `:public-only` (optional) - When truthy, refuse private and loopback
  addresses. A host grant with `LISP_NET_PUBLIC_ONLY` enforces this
  regardless of the value passed here.
- `:secret-headers` (optional) - Extra header names (list of strings) that
  must be dropped on a cross-origin redirect, in addition to `Authorization`,
  `Cookie`, `Proxy-Authorization` and `Host`.
- `:async` (optional) - When truthy, return immediately with a waitable
  request handle (a generic handle of type `"http-request"`) instead of
  waiting for the response; advance it with `http:step`. Last value wins.
  `http:open` does not accept `:async` (it is always a handle). Immediate
  validation failures (option parsing, an invalid URL/method/redirect
  configuration, a closed `:output` stream) are still raised at the call.

#### Returns

Without `:async`, an association list with symbol keys:

- `status` - HTTP status code (integer).
- `headers` - List of `(name . value)` string pairs in wire order (head
  headers, then chunked trailers). Header names are lowercased.
- `url` - Final URL after redirects.
- `body` - Response body (string; bytevector with `:binary`), or `nil` when
  `:output` was given.

With `:async #t`, an `http-request` handle instead. It is a waitable handle:
`net:wait` and `tty:wait` accept it and report it ready when the request has
finished or its next step is due (`http:step` advances it). The handle's
`wait_ms()` deadline is the request's own `:timeout` inactivity budget.

#### Errors

Signals `network-error` on transport/protocol failure (see the module
overview). Exceeding `:max-body` signals `network-error` `:body-limit`. A
closed `:output` stream signals `stream-error`. With `:async #t`, start-time
failures raise here with the same error objects as the blocking call; engine
failures surface from `http:step`.

#### Examples

```lisp
(define r (http:request "https://example.com/api"
            :method "POST"
            :headers '(("Content-Type" . "application/json"))
            :body "{\"q\":1}"))

(alist-get 'status r)    ; => 200
(alist-get 'headers r)   ; => (("content-type" . "application/json") ...)
(alist-get 'url r)       ; => final URL after redirects
(read-json (open-input-string (alist-get 'body r)))

;; Binary response body
(http:request "https://example.com/blob" :binary #t)

;; Stream the body to an output port
(define p (open-output-string))
(http:request "https://example.com/file" :output p)
```

### `http:step`

Advance an async HTTP request one non-blocking step.

#### Parameters

- `handle` - Request handle returned by `(http:request URL ... :async #t)`.

#### Returns

The keyword `:pending` while the request is still in flight (or a step is
due), or the result association list on success (same shape as
`http:request`). A terminal outcome is latched on the handle: later steps
return the same result or re-raise the same terminal error.

#### Errors

Signals `type-error` for a non-handle or non-request handle, and
`network-error` `:closed` for a closed request handle.

Signals `network-error` on transport/protocol failure with the same kind,
message and `error-data` as the blocking `http:request` (`:timeout`,
`:socket`, `:dns`, `:tls`, `:closed`, `:body-limit`, `:redirect`,
`:protocol`, `:url`, ...). Exceeding `:max-body` signals `network-error`
`:body-limit`; an `:output` write or flush failure signals `stream-error`
with the blocking call's messages; a cancelled request signals
`network-error` `:cancelled` with detail `"cancelled"`.

#### Examples

```lisp
(define h (http:request "https://example.com/api" :async #t))

;; Cooperative loop without fibers
(let loop ()
  (let ((r (http:step h)))
    (if (eq? r :pending)
        (progn (net:wait (list h) 1000) (loop))
        (alist-get 'status r))))
(http:close h)
```

### `http:open`

Start a streaming request. The response head and body are pulled lazily with
`http:response` and `http:read`.

#### Parameters

- `url` - Absolute `http://` or `https://` URL (string).
- `:method`, `:headers`, `:body`, `:timeout`, `:max-redirects`,
  `:public-only`, `:secret-headers` - As for `http:request`.
- `:binary` (optional) - When truthy, `http:read` returns bytevectors instead
  of strings.

#### Returns

An http stream handle. It is a waitable handle: `net:wait` and
`tty:wait` accept it and report it ready when a body chunk is buffered,
the stream finished, or the request needs its next step.

#### Errors

Signals `network-error` immediately for an invalid URL, invalid request
options or an immediate connection setup failure.

#### Examples

```lisp
(define s (http:open "https://example.com/events"
            :method "POST"
            :body "{\"subscribe\":1}"))
(http:response s)        ; blocks until status and headers
(http:read s)            ; next chunk, nil at end
(http:close s)
```

### `http:response`

Wait for the response status and headers to become available.

#### Parameters

- `stream` - Http stream handle from `http:open`.
- `:timeout` (optional) - Budget in milliseconds for this call. Omitted
  waits until the head arrives (the request's own `:timeout` still applies).
  `0` advances the request once and returns immediately; a positive value
  waits at most that long.

#### Returns

An association list with `status`, `headers` (lowercased names, in wire
order) and `url` (the final URL after redirects), or the symbol `timeout`
when `:timeout` expired before the head arrived. The stream stays usable
after a timeout and can be retried; it can be called again later.

#### Errors

Signals `network-error` (with kind `:closed` for a closed handle, or
`:cancelled` when the stream was cancelled before the head was observed).

#### Examples

```lisp
(alist-get 'status (http:response s))

;; Non-blocking step inside a cooperative net:wait loop
(let ((r (http:response s :timeout 0)))
  (if (eq? r 'timeout)
      'not-ready
      (alist-get 'status r)))
```

### `http:read`

Return the next chunk of the response body from a stream.

#### Parameters

- `stream` - Http stream handle from `http:open`.
- `:timeout` (optional) - Budget in milliseconds for this call. Omitted
  waits until a chunk is available or the body ends. `0` advances the
  request once and returns immediately; a positive value waits at most that
  long.

#### Returns

A string (or a bytevector when opened with `:binary #t`) for the next body
chunk, `nil` at the end of the body, or the symbol `timeout` when `:timeout`
expired before a chunk arrived. `timeout` is not end-of-stream: call again
after `net:wait` reports the stream ready. Text chunks never split a UTF-8
character: an incomplete trailing sequence is held until the next chunk or
the end of the stream (where it decodes as U+FFFD). Invalid bytes and NUL
decode lossily to U+FFFD.

The request is advanced only by calls to `http:read` and `http:response`.
With `:timeout 0` a stalled peer never holds the cooperative loop: the call
returns `timeout` and the stream can be parked in `net:wait` again. An idle
reader applies TCP backpressure to the sender.

#### Errors

Signals `network-error` on a transport/protocol failure, with kind
`:cancelled` when the stream was cancelled. Bytes received before a terminal
error (including a cancel) are returned first; the next `http:read` signals
the error.

#### Examples

```lisp
(do ((chunk (http:read s) (http:read s)))
    ((null? chunk))
  (write-string out chunk))

;; Non-blocking poll
(if (eq? (http:read s :timeout 0) 'timeout)
    (net:wait (list s) 1000)
    nil)
```

### `http:close`

Close an http stream or request handle. Idempotent; an in-flight request is
cancelled silently and its connection released. Use `http:cancel` instead
when someone may be parked on the handle in `net:wait` and needs to observe
the cancellation.

#### Parameters

- `handle` - Http stream handle from `http:open` or request handle from
  `(http:request URL ... :async #t)`.

#### Returns

`nil`.

#### Examples

```lisp
(http:close s)
```

### `http:cancel`

Cancel an in-flight stream or request handle without closing it.

#### Parameters

- `handle` - Http stream handle from `http:open` or request handle from
  `(http:request URL ... :async #t)`.

#### Behaviour

The request's connection is released and the handle becomes terminal with
kind `:cancelled`, but the handle stays open: `net:wait` reports it ready (so
a parked waiter wakes), `http:response` signals `network-error` `:cancelled`
(a request handle signals it from `http:step`), and `http:read` returns any
bytes already received before signalling `:cancelled` on the next call.
`http:close` afterwards frees the handle.

Cancelling an already finished handle is a no-op and does not overwrite the
completed or failed outcome.

#### Returns

`nil`.

#### Errors

Signals `type-error` for a non-handle and `network-error` `:closed` for a
closed handle (the message names the handle kind: `"http:cancel: stream is
closed"` or `"http:cancel: request is closed"`).

#### Examples

```lisp
;; A cooperative loop cancelling one stalled transfer
(http:cancel s)
;; A waiter parked on s in net:wait wakes, then:
(condition-case e (http:read s)
  (network-error (error-data e)))   ; => :cancelled
(http:close s)
```

---

## Lists

List construction, access, and higher-order operations.

### `car`

Get the first element of a list.

#### Parameters

- `list` - A non-empty list

#### Returns

The first element of the list.

#### Examples

```lisp
(car '(1 2 3))           ; => 1
(car '("a" "b"))        ; => "a"
(car (list 10 20 30))    ; => 10
```

#### See Also

- `cdr` - Get the rest of a list
- `cons` - Construct a new list cell

### `cdr`

Get the rest of a list (all elements except the first).

#### Parameters

- `list` - A non-empty list

#### Returns

A list containing all elements except the first. Returns `nil` if the list has only one element.

#### Examples

```lisp
(cdr '(1 2 3))           ; => (2 3)
(cdr '(1))               ; => nil
(cdr '("a" "b" "c"))    ; => ("b" "c")
```

#### See Also

- `car` - Get the first element of a list
- `cons` - Construct a new list cell

### `caar`

Return the car of the car of a list. Equivalent to `(car (car x))`.

#### Parameters

- `list` - A nested list

#### Returns

The first element of the first element.

#### Examples

```lisp
(caar '((1 2) 3))    ; => 1
(caar '((a b) c d))  ; => a
```

#### See Also

- `car` - First element
- `cadr` - Second element

### `cadr`

Return the car of the cdr of a list. Equivalent to `(car (cdr x))`. Same as `second`.

#### Parameters

- `list` - A list with at least two elements

#### Returns

The second element of the list.

#### Examples

```lisp
(cadr '(1 2 3))      ; => 2
(cadr '(a b c))      ; => b
```

#### See Also

- `car` - First element
- `caddr` - Third element

### `cdar`

Return the cdr of the car of a list. Equivalent to `(cdr (car x))`.

#### Parameters

- `list` - A list whose first element is a list

#### Returns

The rest of the first element.

#### Examples

```lisp
(cdar '((1 2 3) 4))  ; => (2 3)
(cdar '((a b) c))    ; => (b)
```

#### See Also

- `cdr` - Rest of list
- `caar` - First of first

### `cddr`

Return the cdr of the cdr of a list. Equivalent to `(cdr (cdr x))`.

#### Parameters

- `list` - A list with at least two elements

#### Returns

The list without its first two elements.

#### Examples

```lisp
(cddr '(1 2 3 4))    ; => (3 4)
(cddr '(a b))        ; => nil
```

#### See Also

- `cdr` - Rest of list
- `caddr` - Third element
- `cdddr` - Rest after three elements

### `caddr`

Return the third element of a list. Equivalent to `(car (cdr (cdr x)))`. Same as `third`.

#### Parameters

- `list` - A list with at least three elements

#### Returns

The third element of the list.

#### Examples

```lisp
(caddr '(1 2 3 4))   ; => 3
(caddr '(a b c))     ; => c
```

#### See Also

- `cadr` - Second element
- `cadddr` - Fourth element

### `cadddr`

Return the fourth element of a list. Equivalent to `(car (cdr (cdr (cdr x))))`. Same as `fourth`.

#### Parameters

- `list` - A list with at least four elements

#### Returns

The fourth element of the list.

#### Examples

```lisp
(cadddr '(1 2 3 4 5)) ; => 4
(cadddr '(a b c d))   ; => d
```

#### See Also

- `caddr` - Third element
- `fourth` - Alias for this function

### `cdddr`

Return the cdr of the cdr of the cdr of a list. Equivalent to `(cdr (cdr (cdr x)))`.

#### Parameters

- `list` - A list with at least three elements

#### Returns

The list without its first three elements.

#### Examples

```lisp
(cdddr '(1 2 3 4 5)) ; => (4 5)
(cdddr '(a b c))     ; => nil
```

#### See Also

- `cddr` - Rest after two elements
- `cadddr` - Fourth element

### `first`

Return the first element of a list. Alias for `car`.

#### Parameters

- `list` - A non-empty list

#### Returns

The first element of the list.

#### Examples

```lisp
(first '(1 2 3))     ; => 1
(first '(a b c))     ; => a
```

#### See Also

- `second` - Second element
- `rest` - All but first element

### `second`

Return the second element of a list. Alias for `cadr`.

#### Parameters

- `list` - A list with at least two elements

#### Returns

The second element of the list.

#### Examples

```lisp
(second '(1 2 3))    ; => 2
(second '(a b c))    ; => b
```

#### See Also

- `first` - First element
- `third` - Third element

### `third`

Return the third element of a list. Alias for `caddr`.

#### Parameters

- `list` - A list with at least three elements

#### Returns

The third element of the list.

#### Examples

```lisp
(third '(1 2 3 4))   ; => 3
(third '(a b c))     ; => c
```

#### See Also

- `second` - Second element
- `fourth` - Fourth element

### `fourth`

Return the fourth element of a list. Alias for `cadddr`.

#### Parameters

- `list` - A list with at least four elements

#### Returns

The fourth element of the list.

#### Examples

```lisp
(fourth '(1 2 3 4 5)) ; => 4
(fourth '(a b c d))   ; => d
```

#### See Also

- `third` - Third element
- `first` - First element

### `rest`

Return all elements except the first. Alias for `cdr`.

#### Parameters

- `list` - A non-empty list

#### Returns

A list of all elements except the first. Returns `nil` for a single-element list.

#### Examples

```lisp
(rest '(1 2 3))      ; => (2 3)
(rest '(a))          ; => nil
```

#### See Also

- `first` - First element
- `cdr` - Same function

### `set-car!`

Set the first element of a cons cell (mutating).

#### Parameters

- `pair` - A cons cell to modify
- `value` - The new value for the car

#### Returns

The new value.

#### Examples

```lisp
(define x '(1 2 3))
(set-car! x 99)          ; => 99
x                        ; => (99 2 3)

(define y (cons 'a 'b))
(set-car! y 'z)          ; => z
y                        ; => (z . b)
```

#### See Also

- `set-cdr!` - Set the rest of a cons cell
- `car` - Get the first element

### `set-cdr!`

Set the rest of a cons cell (mutating).

#### Parameters

- `pair` - A cons cell to modify
- `value` - The new value for the cdr

#### Returns

The new value.

#### Examples

```lisp
(define x '(1 2 3))
(set-cdr! x '(99))       ; => (99)
x                        ; => (1 99)

(define y (cons 'a 'b))
(set-cdr! y 'z)          ; => z
y                        ; => (a . z)
```

#### See Also

- `set-car!` - Set the first element of a cons cell
- `cdr` - Get the rest of a list

### `cons`

Construct a new list cell (cons cell).

#### Parameters

- `element` - The value to place in the car (first position)
- `list` - The list to place in the cdr (rest position)

#### Returns

A new list with `element` as the first item and `list` as the rest.

#### Examples

```lisp
(cons 1 '(2 3))          ; => (1 2 3)
(cons 'a nil)            ; => (a)
(cons 1 (cons 2 '()))    ; => (1 2)
```

#### See Also

- `car` - Get the first element
- `cdr` - Get the rest
- `list` - Create a list from multiple elements

### `list`

Create a list from the given elements.

#### Parameters

- `elements...` - Zero or more elements to put in the list

#### Returns

A new list containing all the provided elements. Returns `nil` for empty list.

#### Examples

```lisp
(list 1 2 3)             ; => (1 2 3)
(list "a" "b" "c")      ; => ("a" "b" "c")
(list)                   ; => nil
(list (+ 1 2) (* 3 4))   ; => (3 12) (evaluates arguments)
```

#### See Also

- `cons` - Construct a single list cell
- `append` - Concatenate lists

### `length`

Get the length of a sequence (list, string, vector, or bytevector).

#### Parameters

- `sequence` - A list, string, vector, or bytevector

#### Returns

Integer count of elements/characters/bytes in the sequence.

#### Examples

```lisp
(length '(1 2 3))        ; => 3
(length "hello")         ; => 5
(length #(a b c))        ; => 3
(length #u8(1 2 3))      ; => 3
(length '())              ; => 0
```

#### Notes

Unified function for all sequence types. For strings, returns UTF-8 character count; for bytevectors, the byte count.

### `list-ref`

Get element at index from list (0-based).

#### Parameters

- `list` - The list to access
- `index` - Zero-based index (integer)

#### Returns

The element at the specified index.

#### Examples

```lisp
(list-ref '(a b c) 0)        ; => a
(list-ref '(a b c) 2)        ; => c
(list-ref '(1 2 3 4) 3)      ; => 4
```

#### Errors

Returns error if the index is negative, out of bounds, or a non-finite
number.

### `reverse`

Reverse a list.

#### Parameters

- `list` - The list to reverse

#### Returns

New list with elements in reverse order.

#### Examples

```lisp
(reverse '(1 2 3))           ; => (3 2 1)
(reverse '(a))               ; => (a)
(reverse '())                ; => nil
```

#### Notes

Returns a new list (does not modify input).

### `append`

Concatenate multiple lists into a single list.

#### Parameters

- `lists...` - Zero or more lists to concatenate

#### Returns

A new list containing all elements from all input lists in order. Returns `nil` if no arguments provided.

#### Examples

```lisp
(append '(1 2) '(3 4))               ; => (1 2 3 4)
(append '(1 2) '(3 4) '(5 6))        ; => (1 2 3 4 5 6)
(append '() '(1 2))                  ; => (1 2)
(append '(1 2) '())                  ; => (1 2)
(append)                             ; => nil
```

#### Notes

- Returns a **new list** (does not modify input lists)
- Works with any number of lists

### `assoc`

Find key-value pair in association list using structural equality.

#### Parameters

- `key` - Key to search for
- `alist` - Association list (list of `(key . value)` pairs)

#### Returns

The first `(key . value)` pair where key matches (using `equal?`), or `nil` if not found.

#### Examples

```lisp
(assoc 'name '((name . "Alice") (age . 30)))     ; => (name . "Alice")
(assoc 'city '((name . "Bob") (age . 25)))       ; => nil
(assoc '(1 2) '(((1 2) . "pair") (3 . "x")))   ; => ((1 2) . "pair")
```

#### Notes

Uses deep structural comparison (`equal?`). For pointer equality, use `assq`.

#### See Also

- `assq` - Pointer equality search
- `assv` - Value equality search
- `alist-get` - Get value directly

### `assq`

Find key-value pair in association list using pointer equality.

#### Parameters

- `key` - Key to search for
- `alist` - Association list (list of `(key . value)` pairs)

#### Returns

The first `(key . value)` pair where key matches (using `eq?`), or `nil` if not found.

#### Examples

```lisp
(assq 'name '((name . "Alice") (age . 30)))      ; => (name . "Alice")
(assq 'city '((name . "Bob") (age . 25)))        ; => nil
```

#### Notes

- Uses pointer equality (`eq?`) - fastest but only reliable for symbols
- Symbols are always interned, so `assq` is safe for symbol keys
- NOT reliable for numbers or strings (use `assoc` instead)

#### See Also

- `assoc` - Structural equality search
- `eq?` - Pointer equality predicate

### `assv`

Find key-value pair in association list using value equality.

#### Parameters

- `key` - Key to search for
- `alist` - Association list (list of `(key . value)` pairs)

#### Returns

The first `(key . value)` pair where key matches (using `eqv?`), or `nil` if not found.

#### Examples

```lisp
(assv 42 '((42 . "answer") (10 . "ten")))       ; => (42 . "answer")
(assv 'key '((key . "value") (x . "y")))        ; => (key . "value")
```

#### Notes

Uses `eqv?` equality (same as `equal?` in this implementation).

#### See Also

- `assoc` - Structural equality (equivalent in this implementation)
- `assq` - Pointer equality

### `alist-get`

Get value for key from association list with optional default.

#### Parameters

- `key` - Key to search for
- `alist` - Association list (list of `(key . value)` pairs)
- `default` - Optional default value (defaults to `nil`)

#### Returns

The value (cdr) of the first matching pair, or `default` if key not found.

#### Examples

```lisp
(alist-get 'name '((name . "Alice") (age . 30)))        ; => "Alice"
(alist-get 'city '((name . "Bob")) "Unknown")          ; => "Unknown"
(alist-get 'missing '((a . 1) (b . 2)))                  ; => nil
```

#### Notes

Returns the **value** directly, not the `(key . value)` pair.

#### See Also

- `assoc` - Get full key-value pair
- `hash-ref` - Hash table lookup

### `member`

Find element in list using structural equality.

#### Parameters

- `item` - Item to search for
- `list` - List to search in

#### Returns

The tail of the list starting from the first match, or `nil` if not found.

#### Examples

```lisp
(member 'b '(a b c d))          ; => (b c d)
(member 'x '(a b c))            ; => nil
(member "foo" '("bar" "foo" "baz"))  ; => ("foo" "baz")
```

#### Notes

Uses deep structural comparison (`equal?`). For pointer equality, use `memq`.

#### See Also

- `memq` - Pointer equality search
- `assoc` - Association list lookup

### `memq`

Find element in list using pointer equality.

#### Parameters

- `item` - Item to search for
- `list` - List to search in

#### Returns

The tail of the list starting from the first match, or `nil` if not found.

#### Examples

```lisp
(memq 'b '(a b c d))            ; => (b c d)
(memq 'x '(a b c))              ; => nil
```

#### Notes

- Uses pointer equality (`eq?`) - fastest but only reliable for symbols
- Symbols are always interned, so `memq` is safe for symbol searches
- NOT reliable for numbers or strings (use `member` instead)

#### See Also

- `member` - Structural equality search
- `assq` - Association list lookup with eq?

### `map`

Apply function to each element of list, return new list of results.

#### Parameters

- `function` - Function to apply to each element
- `list` - List to process

#### Returns

New list containing results of applying `function` to each element.

#### Examples

```lisp
(map (lambda (x) (* x 2)) '(1 2 3 4))    ; => (2 4 6 8)
(map car '((1 . 2) (3 . 4) (5 . 6)))     ; => (1 3 5)
(map string-upcase '("a" "b" "c"))      ; => ("A" "B" "C")
```

### `mapcar`

Apply function to each element of a list. Alias for `map`.

#### Parameters

- `function` - Function to apply to each element
- `list` - List of elements

#### Returns

New list of results from applying `function` to each element.

#### Examples

```lisp
(mapcar (lambda (x) (* x 2)) '(1 2 3))  ; => (2 4 6)
```

#### See Also

- `map` - Same function
- `filter` - Select elements matching predicate

### `for-each`

Apply a function to each element of a list for its side effects.

#### Parameters

- `function` - Function to apply to each element
- `list` - List to traverse

#### Returns

`nil`.

#### Examples

```lisp
(for-each (lambda (x) (princ x) (terpri)) '(1 2 3))
(for-each princ '("a" "b" "c"))
```

#### See Also

- `map` - Collect the results instead of discarding them

### `filter`

Filter list elements that satisfy a predicate function.

#### Parameters

- `predicate` - Function that returns true/false for each element
- `list` - List to filter

#### Returns

New list containing only elements for which `predicate` returns non-nil.

#### Examples

```lisp
(filter (lambda (x) (> x 0)) '(1 -2 3 -4 5))  ; => (1 3 5)
(filter even? '(1 2 3 4 5 6))                 ; => (2 4 6)
(filter string? '(1 "a" 2 "b"))              ; => ("a" "b")
```

### `apply`

Apply a function to a list of arguments.

#### Parameters

- `function` - Function to call
- `args` - List of arguments to pass to the function

#### Returns

Result of calling `function` with the elements of `args` as arguments.

#### Examples

```lisp
(apply + '(1 2 3 4))        ; => 10
(apply list '(a b c))       ; => (a b c)
(apply max '(3 1 4 1 5))    ; => 5

;; Useful for calling functions with dynamic argument lists
(define args '(1 2 3))
(apply + args)              ; => 6
```

---

## Net

TCP and TLS connections (the `net` module). Granted by the host with
`lisp_register_net(L, policy)`; the `ditty` CLI grants it by default.
The host policy `LISP_NET_PUBLIC_ONLY` refuses private and loopback
addresses on every connect; scripts can tighten but never relax it.

Connections are generic handles (`LISP_HANDLE`). A closed connection signals
`network-error` with `error-data` `:closed`; network failures signal
`network-error` whose `error-data` is a kind keyword (`:dns`, `:socket`,
`:tls`, `:timeout`, `:closed`, `:cancelled`, `:protocol`, ...).

A connection is born dialing, becomes connected (through a TLS handshake when
asked for), or becomes terminal: a failed or cancelled connect leaves a
tombstone handle whose every operation signals the latched error until
`net:close` (or the garbage collector) frees it. `net:wait` accepts a
connecting connection and steps it without blocking.

Certificate verification is always on. `:ca` takes PEM text in memory, never a
file path, so granting `net` does not grant file reads. Name resolution is
synchronous in `net:connect` (one lookup per uncached name); everything after
it can be stepped.

### `net:connect`

Open a TCP connection, optionally upgrading it to TLS.

#### Parameters

- `host` - Host name or literal address (string).
- `port` - TCP port (integer, 1–65535).
- `:tls` (optional) - When truthy, perform a TLS handshake after connecting.
- `:server-name` (optional) - Name used for SNI and certificate verification
  (default: `host`).
- `:ca` (optional) - Extra trust anchors as PEM text (string).
- `:public-only` (optional) - When truthy, refuse private and loopback
  addresses. A host grant with `LISP_NET_PUBLIC_ONLY` enforces this
  regardless of the value passed here.
- `:timeout` (optional) - Millisecond budget for the dial and TLS handshake
  (default 30000). Without `:async`, `0` gives the connect one step's chance.
  With `:async #t`, `0` disables the self-timeout: the handle keeps
  connecting until it connects, fails or is cancelled (each address still
  gets the default 750 ms attempt budget so a dead one is abandoned).
- `:async` (optional) - When truthy, return the handle immediately after name
  resolution instead of driving the connect to completion. The handle starts
  in the connecting state (`net:connecting?` is `#t`) and is waitable: park
  it in `net:wait` and step it with `net:step` (or with any operation;
  `net:read` with `:timeout 0` also steps, but may consume a byte when that
  step completes the dial). A failed or timed-out connect is latched on the
  handle instead of being signalled from `net:connect`; the first operation
  signals it.

Every operation that needs a connection (`net:read`, `net:read-line`,
`net:write`, `net:start-tls`) finishes a pending connect within its own
`:timeout` budget, exactly as if it had called `net:connect` itself. With
`:timeout 0` such an operation takes one step: `net:read` and `net:read-line`
return `timeout`, while `net:write` and `net:start-tls` signal `:timeout` and
close the handle. `net:write-step` takes one non-blocking connect step and
returns `:pending` while the dial or handshake is still in flight (or signals
`:timeout` and closes when its deadline is already due).

#### Returns

A net connection handle (connect still pending when `:async` is truthy).

#### Errors

Signals `network-error` with `error-data` `:dns` (name resolution), `:socket`
(refused or non-public address), `:tls` (TLS unavailable, configuration or
handshake failure), or `:timeout`. With `:async #t` only name resolution and
configuration errors are signalled here; dial and handshake failures, and
cancellation, are reported by later operations as `:socket`, `:tls`,
`:timeout`, `:closed` or `:cancelled`.

#### Examples

```lisp
(define c (net:connect "irc.libera.chat" 6697 :tls #t))
(define s (net:connect "127.0.0.1" 8080 :timeout 2000))

;; Non-blocking connect in a cooperative loop
(define a (net:connect "example.com" 443 :tls #t :async #t))
(let loop ()
  (when (net:connecting? a)
    (net:wait (list a) 100)
    (net:step a)                     ; one non-consuming step
    (loop)))
(net:read a :timeout 0)              ; now reads (or signals the latched error)
```

### `net:write`

Write all bytes of a string or bytevector to a connection.

#### Parameters

- `connection` - Net connection handle.
- `data` - String or bytevector.
- `:timeout` (optional) - Milliseconds for the whole call (default 30000).

#### Returns

The number of bytes written (integer).

#### Errors

Signals `network-error` on failure. A write that times out closes the
connection (a partial TLS write cannot be abandoned safely) and signals
`error-data` `:timeout`. On a still-connecting handle the write drives the
connect within its own `:timeout` first; `:timeout 0` therefore signals
`:timeout` and closes the handle.

`net:write` remains a blocking call even inside an async fiber: it can wait
for the send window until its `:timeout` expires. `:timeout 0` is destructive
(it closes the handle when the bytes do not all fit in one attempt) and cannot
be used as a non-blocking step; use `net:write-step` (or the
`async-io:net-write` wrapper) for cooperative writes. While a cooperative
write is pending on the connection, `net:write` signals `program-error`
`"net:write: a write is already pending on this connection"`. Internally it
shares the `net:write-step` advance; its observable contract (values, errors,
close points, interrupts) is unchanged.

#### Examples

```lisp
(net:write c "NICK x\r\n")
(net:write c #u8(1 2 0 255))
```

### `net:write-step`

Start or advance a cooperative, non-blocking write.

#### Parameters

- `connection` - Net connection handle.
- `data` - String or bytevector (start form only).
- `:timeout` (optional, start form only) - Milliseconds for the whole write
  (default 30000).

`(net:write-step CONNECTION DATA [:timeout MS])` starts a write and
`(net:write-step CONNECTION)` continues the pending write. Starting a write
copies the bytes into the connection, so the original string or bytevector
may be collected while the write is pending. Empty data returns `0`
immediately without creating pending state.

#### Returns

The number of bytes written (integer) once the whole buffer has been accepted,
or `:pending` when the socket would block or the connection is still
connecting. The step never waits and never spins; the connection's deadline
and socket writability wake `net:wait`/`await` between steps.

#### Errors

Validation uses `net:write`'s arguments and error messages (closed handle
`:closed`, bad data type, bad options/`:timeout`). Starting a write while one
is already pending signals `program-error` `"net:write: a write is already
pending on this connection"`; continuing without a pending write on an open
connection signals `program-error` `"net:write-step: no write is pending"`.
A terminal connection signals its latched error and stays open as a tombstone.

A write error closes the connection and signals `network-error` with the
transport's kind/message; a timeout closes the connection and signals
`network-error` `:timeout` `"net:write timed out after N ms; connection
closed"`; a pending interrupt closes the connection and signals
`interrupt-error`. While a cooperative write is pending, `net:read`,
`net:read-line`, `net:start-tls`, blocking `net:write` and another
`net:write-step` start are refused with `program-error`; `net:close`,
`net:cancel`, `net:step` and predicates remain allowed.

#### Examples

```lisp
(define r (net:write-step c "GET / HTTP/1.0\r\n\r\n"))
(let loop ()
  (when (eq? r :pending)
    (net:wait (list c) 100)
    (set! r (net:write-step c))
    (loop)))
r                                     ; => bytes written
```

### `net:read`

Read up to `:max` bytes from a connection.

#### Parameters

- `connection` - Net connection handle.
- `:max` (optional) - Most bytes returned (default 65536).
- `:timeout` (optional) - Milliseconds for the whole call (default 30000; 0
  polls without waiting).

#### Returns

A bytevector of 1–`:max` bytes, the symbol `timeout` when no data arrived
before the timeout, or `nil` at end of file. On a still-connecting handle the
read drives the connect within its `:timeout` first, so `:timeout 0` returns
`timeout` until the connection is established. While a cooperative write is
pending (`net:write-step`), `net:read` signals `program-error`
`"net:read: a write is pending on this connection"`.

#### Examples

```lisp
(net:read c :max 4096 :timeout 0)
```

### `net:wait`

Wait until at least one waitable handle is ready, or a timeout expires.

#### Parameters

- `handles` - List of handles: net connections, HTTP streams and HTTP request
  handles (`http:request :async #t`).
- `timeout-ms` (optional) - Maximum wait in milliseconds (integer ≥ 0), or
  `nil` / omitted to wait forever. `0` polls without waiting.

#### Returns

A list of the ready handles, in the order they appeared in `handles`, or
`nil` when the timeout expires first. A connection is ready when it has
buffered data, already-decrypted TLS plaintext (`ditty_tls_pending()`), end of
file, a readable socket, a failed or cancelled terminal state, or when a
pending connect needs stepping (its dial socket wants the connection or its
budget is due). While a cooperative write is pending (`net:write-step`) the
connection is ready when its socket is writable or its write deadline is due;
buffered read data and EOF do not make it ready. An HTTP stream is ready when
it has a body chunk, has finished, needs its next step, or its request
deadline is due. An HTTP request handle is ready when it has finished or needs
its next step (`http:step` advances it), or its request deadline is due.

Readiness means "call an operation to step this handle", not "connected":
`net:wait` itself never steps a connect, so a waking handle may still be
dialing or handshaking and needs one more step to advance.

#### Errors

Signals `type-error` for a non-list or a value that is not a waitable handle.
A closed handle signals `network-error` with `error-data` `:closed`. An
interpreter interrupt raises an error and clears the interrupt flag.

#### Examples

```lisp
(define ready (net:wait (list c1 c2) 5000))
(if (null? ready) "idle" (net:read-line (car ready)))
```

### `net:step`

Advance an asynchronous connection (dial or TLS handshake) by one
non-blocking step.

#### Parameters

- `connection` - Net connection handle.

#### Returns

`:connected` when the connection is ready for data, or `:connecting` when
the dial or handshake is still in progress. A connected handle returns
`:connected` as a no-op.

#### Errors

Signals `type-error` for a non-connection, and `network-error` `:closed` for
a closed handle. A failed or cancelled terminal handle signals its latched
`network-error` (`:socket`, `:tls`, `:timeout`, `:closed`, `:cancelled`, ...)
without changing state; the handle stays open as a tombstone until
`net:close` (or the garbage collector) frees it, exactly as for
`net:connect :async #t`.

#### Behaviour

`net:step` never blocks, never reads or writes user data and never clears or
overwrites the first latched outcome. It is the non-consuming step for
cooperative loops and `async-io` wrappers: `net:read` with `:timeout 0` is
not a substitute because a step that completes the dial may also read and
return bytes. When a handle is connecting, `net:wait` wakes on its socket or
deadline; call `net:step` after each wakeup.

#### Examples

```lisp
(define a (net:connect "example.com" 443 :tls #t :async #t))
(let loop ()
  (case (net:step a)
    (:connected (net:write a "GET / HTTP/1.0\r\n\r\n"))
    (:connecting (net:wait (list a) 100) (loop))))
```

### `net:read-line`

Read one line from a connection.

#### Parameters

- `connection` - Net connection handle.
- `:timeout` (optional) - Milliseconds for the whole call (default 30000; 0
  polls without waiting).

#### Returns

A string with the trailing CR/LF stripped, the symbol `timeout` when no
complete line arrived before the timeout (a partial line is kept for the next
call), or `nil` at end of file. Lines are decoded lossily (invalid UTF-8 and
NUL become U+FFFD) and capped at 64 KiB; a longer line closes the connection
and signals `network-error` `:protocol`.

Do not mix `net:read-line` with `net:read` on the same connection: after a
timeout the partial line is held for the next `read-line` call, and a
`net:read` in between takes only the socket bytes that follow it. While a
cooperative write is pending (`net:write-step`), `net:read-line` signals
`program-error` `"net:read-line: a write is pending on this connection"`.

#### Examples

```lisp
(net:read-line c)
```

### `net:start-tls`

Upgrade an already-connected plain connection to TLS.

#### Parameters

- `connection` - Net connection handle.
- `:server-name` (optional) - Name used for SNI and verification (default: the
  connection's host or `:server-name` from `net:connect`).
- `:ca` (optional) - Extra trust anchors as PEM text.
- `:timeout` (optional) - Milliseconds for the whole call (default 30000).
- `:async` (optional) - When truthy, start the handshake and return the
  handle immediately; it stays connecting (`net:connecting?`) until a later
  operation steps it to connected. `:timeout 0` then disables the handshake
  self-timeout. The plaintext guards are still checked before returning.

#### Returns

The connection handle (now TLS, or handshaking with `:async #t`).

#### Errors

Signals `network-error` `:protocol` if plaintext data is still buffered in the
connection or pending on the socket (STARTTLS injection guard), `:protocol` if
the connection is already TLS, `:tls` on backend/configuration/handshake
failure, `:closed` or `:timeout` on transport failure. A failed handshake
closes the handle: a started handshake may have put bytes on the wire. While a
cooperative write is pending (`net:write-step`), `net:start-tls` signals
`program-error` `"net:start-tls: a write is pending on this connection"`.

#### Examples

```lisp
(net:start-tls c)
(net:start-tls c :server-name "mail.example" :ca ca-pem-text)

;; Non-blocking upgrade
(net:start-tls c :async #t)
(net:wait (list c) 1000)
(net:read-line c :timeout 0)
```

### `net:close`

Close a net connection. Idempotent. An in-flight connect, handshake or
pending cooperative write is aborted and its pending write buffer freed; the
handle is freed immediately and later operations signal `network-error`
`:closed`. Use `net:cancel` instead when someone may be parked on the handle
in `net:wait` and needs to observe the cancellation.

#### Parameters

- `connection` - Net connection handle.

#### Returns

`nil`.

#### Examples

```lisp
(net:close c)
```

### `net:connecting?`

Test whether a connection is still dialing or handshaking.

#### Parameters

- `connection` - Net connection handle.

#### Returns

`#t` while the handle is connecting (an `:async` connect or `:async`
`net:start-tls` that has not finished), `#f` once it is connected, failed,
cancelled or closed. It performs no I/O and never signals a network error.

#### Errors

Signals `type-error` for a value that is not a net connection handle.

#### Examples

```lisp
(net:connecting? (net:connect "example.com" 443 :async #t))  ; => #t
```

### `net:cancel`

Abort a connection without closing it.

#### Parameters

- `connection` - Net connection handle.

#### Behaviour

Whatever the handle is doing is aborted and `:cancelled` is latched: an
in-flight dial, TLS handshake or pending cooperative write is abandoned, or a
connected socket is closed. The handle stays open, terminal and ready, so a
waiter parked on it in `net:wait` wakes; every operation on it (`net:read`,
`net:read-line`, `net:write`, `net:write-step`, `net:start-tls`) signals
`network-error` `:cancelled`; `net:close` frees it.

Cancelling an already terminal handle (failed or cancelled) is a no-op: the
first latched outcome is kept.

#### Returns

`nil`.

#### Errors

Signals `type-error` for a non-connection and `network-error` `:closed` for a
closed handle.

#### Examples

```lisp
(net:cancel c)
(condition-case e (net:read c)
  (network-error (error-data e)))   ; => :cancelled
(net:close c)
```

### `net:connection?`

Test whether a value is a net connection handle.

#### Parameters

- `value` - Any value.

#### Returns

`#t` when `value` is a net connection handle, `#f` otherwise. A closed
handle is still a net connection handle; `net:connecting?` and the operations
report its state.

#### Examples

```lisp
(net:connection? c)    ; => #t
(net:connection? 42)   ; => nil
```

### `net:tls-backend`

Report the compiled TLS backend.

#### Returns

`"mbedtls"`, or `nil` when built with `--with-tls=none`.

#### Examples

```lisp
(net:tls-backend)      ; => "mbedtls"
```

---

## OS (os module)

Environment variables and sleeping. Granted by the host with
`lisp_register_os(L)`; the `ditty` CLI grants it by default.

### `os:getenv`

Read an environment variable.

#### Parameters

- `name` - Environment variable name (string)

#### Returns

String value of the variable, or nil if not set.

#### Examples

```lisp
(os:getenv "HOME")            ; => "/home/alice"
(os:getenv "NONEXISTENT")     ; => nil
(os:getenv "PATH")            ; => "/usr/bin:/bin:..."
```

### `os:sleep`

Suspend execution for the given number of milliseconds.

#### Parameters

- `milliseconds` - Non-negative integer duration

#### Returns

`#t`

#### Examples

```lisp
(os:sleep 100)                  ; pause for 100ms
(let ((start (current-time-ms)))
  (os:sleep 50)
  (- (current-time-ms) start)) ; => ~50
```

#### Errors

Returns an error if the argument is not an integer or is negative.

---

## Packages

Package namespaces and library management.

A package owns its bindings. Unqualified names resolve in this order: local
variables, the package where the code was written (stored on each closure and
macro), packages used with `use-package`, then `core`. Names are private
unless exported: `pkg:name` reaches exported bindings and `pkg::name` reaches
any binding in `pkg`. The `core` package and host modules are sealed — scripts
cannot `define` or `set!` in them, even after `in-package`.

`use-package` records a package in the current package's use list (it does not
copy bindings) and signals `package-error` if an exported name conflicts with
an own binding or another used package. Host modules are granted by the host;
`require` succeeds for them only when granted and does not import them
automatically.

### `in-package`

Create or switch the current package. Definitions made at top level belong to
this package. Switching to a sealed package (`core` or a host module) is
allowed, but `define` and `set!` in it signal `package-error`.

#### Parameters

- `name` - Package name (symbol). Strings also accepted for convenience.

#### Returns

The package name as a symbol.

#### Examples

```lisp
(in-package 'math)
(in-package 'user)
```

### `current-package`

Return the current package name as a symbol.

#### Examples

```lisp
(current-package) ; => user
```

### `package-symbols`

Return an alist of the named package's own bindings (private and exported).

#### Parameters

- `name` - Package name (symbol). Strings also accepted for convenience.

#### Returns

An alist of `(symbol . value)` pairs.

#### Examples

```lisp
(package-symbols 'user) ; => ((x . 42) ...)
```

### `list-packages`

Return a list of distinct package names as symbols.

#### Examples

```lisp
(list-packages) ; => (core user)
```

### `provide`

Register a feature as loaded by adding it to `*features*`.

Calling `provide` multiple times with the same feature is idempotent —
the feature is only added once.

#### Parameters

- `feature` - Feature name (symbol). Strings also accepted.

#### Returns

The feature symbol.

#### Examples

```lisp
(provide 'mylib)
(provide "mylib") ; string also accepted
```

### `require`

Load a library if it has not already been loaded.

Checks if the feature is already in `*features*`. If so, returns immediately.
Host modules granted by the host (for example `fs`, `os`, `tty`, `dns`,
`net`, `http`) succeed here only when granted, without loading a file; an
ungranted one signals `package-error` ("module 'fs' is not granted by the
host"), even if a file of the same name sits on the load path.
Otherwise, searches the host-owned load path for the library file, loads it
(which should call `provide`), and verifies the feature was provided.

Granted modules are not imported automatically: call their exports with a
qualified name (`net:connect`) or `(use-package 'net)` for unqualified access.

#### Load Path Search Order

`require` searches only the host-owned load path, mirrored in the root
binding of `*load-path*`: a list of directory strings searched in order
(first match wins). Library names must be bare — no path separators, and not
ending in `..` (an interior `..` is an ordinary name). There is no
working-directory or environment-variable fallback: a core-only interpreter
with an empty load path reaches no file.

The host sets the path with `lisp_set_load_path`. The `ditty` CLI derives it
at startup from, in order:

1. Directories in `DITTY_LISP_PATH` (colon-separated on Unix, semicolon on Windows)
2. `$XDG_DATA_HOME/ditty/lisp/` (default: `~/.local/share/ditty/lisp/`)
3. Each dir in `$XDG_DATA_DIRS/ditty/lisp/` (default: `/usr/local/share:/usr/share`)

On Windows: `%APPDATA%\ditty\lisp\` (user) and exe-relative `..\share\ditty\lisp\` (system).

The CLI then prepends the entry script's directory (so a self-contained app
can `require` libraries sitting next to it, regardless of the current
working directory). Only the first file's directory is added when multiple
files are given on the command line.

For each directory, `require` tries `<dir>/<name>.lisp` then
`<dir>/<name>/<name>.lisp`.

Lisp code cannot `set!` `*load-path*` (it signals `program-error`);
`fs:add-load-path` prepends a directory and takes effect on the next
`require` call.

#### Parameters

- `feature` - Feature name (symbol). Strings also accepted.

#### Returns

The feature symbol on success.

#### Errors

- If the library file cannot be found.
- If the file loads but does not call `(provide 'feature)` for the expected feature.

#### Examples

```lisp
(require 'mylib)
(require "mylib") ; string also accepted
```

#### Notes

`require` saves and restores `*package*`, so a library's `in-package` does not
leak to the caller. Transitive dependencies work naturally: if `mylib` calls
`(require 'utils)` at its top, loading `mylib` automatically pulls in `utils`.

### `provided?`

Check if a feature has been provided (is in `*features*`).

#### Parameters

- `feature` - Feature name (symbol). Strings also accepted.

#### Returns

`#t` if the feature is loaded, `nil` otherwise.

#### Examples

```lisp
(provided? 'mylib) ; => #t if (provide 'mylib) or (require 'mylib) was called
(provided? 'nonexistent) ; => nil
```

### `export`

Mark symbols as exported from the current package.

Exported symbols are the public API of a package; reachable from other
packages as `pkg:name` and imported by `use-package`. Non-exported names are
private: they require `pkg::name` qualified access and are not imported.

Names are private unless exported. `export` signals `package-error` in a
sealed package.

#### Parameters

- `symbol` ... - One or more quoted symbols to export.

#### Returns

`#t` on success.

#### Examples

```lisp
(in-package 'mylib)
(export 'greet 'farewell)
(defun greet (name) (concat "Hello, " name))
(defun farewell (name) (concat "Goodbye, " name))
(defun internal-helper () "secret") ; not exported
(provide 'mylib)
```

### `package-exports`

Return the list of exported symbols for a package.

#### Parameters

- `name` - Package name (symbol). Strings also accepted.

#### Returns

A list of exported symbols, or `nil` if no explicit exports were set.

#### Examples

```lisp
(package-exports 'mylib) ; => (greet farewell)
(package-exports 'core) ; => nil (no explicit exports)
```

#### Notes

Returns `nil` when no `export` has been called for the package. In this case,
`use-package` treats all bindings as exported (Emacs Lisp convention).

### `use-package`

Add a package to the current package's use list.

After `use-package`, the source package's exported symbols resolve unqualified
in the current package (after its own bindings and before `core`). Bindings
are resolved live, not copied. Non-exported names remain accessible only via
`pkg::name`.

#### Parameters

- `name` - Package name (symbol). Strings also accepted.

#### Returns

`#t` on success. Using the same package twice is idempotent.

#### Errors

- `package-error` if the named package does not exist.
- `package-error` if an exported name conflicts with an own binding or an
  already-used package's export.
- `package-error` in a sealed current package.

#### Examples

```lisp
(require 'mylib)
(use-package 'mylib)
(greet "World") ; now accessible unqualified
(mylib::internal-helper) ; private names still need pkg::name
```

### `*features*`

A list of loaded feature symbols. Updated by `provide` and checked by `require`.
Initially `nil`.

```lisp
*features* ; => (mylib utils lisp-fmt)
```

### `*load-path*`

A list of directory strings that `require` searches (in order) for libraries.
Owned by the host: `lisp_set_load_path` sets it (the CLI derives it from the
entry script's directory, `DITTY_LISP_PATH` and XDG data directories at
startup). In embedded use it starts as `nil` and `require` finds nothing
until the host sets a path. Lisp can read it, but `set!` on the root binding
signals `program-error`; use `fs:add-load-path` to prepend a directory:

```lisp
(fs:add-load-path "/path/to/plugins")
(require 'my-plugin) ; now searches /path/to/plugins first
```

```lisp
*load-path* ; => ("/abs/path/to/script-dir" "/home/me/.local/share/ditty/lisp" "/usr/local/share/ditty/lisp" ...)
```

### `*command-line-args*`

A list of command-line arguments passed to the script after the `--` separator.
Only defined when `--` is present on the command line; use `(bound? '*command-line-args*)` to check.

```lisp
; Run: ditty script.lisp -- arg1 arg2 arg3
(if (bound? '*command-line-args*)
    (format #t "Args: ~A~%" *command-line-args*)
    (format #t "No arguments~%"))

; Iterate over arguments
(when (bound? '*command-line-args*)
  (do ((args *command-line-args* (cdr args)))
    ((null? args))
    (format #t "Arg: ~A~%" (car args))))
```

Arguments are strings in the order they appeared. Files before `--` are executed; arguments after `--` are passed to the last script.

### Package Aliases

The following aliases are defined in the standard library for tab-completion discoverability. They resolve to the same function via `defalias`.

- `package-set` - Alias for `in-package`
- `package-current` - Alias for `current-package`
- `package-list` - Alias for `list-packages`

---

## Printing

Output goes to stdout by default; an embedding host can redirect it with
`lisp_set_output(L, fn, data)` and pair it with a flush callback via
`lisp_set_output_flush(L, fn, data)`. The sink applies to `princ`, `prin1`,
`print`, `format` with a `#t` destination, `terpri`, and `flush-output`.

Output functions (Common Lisp style).

### `princ`

Print object in human-readable form (without quotes on strings).

#### Parameters

- `object` - Any object to print

#### Returns

The object that was printed.

#### Examples

```lisp
;; User-facing messages
(princ "Hello, world!")    ; Prints: Hello, world! (no quotes)
(princ "Line 1\nLine 2")   ; Prints: Line 1 (actual newline)
                           ;         Line 2

;; Escape sequences are interpreted
(princ "Tab:\there")       ; Prints: Tab:  here (actual tab)

;; Numbers and lists look natural
(princ 42)                   ; Prints: 42
(princ '(1 2 3))             ; Prints: (1 2 3)
```

#### Notes

Output goes to stdout. Strings print without surrounding quotes.

Designed for producing human-readable output. The "c" in `princ` stands for
"character" — the function outputs characters as they would appear to a reader,
without escape sequences or quoting. Use this for messages, labels, and any
output intended for people to read directly. Contrast with `prin1`, which
outputs in a form that can be read back by the Lisp reader.

### `prin1`

Print object in readable representation (with quotes on strings).

#### Parameters

- `object` - Any object to print

#### Returns

The object that was printed.

#### Examples

```lisp
;; Machine-readable output - can be read back
(prin1 "Hello, world!")    ; Prints: "Hello, world!" (with quotes)
(prin1 "Line 1\nLine 2")   ; Prints: "Line 1\nLine 2" (escape preserved)

;; Escape sequences are preserved, not interpreted
(prin1 "Tab:\there")       ; Prints: "Tab:\there" (literal backslash-t)

;; Numbers and lists in readable form
(prin1 42)                   ; Prints: 42
(prin1 '(1 2 3))             ; Prints: (1 2 3)

;; Contrast with princ: escape sequences
(princ "a\nb")              ; Prints: a (newline) b
(prin1 "a\nb")              ; Prints: "a\nb" (literal string)
```

#### Notes

Output goes to stdout. Strings print with surrounding quotes.

Designed for producing machine-readable output. The output format is suitable
for reading back by the Lisp reader — strings are quoted, special characters
are escaped. The "1" in `prin1` indicates it uses the same format as the Lisp
reader's level 1 syntax. Use this when you need to serialize data that can be
read back later, or when you want to display the literal representation of an
object. Contrast with `princ`, which produces human-readable output without
quoting.

### `print`

Print object like prin1 but preceded by a newline and followed by a space.

#### Parameters

- `object` - Any object to print

#### Returns

The object that was printed.

#### Examples

```lisp
;; Interactive debugging - each value on its own line
(do ((i 1 (+ i 1)))
    ((> i 3))
  (print i))
;; Prints:
;;
;; 1
;;
;; 2
;;
;; 3

;; The space after makes output separation clear in REPL
;; When REPL prints the return value, it doesn't run together
```

#### Notes

Output goes to stdout. Outputs a newline before and a space after the object
(Common Lisp spec).

Designed for interactive use and debugging. The newline before ensures each
printed value starts on a fresh line, preventing output from running together.
The space after separates the value from subsequent output on the same line
(such as the REPL's prompt or return value). This convention makes it easy to
chain multiple `print` calls and see each value clearly separated. The output
format is the same as `prin1` (machine-readable with quoting).

### `format`

Formatted output with directives (Common Lisp style).

#### Parameters

- `destination` - `nil` (return string) or `#t` (print to stdout)
- `format-string` - Format string with directives
- `args...` - Arguments to format

#### Returns

Formatted string if `destination` is `nil`, otherwise `nil`.

#### Format Directives

A directive is `~`, an optional field width, an optional `,PRECISION` (for
`~F`), and a directive letter. The letter is case-insensitive; widths pad on
the left with spaces.

| Directive    | Meaning                                                                                                       |
| ------------ | ------------------------------------------------------------------------------------------------------------- |
| `~A` or `~a` | Aesthetic (princ-style, no quotes on strings)                                                                 |
| `~S` or `~s` | S-expression (prin1-style, with quotes)                                                                       |
| `~D` or `~d` | Decimal integer. Signals `type-error` for a non-integer.                                                      |
| `~X` or `~x` | Uppercase hexadecimal integer; negative values keep a leading `-`. Signals `type-error` for a non-integer.    |
| `~F` or `~f` | Real number. Plain `~F` prints like `~A`; `~W,DF` prints fixed-point with `D` digits after the decimal point. |
| `~%`         | Newline                                                                                                       |
| `~~`         | Literal tilde (~)                                                                                             |

Directives consume arguments in order; argument reordering (such as `~n$`) is
not supported. Unknown directives are copied literally.

#### Examples

```lisp
(format nil "Hello, ~A!" "World")      ; => "Hello, World!"
(format nil "~A + ~A = ~A" 2 3 5)      ; => "2 + 3 = 5"
(format nil "String: ~S" "test")       ; => "String: \"test\""
(format nil "Line 1~%Line 2")          ; => "Line 1\nLine 2"
(format nil "~D" 42)                   ; => "42"
(format nil "~6D" 42)                  ; => "    42"
(format nil "~X" 255)                  ; => "FF"
(format nil "~6,2F" 1.5)               ; => "  1.50"
(format nil "~,2F" 1.5)                ; => "1.50"
(format nil "~6A" "hi")                ; => "    hi"
(format #t "Hello!~%")                 ; Prints: Hello! then newline
                                       ; => nil
```

### `terpri`

Print newline (terminate print).

#### Returns

`nil`

#### Examples

```lisp
(princ "Hello")
(terpri)                ; Prints newline
(princ "World")
```

#### Notes

Useful for adding newlines between output.

### `flush-output`

Flush buffered output.

#### Parameters

- `port` (optional) - A file stream or string port to flush. When omitted or
  `nil`, flush the interpreter's output sink (stdout unless redirected by the
  host). String ports are memory-backed, so flushing one is a no-op.

#### Returns

`nil`.

#### Errors

Signals `stream-error` for a closed or unwritable file stream, and
`type-error` for anything other than a file stream, string port, or `nil`.

#### Examples

```lisp
(princ "working...")
(flush-output)                 ; push it out without a newline
(flush-output out-file)        ; flush one file stream
```

#### See Also

- `princ` - Write an object through the output sink
- `write-string` - Write to a file stream

---

## Regular Expressions

PCRE2-based regular expression matching and replacement.

Patterns may be supplied as strings or as compiled regex objects produced by
`regex-compile`. Reuse a compiled regex when matching the same pattern many
times to avoid recompilation overhead.

### `regex-compile`

Compile a PCRE2 pattern into a reusable regex object.

#### Parameters

- `pattern` - PCRE2 regular expression pattern (string)

#### Returns

A compiled regex object usable in any regex operation. Pattern errors are
reported here rather than at match time.

#### Examples

```lisp
(define digits (regex-compile "\\d+"))
(regex-match? digits "abc123")     ; => #t
(regex-find digits "x42y99")       ; => "42"
(regex-find-all digits "a1b22c3")  ; => ("1" "22" "3")
```

#### See Also

- `regex?` - Test if a value is a compiled regex
- `regex-valid?` - Test if a pattern compiles

### `regex?`

Test if a value is a compiled regex object.

#### Parameters

- `value` - Any value

#### Returns

`#t` if `value` was produced by `regex-compile`, `nil` otherwise. Pattern
strings are _not_ regex objects.

#### Examples

```lisp
(define digits (regex-compile "\\d+"))
(regex? digits)                  ; => #t
(regex? "\\d+")                  ; => nil (pattern string, not compiled regex)
(regex? 42)                      ; => nil
```

#### See Also

- `regex-compile` - Compile a pattern string into a regex object
- `regex-valid?` - Test if a pattern compiles

### `regex-match?`

Test if regex pattern matches string.

#### Parameters

- `pattern` - PCRE2 regular expression pattern (string or compiled regex)
- `string` - String to match against

#### Returns

`#t` if pattern matches anywhere in string, `nil` otherwise.

#### Examples

```lisp
(regex-match? "[0-9]+" "abc123")      ; => #t
(regex-match? "^[0-9]+$" "abc123")    ; => nil (not all digits)
(regex-match? "hello" "hello world")  ; => #t
```

#### See Also

- `regex-find` - Return the matched text
- `regex-find-all` - Find all matches
- `string-match?` - Wildcard pattern matching

### `regex-find`

Find first regex match in string.

#### Parameters

- `pattern` - PCRE2 regular expression pattern (string or compiled regex)
- `string` - String to search

#### Returns

First matching substring, or `nil` if no match found.

#### Examples

```lisp
(regex-find "[0-9]+" "abc123def456")  ; => "123"
(regex-find "\\d+" "no digits")       ; => nil
(regex-find "h.llo" "hello world")    ; => "hello"
```

#### See Also

- `regex-match?` - Test if pattern matches
- `regex-find-all` - Find all matches
- `regex-extract` - Extract capture groups

### `regex-find-all`

Find all regex matches in string.

#### Parameters

- `pattern` - PCRE2 regular expression pattern (string or compiled regex)
- `string` - String to search

#### Returns

List of all matching substrings (in order), or empty list if no matches.

#### Examples

```lisp
(regex-find-all "[0-9]+" "a1b22c333")  ; => ("1" "22" "333")
(regex-find-all "\\w+" "hello world")  ; => ("hello" "world")
(regex-find-all "x" "no match")        ; => ()
```

#### See Also

- `regex-find` - Find first match only
- `regex-split` - Split string by pattern

### `regex-extract`

Extract capture groups from regex match.

#### Parameters

- `pattern` - PCRE2 regular expression with capture groups `(...)`
- `string` - String to match against

#### Returns

List of captured substrings (excluding group 0), or `nil` if no match.

#### Examples

```lisp
(regex-extract "(\\d+)-(\\d+)" "12-34")     ; => ("12" "34")
(regex-extract "(\\w+)@(\\w+)" "user@host")  ; => ("user" "host")
(regex-extract "(no)(match)" "text")       ; => nil
```

#### Notes

Only returns capture groups (not the full match). Use parentheses `()` in pattern to define groups.

### `regex-replace`

Replace all regex matches in string.

#### Parameters

- `pattern` - PCRE2 regular expression pattern (string or compiled regex)
- `string` - String to search and replace in
- `replacement` - Replacement string (can use `$1`, `$2` for captures)

#### Returns

New string with all matches replaced.

#### Examples

```lisp
(regex-replace "[0-9]+" "a1b2c3" "X")        ; => "aXbXcX"
(regex-replace "(\\w+)" "hello" "[$1]")     ; => "[hello]"
(regex-replace "\\s+" "a  b  c" " ")        ; => "a b c"
```

#### Notes

Always replaces ALL occurrences. Use `$1`, `$2`, etc. to reference capture groups.

#### See Also

- `regex-replace-all` - Alias for this function
- `string-replace` - Literal string replacement (no regex)

### `regex-replace-all`

Replace all regex matches in string. Alias for `regex-replace`.

#### Parameters

- `pattern` - PCRE2 regular expression pattern (string or compiled regex)
- `string` - String to search and replace in
- `replacement` - Replacement string (can use `$1`, `$2` for captures)

#### Returns

New string with all matches replaced.

#### Examples

```lisp
(regex-replace-all "[0-9]+" "a1b2c3" "X")  ; => "aXbXcX"
```

#### See Also

- `regex-replace` - Same function
- `string-replace` - Literal string replacement (no regex)

### `regex-split`

Split string by regex pattern.

#### Parameters

- `pattern` - PCRE2 regular expression pattern (string or compiled regex)
- `string` - String to split

#### Returns

List of substrings split by pattern matches.

#### Examples

```lisp
(regex-split "[,;]" "a,b;c")        ; => ("a" "b" "c")
(regex-split "\\s+" "a  b   c")    ; => ("a" "b" "c")
(regex-split "\\d+" "a1b2c")       ; => ("a" "b" "c")
```

#### See Also

- `split` - Split by literal string or wildcard
- `regex-find-all` - Find all matches (doesn't split)

### `regex-escape`

Escape special regex characters in string.

#### Parameters

- `string` - String to escape

#### Returns

New string with regex metacharacters escaped.

#### Examples

```lisp
(regex-escape "a.b")         ; => "a\\.b"
(regex-escape "$100")        ; => "\\$100"
(regex-escape "(test)")      ; => "\\(test\\)"
```

#### Notes

Escapes these characters: `. ^ $ * + ? ( ) [ ] { } | \`

#### Use Case

Use this when you need to match user input literally in a regex pattern.

### `regex-valid?`

Test if regex pattern is valid.

#### Parameters

- `pattern` - PCRE2 regular expression pattern (string or compiled regex)

#### Returns

`#t` if pattern compiles successfully, `nil` if invalid.

#### Examples

```lisp
(regex-valid? "[0-9]+")      ; => #t
(regex-valid? "[0-9")        ; => nil (unclosed bracket)
(regex-valid? "(?P<name>\\w+)")  ; => #t (named capture)
```

#### Use Case

Validate user-provided regex patterns before use.

---

## Special Forms

Core language forms that are evaluated specially rather than as function calls. Special forms control if and when their arguments are evaluated, unlike normal functions which evaluate all arguments first.

### `quote`

Prevent evaluation. Returns the literal datum without evaluating it.

Shorthand syntax: `'expr` is equivalent to `(quote expr)`.

#### Parameters

- `expr` - Any expression (returned unevaluated)

#### Examples

```lisp
(quote (1 2 3))    ; => (1 2 3)
'(1 2 3)           ; => (1 2 3) (shorthand)
'x                 ; => x (symbol, not evaluated)
```

### `quasiquote`

Quote with selective evaluation. Allows embedding evaluated values using `unquote` (`,`) and `unquote-splicing` (`,@`). Essential for writing macros.

Shorthand syntax: `` `expr`` is equivalent to `(quasiquote expr)`.

When a backquote is evaluated during a macro expansion, each symbol written literally in the template is renamed to a fresh alias that remembers where the template was written. Template names therefore resolve at the macro's definition while unquoted values resolve at the caller, so local variables of either side cannot accidentally capture the other. `quote` removes aliases. Use `gensym` for temporaries in code built without backquote.

#### Parameters

- `expr` - Template expression with unquote markers

#### Examples

```lisp
(define x 42)
`(1 ,x 3)              ; => (1 42 3)
`(result is ,(+ 10 20)) ; => (result is 30)

(define lst '(a b c))
`(1 ,@lst 4)           ; => (1 a b c 4)
`(,@lst ,@lst)         ; => (a b c a b c)
```

### `if`

Conditional evaluation. Evaluates `condition`; if truthy, evaluates and returns the `then` branch, otherwise evaluates and returns the `else` branch.

Only `nil` is falsy; all other values (including `0`, `""`, and `()`) are truthy.

#### Parameters

- `condition` - Test expression
- `then` - Expression to evaluate if condition is truthy
- `else` - Expression to evaluate if condition is falsy (optional, defaults to nil)

#### Examples

```lisp
(if (> 5 3) "yes" "no")  ; => "yes"
(if (< 5 3) "yes" "no")  ; => "no"
(if nil "truthy" "falsy") ; => "falsy"
(if 0 "truthy" "falsy")   ; => "truthy" (only nil is falsy)
(if "" "truthy" "falsy")  ; => "truthy" (empty strings are truthy)
```

### `define`

Define or update a variable in the current environment. The symbol name is not evaluated.

When the value is a lambda, the lambda is automatically named after the symbol.

A function shorthand is supported: `(define (name params...) body...)` is equivalent to `(define name (lambda (params...) body...))`. The body may begin with a docstring, exactly as in `lambda`. The shorthand works in every package, picking up the current `*package*` for the binding.

#### Parameters

- `name` - Symbol name (not evaluated), or a list `(name params...)` for the function shorthand
- `value` - Expression to evaluate and bind to the name (omitted in the function shorthand form)

#### Examples

```lisp
(define x 42)             ; => x
x                         ; => 42
(define y (+ x 8))        ; => y
y                         ; => 50
(define double (lambda (x) (* x 2)))
(function-name double)    ; => "double"

;; Function shorthand
(define (square x) (* x x))
(square 5)                ; => 25

(define (greet name) "Greet someone." (concat "Hello, " name))
(greet "world")           ; => "Hello, world"
(documentation 'greet)    ; => "Greet someone."

(define (answer) 42)      ; zero-arg function
(answer)                  ; => 42
```

### `set!`

Mutate an existing variable. The variable must already be defined in the current environment or an enclosing scope.

#### Parameters

- `name` - Symbol name (not evaluated)
- `value` - Expression to evaluate and assign to the name

#### Examples

```lisp
(define count 0)
(set! count 10)
count                     ; => 10

(define increment (lambda ()
  (set! count (+ count 1))
  count))
(increment)               ; => 11
(increment)               ; => 12
```

### `lambda`

Create an anonymous function (closure). Supports required, optional (`&optional`), and rest (`&rest`) parameters. The body has implicit `progn`: all expressions are evaluated, returning the last value with tail recursion optimization.

An optional docstring may be provided as the first body expression.

#### Parameters

- `params` - Parameter list with required, `&optional`, and `&rest` markers
  - Required parameters: `x`
  - Optional parameters with defaults: `&optional (y 10)` or `&optional y`. Optional defaults can reference earlier parameters.
  - Rest parameter: `&rest args`
- `body...` - Expressions evaluated sequentially; last value returned

#### Examples

```lisp
((lambda (x) (* x 2)) 5)                        ; => 10
((lambda (a b) (+ a b)) 3 4)                    ; => 7
((lambda (x) (+ x 1) (+ x 2) (* x 3)) 5)        ; => 15 (implicit progn)

((lambda (a &optional b) (list a b)) 1)         ; => (1 nil)
((lambda (a &optional b) (list a b)) 1 2)       ; => (1 2)
((lambda (x &optional (y 10)) (+ x y)) 3)       ; => 13
((lambda (x &optional (y 10)) (+ x y)) 3 4)     ; => 7
((lambda (a &optional (b (* a 2))) (+ a b)) 3)  ; => 9

((lambda (a &rest more) (list a more)) 1 2 3)   ; => (1 (2 3))
((lambda (&rest all) all) 1 2 3 4)              ; => (1 2 3 4)
((lambda (a &optional b &rest rest) (list a b rest)) 1 2 3 4)
; => (1 2 (3 4))

(define make-adder (lambda (x) (lambda (y) (+ x y))))
(define add5 (make-adder 5))
(add5 10)                                        ; => 15
```

#### See Also

- `define` - Bind a function to a name
- `apply` - Apply a function to a list of arguments

### `defmacro`

Define a macro that transforms code at evaluation time. Macros receive arguments unevaluated; the macro body produces an expansion which is then evaluated in the caller's context.

Symbols written literally in a backquote template are renamed per expansion, so they resolve in the macro's definition environment (a literal `define` in a template is private to the expansion). Write `,'name` to insert a plain caller-visible name on purpose, and `gensym` for temporaries in code built with `list`.

Supports rest parameters using dotted parameter list syntax.

A macro shorthand is supported: `(defmacro (name params...) body...)` is equivalent to `(defmacro name (params...) body...)`. The body may begin with a docstring.

#### Parameters

- `name` - Symbol name for the macro (not evaluated), or a list `(name params...)` for the macro shorthand
- `params` - Parameter list (arguments passed unevaluated)
- `body...` - Expressions producing the macro expansion

#### Examples

```lisp
(defmacro double (x) (list '+ x x))
(double 5)          ; => 10
(double (+ 2 3))    ; => 10

(defmacro when (condition body)
  (list 'if condition body nil))
(when #t 42)        ; => 42
(when #f 42)        ; => nil

(defmacro my-progn (first . rest)
  (cons 'progn (cons first rest)))

;; Macro shorthand
(defmacro (swap! a b) `(let ((tmp ,a)) (set! ,a ,b) (set! ,b tmp)))
```

### `let`

Create local variable bindings with parallel evaluation. All init expressions are evaluated before any variable is bound. Body has implicit `progn`.

A named `let` form binds a recursive function for looping. The name is followed by the same binding list and body. Tail calls back to the name are optimized.

#### Parameters

- `bindings` - List of `(name init-expr)` pairs
- `body...` - Expressions evaluated in the new scope; last value returned

#### Examples

```lisp
(let ((x 10) (y 20))
  (+ x y))                 ; => 30

(let ((a 1) (b 2))
  (* a b))                 ; => 2

(let loop ((i 0) (sum 0))
  (if (< i 5)
      (loop (+ i 1) (+ sum i))
      sum))                ; => 10
```

### `let*`

Create local variable bindings with sequential evaluation. Each binding can reference previous bindings in the same `let*` form. Body has implicit `progn`.

#### Parameters

- `bindings` - List of `(name init-expr)` pairs, evaluated in order
- `body...` - Expressions evaluated in the new scope; last value returned

#### Examples

```lisp
(let* ((x 5) (y (+ x 3))) y)      ; => 8

(let* ((a 10)
       (b (* a 2))
       (c (+ b 5)))
  c)                              ; => 25

(let ((x 5) (y (+ x 3))) y)      ; ERROR: x undefined in parallel let
```

### `progn`

Evaluate multiple expressions sequentially and return the last value.

#### Parameters

- `body...` - Zero or more expressions to evaluate in order

#### Examples

```lisp
(progn 1 2 3)                    ; => 3
(progn
  (define x 10)
  (define y 20)
  (+ x y))                       ; => 30
(progn)                          ; => nil
```

### `do`

Iteration loop with variable bindings, step expressions, and an exit condition.

#### Syntax

```lisp
(do ((var init step) ...)
    (test result-expr ...)
  body ...)
```

#### Parameters

- `bindings` - List of `(var init step)` triples; `step` is optional (variable stays constant if omitted)
- `test-clause` - `(test result-expr ...)` evaluated at loop start; when truthy, result expressions are evaluated as implicit `progn`
- `body...` - Evaluated each iteration for side effects when test is falsy

#### Examples

```lisp
(do ((i 0 (+ i 1)))
    ((>= i 10) i))               ; => 10

(do ((i n (- i 1))
     (acc 1 (* acc i)))
    ((<= i 0) acc))              ; factorial

(do ((i 1 (+ i 1))
     (sum 0))
    ((> i 10) sum)
  (set! sum (+ sum i)))          ; => 55 (sum 1 to 10)
```

### `cond`

Multi-way conditional. Evaluates test expressions in order; the first truthy test's body expressions are evaluated as implicit `progn` and returned. Use `else` as the final test for a default case.

#### Parameters

- `clauses...` - Each clause is `(test body...)`; `else` as test always matches

#### Examples

```lisp
(cond
  ((>= score 90) "A")
  ((>= score 80) "B")
  ((>= score 70) "C")
  (else "F"))

(cond
  ((> x 0) "positive")
  ((< x 0) "negative")
  (else "zero"))
```

### `case`

Value-based dispatch. Evaluates the key expression once, then matches it against literal value lists. The values are not evaluated: symbols and keywords match by identity, and characters, numbers, strings and booleans match by value. A non-empty list in a value position signals `program-error`.

#### Parameters

- `key` - Expression evaluated once to produce the dispatch value
- `clauses...` - Each clause is `((values...) body...)` or `(else body...)`

#### Examples

```lisp
(case n
  ((1) "Monday")
  ((2) "Tuesday")
  ((6 7) "Weekend")
  (else "Invalid"))

(case #\a
  ((#\a #\e #\i #\o #\u) "vowel")
  (else "consonant"))
```

### `and`

Logical AND with short-circuit evaluation. Returns the last truthy value, or the first falsy value. Stops evaluating as soon as a falsy value is encountered.

#### Parameters

- `expressions...` - Zero or more expressions evaluated left to right

#### Examples

```lisp
(and)                ; => #t (empty and is true)
(and 1 2 3)          ; => 3 (returns last truthy value)
(and 1 nil 3)        ; => nil (short-circuits at nil)
(and #f (/ 1 0))     ; => #f (does not evaluate division)
```

### `or`

Logical OR with short-circuit evaluation. Returns the first truthy value, or the last falsy value if all are falsy. Stops evaluating as soon as a truthy value is encountered.

#### Parameters

- `expressions...` - Zero or more expressions evaluated left to right

#### Examples

```lisp
(or)                 ; => nil (empty or is false)
(or nil nil 5)       ; => 5 (first truthy value)
(or 1 2 3)           ; => 1 (short-circuits at first truthy)
(or #f "foo" (/ 1 0)) ; => "foo" (does not evaluate division)
```

### `condition-case`

Catch a signal by type (Emacs Lisp-style exception handling). Evaluates the
body form; if it signals, control transfers **here** — the rest of the body
and every frame between the signal and this form is abandoned — and the first
matching handler runs.

Handlers are checked in order. An exact type match wins; `error` catches
everything else. Type names are compared as symbols, so package-qualified
types work. If nothing matches, the signal keeps unwinding outward.

The handler runs in a child environment of the `condition-case`'s
environment, with the error object bound to `var` there. `define` inside a
handler is local to the handler; `set!` still reaches outer variables. The
handler's last value is the value of the whole form. The `condition-case` is
popped **before** the handler runs, so an error raised by a handler propagates
outward instead of being caught again.

#### Parameters

- `var` - Symbol bound to the error object during handler execution (not evaluated; `nil` to bind nothing)
- `body` - Expression to evaluate (may signal an error); never in tail position
- `handlers...` - Each handler is `(error-type body...)`; `error` catches all types

#### Examples

```lisp
(condition-case e
    (/ 10 0)
  (division-by-zero "Caught division by zero"))
; => "Caught division by zero"

(condition-case e
    (signal 'my-error "test message")
  (error (error-message e)))
; => "test message"

; Nothing after the signal runs, and a raising handler goes outward.
(condition-case outer
    (condition-case inner (error "boom") (error (error "again")))
  (error 'outer))
; => outer

; The handler's value is the form's value, even when it is an error object.
(condition-case e (error "boom") (error e))
; => #<error simple-error "boom">
```

### `unwind-protect`

Guarantee cleanup code execution regardless of whether the body form succeeds
or signals an error. Like `try-finally` in other languages.

The body is evaluated (never in tail position), then the cleanups run. If a
signal is unwinding outward when it reaches this form, the cleanups run
innermost-first, once, in this form's environment, and the original error
object is re-raised — nothing after the signal point in the body runs.

A cleanup that signals replaces the pending error: the outer handler sees the
cleanup's error and the original one is lost. A cleanup that signals and
catches its own error does not disturb the pending one.

#### Parameters

- `body` - Expression to evaluate (may signal an error)
- `cleanup...` - Expressions evaluated after body completes, regardless of success or error

#### Examples

```lisp
(unwind-protect
    (read-line file)
  (close file))  ; Always closes, even on error

; The cleanup runs even though the body raises, and the error still
; reaches the enclosing condition-case.
(condition-case e
    (unwind-protect (error "boom") (princ "cleanup"))
  (error 'caught))
; prints "cleanup", => caught
```

---

## String Ports

Input ports give O(1) sequential character access to strings; output ports accumulate written text into a buffer for O(n) string building.

### `open-input-string`

Create a string port for reading characters from a string.

#### Parameters

- `string` - The source string to read from

#### Returns

A string port that provides O(1) sequential access to characters.

#### Examples

```lisp
(define p (open-input-string "hello"))
(port-peek-char p)  ; => #\h
(port-read-char p)  ; => #\h (advances position)
```

#### See Also

- `port-peek-char` - Peek at current character
- `port-read-char` - Read and advance

### `port-peek-char`

Return current character without advancing position.

#### Parameters

- `port` - A string port

#### Returns

Current character, or `nil` at end of string.

#### Examples

```lisp
(define p (open-input-string "hi"))
(port-peek-char p)  ; => #\h
(port-peek-char p)  ; => #\h (unchanged)
```

#### Notes

O(1) operation — does not walk the string.

### `port-read-char`

Read current character and advance position.

#### Parameters

- `port` - A string port

#### Returns

Current character, or `nil` at end of string.

#### Examples

```lisp
(define p (open-input-string "hi"))
(port-read-char p)  ; => #\h
(port-read-char p)  ; => #\i
(port-read-char p)  ; => nil
```

#### Notes

O(1) operation — does not walk the string.

### `port-position`

Return current character position in the port.

#### Parameters

- `port` - A string port

#### Returns

Integer position (0-based).

#### Examples

```lisp
(define p (open-input-string "hello"))
(port-position p)   ; => 0
(port-read-char p)
(port-position p)   ; => 1
```

### `port-source`

Return the source string of the port.

#### Parameters

- `port` - A string port

#### Returns

The original string the port was created from.

#### Examples

```lisp
(define p (open-input-string "hello"))
(port-source p)     ; => "hello"
```

#### Notes

Useful for substring extraction combined with `port-position`.

### `port-eof?`

Test if port is at end of string.

#### Parameters

- `port` - A string port

#### Returns

`#t` if all characters have been read, `#f` otherwise.

#### Examples

```lisp
(define p (open-input-string "a"))
(port-eof? p)       ; => #f
(port-read-char p)
(port-eof? p)       ; => #t
```

### `open-output-string`

Create an empty output string port that accumulates written text in an internal buffer.

#### Parameters

None.

#### Returns

A new output string port.

#### Examples

```lisp
(define out (open-output-string))
(port-write-string out "hello")
(get-output-string out)  ; => "hello"
```

#### Notes

Building a string by repeatedly writing to an output port is O(n) overall, versus the O(n²) cost of repeated `concat`.

#### See Also

- `port-write-string` - Append a string
- `port-write-char` - Append a character
- `get-output-string` - Retrieve the accumulated string

### `port-write-string`

Append a string to an output string port's buffer.

#### Parameters

- `port` - An output string port
- `string` - The string to append

#### Returns

`nil`.

#### Examples

```lisp
(define out (open-output-string))
(port-write-string out "foo")
(port-write-string out "bar")
(get-output-string out)  ; => "foobar"
```

#### Errors

Returns an error if `port` is not an output string port, or if `string` is not a string.

### `port-write-char`

Append a single character to an output string port's buffer.

#### Parameters

- `port` - An output string port
- `char` - The character to append

#### Returns

`nil`.

#### Examples

```lisp
(define out (open-output-string))
(port-write-char out #\h)
(port-write-char out #\i)
(get-output-string out)  ; => "hi"
```

#### Errors

Returns an error if `port` is not an output string port, or if `char` is not a character.

### `get-output-string`

Return the accumulated contents of an output string port as a string.

#### Parameters

- `port` - An output string port

#### Returns

A string containing everything written to the port so far.

#### Examples

```lisp
(define out (open-output-string))
(port-write-string out "a")
(port-write-char out #\b)
(get-output-string out)  ; => "ab"
```

#### Notes

Does not reset the port; further writes continue appending to the same buffer.

#### Errors

Returns an error if `port` is not an output string port.

### `string-port?`

Test if a value is a string port (input or output).

#### Parameters

- `value` - Any value to test

#### Returns

`#t` if the value is a string port, `#f` otherwise.

#### Examples

```lisp
(string-port? (open-input-string "hi"))  ; => #t
(string-port? "hello")                   ; => #f
```

---

## Strings

String manipulation functions. All operations are UTF-8 aware.

### `make-string`

Create a new string of a given length filled with a character.

#### Parameters

- `length` - Number of characters (integer, non-negative)
- `fill` - Optional character to fill with (defaults to space)

#### Returns

A new string of `length` characters, each equal to `fill`.

#### Examples

```lisp
(make-string 4 #\A)          ; => "AAAA"
(make-string 4)               ; => "    "
(make-string 0 #\A)           ; => ""
(make-string 3 #\x03B1)       ; => "ααα" (3 Greek alpha characters)
```

#### Notes

- `length` is the number of characters, not bytes
- Works correctly with multi-byte UTF-8 fill characters

### `utf8-display-width`

Return the terminal display width of a UTF-8 string in columns.

Width is computed per UAX #29 grapheme clusters and follows coffer's
no-locale model:

- ASCII characters count as 1.
- CJK and fullwidth characters count as 2.
- Combining characters, variation selectors, and ZWJ attach to the preceding
  base and add no width.
- U+FE0F (VS16) forces the preceding base to 2 cells; U+FE0E (VS15) forces it
  to 1 cell. When both are present, VS15 wins.
- A pair of regional indicators (U+1F1E6–U+1F1FF) forms a single 2-cell flag
  cluster; an unpaired regional indicator is 1 cell.
- ZWJ emoji families (e.g. 👨‍👩‍👧‍👦) collapse to a single 2-cell cluster.
- East Asian Ambiguous codepoints are treated as narrow (width 1) because
  ditty has no locale model.

#### Parameters

- `string` - The string to measure

#### Returns

Integer column width.

#### Examples

```lisp
(utf8-display-width "hello")     ; => 5
(utf8-display-width "中")       ; => 2
(utf8-display-width "")         ; => 0
(utf8-display-width (make-string 1 (code-char 768)))  ; => 0 (combining char)
(utf8-display-width "♠️")       ; => 2 (VS16 forces emoji presentation)
(utf8-display-width "🇺🇸")      ; => 2 (regional indicator pair)
(utf8-display-width "👨‍👩‍👧‍👦")  ; => 2 (ZWJ emoji family)
```

#### See Also

- `make-string` - Create repeated-character strings
- `string-length` - Number of characters in a string

### `concat`

Concatenate strings together.

All arguments must be strings. Use `char->string` to convert characters.

#### Parameters

- `strings...` - Zero or more strings to concatenate

#### Returns

A new string formed by concatenating all arguments. Returns empty string `""` if no arguments provided.

#### Examples

```lisp
(concat "Hello" " " "World")     ; => "Hello World"
(concat "foo" "bar" "baz")      ; => "foobarbaz"
(concat)                          ; => ""
(concat "test")                   ; => "test"
```

### `substring`

Extract a substring by character indices (UTF-8 aware).

#### Parameters

- `string` - The input string
- `start` - Starting character index (0-based, inclusive)
- `end` - Ending character index (0-based, exclusive)

#### Returns

A new string containing characters from `start` to `end-1`. Returns empty string if `start >= end`.

#### Examples

```lisp
(substring "Hello" 0 5)          ; => "Hello"
(substring "Hello" 1 4)          ; => "ell"
(substring "Hello, 世界!" 7 9)    ; => "世界" (UTF-8 aware)
```

#### Notes

- Indices are **character** positions, not byte positions
- Works correctly with multi-byte UTF-8 characters
- Index out of bounds returns error

### `string-ref`

Get character at index from string (UTF-8 aware).

#### Parameters

- `string` - The input string
- `index` - Character index (0-based)

#### Returns

The character at the specified index (a `LISP_CHAR` value, e.g. `#\h`).

#### Examples

```lisp
(string-ref "hello" 0)          ; => #\h
(string-ref "hello" 4)          ; => #\o
(string-ref "世界" 0)            ; => #\世 (UTF-8)
```

#### Notes

- Index is **character** position, not byte position
- Works correctly with multi-byte UTF-8 characters
- Returns error if index out of bounds

#### See Also

- `substring` - Extract substring by range
- `length` - Get length of sequence (list, string, or vector)

### `split`

Split string by pattern (supports wildcards).

#### Parameters

- `string` - The string to split
- `pattern` - Pattern to split on (supports wildcards: `*`, `?`, `[abc]`)

#### Returns

List of strings split by pattern.

#### Examples

```lisp
(split "a,b,c" ",")               ; => ("a" "b" "c")
(split "foo*bar*baz" "*")         ; => ("foo" "bar" "baz")
(split "hello world" " ")        ; => ("hello" "world")
```

### `join`

Join a list of strings with a separator.

#### Parameters

- `list` - List of strings to join
- `separator` - String to insert between elements

#### Returns

A single string with all elements joined.

#### Examples

```lisp
(join '("a" "b" "c") ",")       ; => "a,b,c"
(join '("hello" "world") " ")  ; => "hello world"
```

### `number->string`

Convert number to string with optional radix.

#### Parameters

- `number` - Integer or float to convert
- `radix` - Optional base (2-36, defaults to 10)

#### Returns

String representation of the number.

#### Examples

```lisp
(number->string 42)          ; => "42"
(number->string 3.14159)     ; => "3.14159"
(number->string 255 16)      ; => "ff" (hexadecimal)
(number->string 8 2)         ; => "1000" (binary)
```

#### Notes

- Floats only supported in base 10
- For other bases, number is converted to integer first

#### See Also

- `string->number` - Convert string to number

### `string->number`

Convert string to number with optional radix.

#### Parameters

- `string` - String to parse
- `radix` - Optional base (2-36, defaults to 10)

#### Returns

Number parsed from string, or `nil` if invalid.

#### Examples

```lisp
(string->number "42")           ; => 42
(string->number "3.14")         ; => 3.14
(string->number "ff" 16)        ; => 255 (hexadecimal)
(string->number "#xff")         ; => 255 (auto-detect hex prefix)
(string->number "invalid")      ; => nil
```

#### Notes

- Supports prefixes: `#b` (binary), `#o` (octal), `#d` (decimal), `#x` (hex)
- Floats only supported in base 10
- Ignores leading/trailing whitespace

#### See Also

- `number->string` - Convert number to string

### `string-contains?`

Test if string contains substring.

#### Parameters

- `haystack` - String to search in
- `needle` - Substring to find

#### Returns

`#t` if `needle` is found anywhere in `haystack`, `nil` otherwise.

#### Examples

```lisp
(string-contains? "hello world" "world")   ; => #t
(string-contains? "hello world" "planet")  ; => nil
(string-contains? "test" "")               ; => #t (empty string)
```

#### See Also

- `string-index` - Find position of substring
- `string-prefix?` - Test if string starts with prefix

### `string-index`

Find character index of first occurrence of substring.

#### Parameters

- `haystack` - String to search in
- `needle` - Substring to find

#### Returns

Character index (0-based) of first occurrence, or `nil` if not found.

#### Examples

```lisp
(string-index "hello world" "world")    ; => 6
(string-index "hello" "l")              ; => 2 (first 'l')
(string-index "test" "xyz")             ; => nil
```

#### Notes

Returns character index, not byte offset (UTF-8 aware).

#### See Also

- `string-contains?` - Test for substring presence

### `string-match?`

Test if string matches wildcard pattern.

#### Parameters

- `string` - String to test
- `pattern` - Wildcard pattern

#### Returns

`#t` if string matches pattern, `nil` otherwise.

#### Pattern Syntax

- `*` - Match zero or more characters
- `?` - Match exactly one character
- `[abc]` - Match any character in set
- `[a-z]` - Match any character in range
- `[!abc]` - Match any character NOT in set

#### Examples

```lisp
(string-match? "hello" "h*o")        ; => #t
(string-match? "test.txt" "*.txt")   ; => #t
(string-match? "file" "f?le")        ; => #t
(string-match? "abc" "[a-z]*")       ; => #t
```

#### See Also

- `regex-match?` - Full regex pattern matching
- `string-prefix?` - Test for exact prefix

### `string-prefix?`

Test if string starts with prefix.

#### Parameters

- `prefix` - Prefix to test for
- `string` - String to test

#### Returns

`#t` if `string` starts with `prefix`, `nil` otherwise.

#### Examples

```lisp
(string-prefix? "hello" "hello world")   ; => #t
(string-prefix? "world" "hello world")   ; => nil
(string-prefix? "" "anything")           ; => #t (empty prefix)
```

#### See Also

- `string-contains?` - Test for substring anywhere
- `string-match?` - Wildcard pattern matching

### `string-replace`

Replace all occurrences of substring in string.

#### Parameters

- `string` - The input string
- `old` - Substring to find
- `new` - Substring to replace with

#### Returns

New string with all occurrences of `old` replaced by `new`.

#### Examples

```lisp
(string-replace "hello world" "world" "universe")
  ; => "hello universe"
(string-replace "hello" "l" "L")
  ; => "heLLo" (all occurrences)
```

### `string-upcase`

Convert string to uppercase (UTF-8 aware, ASCII only).

#### Parameters

- `string` - The input string

#### Returns

New string with all ASCII letters converted to uppercase. Non-ASCII UTF-8 characters are preserved unchanged.

#### Examples

```lisp
(string-upcase "hello world")    ; => "HELLO WORLD"
(string-upcase "Hello123")       ; => "HELLO123"
```

#### Notes

Only converts ASCII letters (a-z). Non-ASCII characters are preserved (UTF-8 safe) but not case-converted.

### `string-downcase`

Convert string to lowercase (UTF-8 aware, ASCII only).

#### Parameters

- `string` - The input string

#### Returns

New string with all ASCII letters converted to lowercase. Non-ASCII UTF-8 characters are preserved unchanged.

#### Examples

```lisp
(string-downcase "HELLO WORLD")  ; => "hello world"
(string-downcase "Hello123")     ; => "hello123"
```

#### Notes

Only converts ASCII letters (A-Z). Non-ASCII characters are preserved (UTF-8 safe) but not case-converted.

### `string-trim`

Remove leading and trailing whitespace from a string.

#### Parameters

- `string` - The input string

#### Returns

New string with leading and trailing whitespace removed.

#### Examples

```lisp
(string-trim "  hello  ")      ; => "hello"
(string-trim "\thello\
")      ; => "hello"
(string-trim "hello")           ; => "hello"
(string-trim "   ")             ; => ""
```

#### Notes

Whitespace includes space, tab, newline, carriage return, form feed, vertical tab.

### `string<?`

Test if strings are in lexicographic order (less than).

#### Parameters

- `str1` - First string
- `str2` - Second string

#### Returns

`#t` if `str1` is lexicographically less than `str2`, `nil` otherwise.

#### Examples

```lisp
(string<? "apple" "banana")     ; => #t
(string<? "zebra" "ant")        ; => nil
(string<? "abc" "abc")          ; => nil (equal)
```

#### Notes

Comparison is byte-by-byte (ASCII/UTF-8 code point order).

#### See Also

- `string>?` - Greater than
- `string=?` - Equality

### `string>?`

Test if strings are in reverse lexicographic order (greater than).

#### Parameters

- `str1` - First string
- `str2` - Second string

#### Returns

`#t` if `str1` is lexicographically greater than `str2`, `nil` otherwise.

#### Examples

```lisp
(string>? "banana" "apple")     ; => #t
(string>? "ant" "zebra")        ; => nil
(string>? "abc" "abc")          ; => nil (equal)
```

### `string<=?`

Test if strings are in non-decreasing lexicographic order (less than or equal).

#### Parameters

- `str1` - First string
- `str2` - Second string

#### Returns

`#t` if `str1` is lexicographically less than or equal to `str2`, `nil` otherwise.

#### Examples

```lisp
(string<=? "apple" "banana")    ; => #t
(string<=? "abc" "abc")         ; => #t (equal)
(string<=? "zebra" "ant")       ; => nil
```

### `string>=?`

Test if strings are in non-increasing lexicographic order (greater than or equal).

#### Parameters

- `str1` - First string
- `str2` - Second string

#### Returns

`#t` if `str1` is lexicographically greater than or equal to `str2`, `nil` otherwise.

#### Examples

```lisp
(string>=? "banana" "apple")    ; => #t
(string>=? "abc" "abc")         ; => #t (equal)
(string>=? "ant" "zebra")       ; => nil
```

### `base64-encode`

Encode binary data as a base64 string (RFC 4648).

#### Parameters

- `data` - A bytevector, a list or vector of integers between 0 and 255, or a string (its UTF-8 bytes)

#### Returns

A string with the standard base64 alphabet (`A`-`Z`, `a`-`z`, `0`-`9`, `+`,
`/`) and `=` padding, without line breaks.

#### Examples

```lisp
(base64-encode "f")            ; => "Zg=="
(base64-encode "fo")           ; => "Zm8="
(base64-encode "foo")          ; => "Zm9v"
(base64-encode "foobar")       ; => "Zm9vYmFy"
(base64-encode (list 0 255 128))  ; => "AP+A"
(base64-encode #u8(0 255 128))    ; => "AP+A"
```

#### Errors

Returns an error if an element is not an integer, is outside 0-255, or the
argument is not a string, list, vector, or bytevector.

#### Notes

Ditty strings are NUL-terminated C strings, so binary data cannot be stored in
one (an embedded NUL would truncate it). Pass bytes as a bytevector, list or
vector; the base64 output is plain ASCII, so returning a string is safe.

### `base64-decode`

Decode a base64 string (RFC 4648) into a bytevector.

#### Parameters

- `string` - A string containing standard base64 (`A`-`Z`, `a`-`z`, `0`-`9`, `+`, `/`, `=` padding); ASCII whitespace is ignored

#### Returns

A bytevector containing the decoded bytes.

#### Examples

```lisp
(base64-decode "")             ; => #u8()
(base64-decode "Zg==")         ; => #u8(102)
(base64-decode "Zm9v")         ; => #u8(102 111 111)
(base64-decode "AP+A")         ; => #u8(0 255 128)
```

#### Errors

Returns an error if the argument is not a string, contains invalid
characters, has a length not divisible by 4, or has misplaced padding.

#### Notes

The round trip `(base64-decode (base64-encode bv))` returns a bytevector
equal to `bv`.

### Standard Library Aliases

The following aliases are defined in the standard library for naming consistency with other Scheme implementations. They are not separate builtins — they resolve to the same function via `defalias`.

- `string-append` - Alias for `concat`
- `string-split` - Alias for `split`
- `string-join` - Alias for `join`
- `string-length` - Alias for `length` (also works on lists and vectors)

---

## Symbols

Symbol and keyword operations.

See also: `symbol?` in [Type Predicates](doc/type-predicates.md), `documentation` and `set-documentation!` in [Functions](doc/functions.md).

### `symbol->string`

Convert symbol to string.

#### Parameters

- `symbol` - Symbol to convert

#### Returns

String containing the symbol's name.

#### Examples

```lisp
(symbol->string 'hello)      ; => "hello"
(symbol->string '+)           ; => "+"
(symbol->string 'my-var)      ; => "my-var"

; Using with variables
(define x 'test)
(symbol->string x)            ; => "test"
```

#### Errors

Returns error if argument is not a symbol.

#### See Also

- `symbol?` - Test if value is symbol
- `string->symbol` - Convert string to symbol

### `string->symbol`

Convert string to interned symbol.

#### Parameters

- `string` - String containing symbol name

#### Returns

Interned symbol with the given name.

#### Examples

```lisp
(string->symbol "hello")     ; => hello
(string->symbol "+")         ; => +
(string->symbol "my-var")    ; => my-var

; Symbols are interned
(eq? (string->symbol "foo") 'foo)  ; => #t
```

#### Errors

Returns error if argument is not a string.

#### See Also

- `symbol?` - Test if value is symbol
- `symbol->string` - Convert symbol to string

### `keyword-name`

Get the name of a keyword without the leading colon.

#### Parameters

- `keyword` - A keyword value

#### Returns

A string containing the keyword's name without the colon prefix.

#### Examples

```lisp
(keyword-name :foo)      ; => "foo"
(keyword-name :bar-baz)  ; => "bar-baz"
```

#### See Also

- `keyword?` - Check if value is keyword
- `symbol->string` - Convert symbol to string

### `gensym`

Return a fresh uninterned symbol. Each call creates a new symbol distinct from every other symbol, even one with the same name.

Use `gensym` in macros when code is assembled with `list` or when a macro needs several distinct temporaries; symbols written literally in a backquote template already get a fresh alias per expansion.

#### Parameters

- `prefix` - Optional string prefix for the generated name (default `"g"`)

#### Returns

A new uninterned symbol whose name is `prefix` followed by a per-interpreter counter.

#### Examples

```lisp
(eq? (gensym) (gensym))       ; => #f
(symbol? (gensym "tmp-"))     ; => #t

; Use a generated name as a macro temporary
(defmacro swap! (a b)
  (let ((tmp (gensym "tmp-")))
    `(let ((,tmp ,a)) (set! ,a ,b) (set! ,b ,tmp))))
```

#### Errors

Returns error if `prefix` is not a string.

#### See Also

- `symbol->string` - Convert symbol to string
- `string->symbol` - Convert string to interned symbol

---

## Terminal

The `terminal` library (`lisp/terminal.lisp`, loaded with
`(require 'terminal)`). It builds the higher-level terminal features —
keyboard decoding, mouse and focus events, bracketed paste, clipboard
integration, capability probes, and the event loop — on the raw-byte
primitives of the `tty` module (see the TTY category), by parsing the raw
byte sequences those primitives produce. It needs the `tty` grant; the
`ditty` CLI grants it by default.

### `terminal` library

The `terminal.lisp` library is a proper Ditty module. It lives in its own
`terminal` package, exports a public API, and registers itself via `provide`
so it can be loaded with `require`:

```lisp
(require 'terminal)
(use-package 'terminal)

(event-loop
  (lambda (ev)
    (cond ((key-event? ev) (princ (key-name ev)))
          ((eq? (cdr (assoc 'type ev)) 'resize) (redraw))))
  '((:mouse . #t) (:tick-ms 100)))
```

#### Design rules

- **No blocking waits, no polling.** The loop blocks in exactly one place,
  `tty:wait`, which wakes on input, resize, a ready handle, or the next
  timer deadline. It never calls `os:sleep` and never spins on
  `tty:input-available?`.
- **Escape is not guessed with a timeout.** A lone Escape is detected because
  no continuation byte is already available, and the kitty keyboard protocol
  (flag 1, "disambiguate") makes Escape arrive as `ESC [ 27 u`. No timer is
  involved.
- **Queries are events too.** Inside the loop, capability replies arrive as
  `reply` events. The blocking `query` exists only for plain scripts.
- **Errors unwind to the loop.** An error raised by the handler, the event
  reader, `tty:wait` or `:on-start` unwinds the loop (running its
  cleanups) to the loop's own `condition-case`, which returns the error
  object. The loop never prints an error and never exits the process.
  `interrupt-error` (the user's Ctrl-C) is the exception: it is re-signaled
  instead of being returned, so an abort reaches the host.

#### Public symbols exported from the `terminal` package

- `read-event`, `read-escape-sequence`,
  `make-decoder`
- `key-event?`, `key-name`, `key-code`,
  `key-text`, `key-mods`
- `reply-event?`, `parse-csi-reply`
- `mouse-event?`, `focus-event?`
- `paste-start?`, `paste-end?`
- `enable-mouse`, `disable-mouse`
- `enable-focus-events`, `disable-focus-events`
- `enable-bracketed-paste`, `disable-bracketed-paste`
- `set-clipboard`, `request-clipboard`
- `enter-alt-screen`, `exit-alt-screen`,
  `hide-cursor`, `show-cursor`
- `enable-autowrap`, `disable-autowrap`
- `push-keyboard-flags`, `pop-keyboard-flags`,
  `query-keyboard-flags`
- `call-with-raw`, `event-loop`
- `env-capabilities`, `capabilities-from-replies`,
  `capabilities`, `query`

Internal helpers are not exported and can only be accessed via the private
`terminal::` package syntax (for example, `terminal::last`).

#### Event shapes

Every event is an alist. The `type` field decides the shape:

| Type           | Fields                                                                                                  |
| -------------- | ------------------------------------------------------------------------------------------------------- |
| `key`          | `key` (name string), `mods` (bitmask), `event` (`press`/`repeat`/`release`), optional `code` and `text` |
| `mouse`        | `button`, `x`, `y`, `release`                                                                           |
| `focus`        | `focus` (`in`/`out`)                                                                                    |
| `paste-start`  | -                                                                                                       |
| `paste-end`    | -                                                                                                       |
| `reply`        | `prefix` (`"?"`, `">"`, `"<"`, `"="`, or `""`), `params` (list), `final`, optional `intermediates`      |
| `tick`         | -                                                                                                       |
| `resize`       | `rows`, `cols`                                                                                          |
| `capabilities` | `caps` (the alist from `capabilities-from-replies`)                                                     |
| `handle-ready` | `handle` (ready net connection, HTTP stream, or other waitable handle, from `:handles`)                 |
| `unknown`      | `data` (the raw list of code points)                                                                    |

Key events always carry `mods` and `event`; legacy input reports `0` and
`press`. Names decode the common cases: printable input is the character
itself, control bytes are `C-x`, and named keys are `up`, `down`, `left`,
`right`, `home`, `end`, `pageup`, `pagedown`, `insert`, `delete`, `f1`…`f12`,
`return`, `newline`, `tab`, `backspace`, `escape`.

Under the kitty keyboard protocol, modified keys get a prefix so that a
modified key never looks like typed text: `CSI 97;5u` is `C-a`,
`CSI 120;3u` is `M-x`, and `CSI 97;7u` is `C-M-a`. The prefix order is ctrl,
alt, super; Shift is visible only in `mods`. `CSI 1;5A` and `CSI 3;2~` (legacy
functional keys with modifiers) keep their plain names and set `mods`.

CSI replies (bodies starting with `?`, `>`, or `=`, or ending in `t`) are
never keys: `ESC [ ? 64 ; 1 ; 4 c` arrives as a `reply` event with prefix
`"?"`, params `(64 1 4)`, and final `"c"`.

Intermediate bytes (0x20-0x2F) between the parameters and the final byte are
reported in the optional `intermediates` string and never leak into the
parameters: the DECRQM reply `ESC [ ? 2026 ; 2 $ y` has params `(2026 2)`,
final `"y"`, and `intermediates` `"$"`. `parse-csi-reply` returns the
same as an optional fourth element, `("?" (2026 2) "y" "$")`; replies without
intermediates stay three-element triples.

#### Text input and UTF-8

Keyboard input is UTF-8 text, so the parser works on Unicode scalar values:
an incremental decoder sits under the existing ESC/CSI/SS3/OSC grammar and
turns the byte stream into code points before any sequence logic sees it.
Every sequence byte is below 0x80, so the grammar itself is unchanged, and
OSC payloads (titles, clipboard replies) carry real characters rather than
Latin-1 lookalikes.

Decoding is split-safe: `make-decoder` returns a mutable decoder,
and `(read-event READ-BYTE [DECODER])` keeps its state when the byte
source runs dry in the middle of a character. The event loop owns one decoder
for its lifetime. Omitting the decoder uses a fresh one, which is right for
finite input: a truncated character simply yields no event. Nothing flushes a
partial character on a timer; at EOF it is discarded.

Malformed input never corrupts a string and never swallows the byte that
exposed the problem. The decoder implements Unicode Table 3-7 with the
maximal-subpart rule: overlong encodings, surrogates, values above U+10FFFF
and stray continuation bytes become U+FFFD, and the exposing byte is examined
again as if the decoder were idle. `E2 82 41` is therefore U+FFFD followed by
`A`, even when the stream is split between `82` and `41`.

A key event carries two optional fields:

- `code` is the Unicode scalar value for character keys (`ä` is 228, `C-a`
  is 1, kitty `CSI 228 u` is 228). Named keys have no `code`.
- `text` is the string that is safe to insert. It is present exactly for
  plain printable input: no ctrl/alt/super modifier, code 32 or above, not
  DEL, and not a C1 control. U+FFFD from malformed input is text (a visible
  replacement character); C1 controls (U+0080-U+009F) are named `c1-<n>` and
  are never text. The kitty `CSI u` path never sets `text` (flag 1 does not
  request associated text, and a modified key must not look like typed
  input), and it validates `code` as a scalar value, naming anything else
  `key-<code>`.

Grapheme clusters are deliberately not joined: `e` followed by U+0301 is two
key events, and text widgets own cluster-aware editing.

#### The loop contract

`(event-loop HANDLER [OPTS])` calls `HANDLER` with one event per call
and returns `nil` after a clean stop or stdin EOF, or the error object.

`OPTS` is an alist:

- Session modes (`:mouse`, `:focus`, `:paste`, `:alt-screen`,
  `:hide-cursor`, `:no-wrap`), all off by default, applied through
  `call-with-raw`. `:no-wrap` turns autowrap off, so a line longer
  than the screen is clipped instead of spilling onto the next row; it is set
  last on entry and restored first on exit.
- `:tick-ms` delivers `((type . tick))` at that interval.
- `:on-start` is a thunk called once after setup, before the first wait.
- `:on-idle` is a thunk called each time the loop is about to block: once
  after `:on-start` (and after the `capabilities` event of a non-terminal
  stdin), then after every wake-up has been delivered in full. A burst of
  input is drained first, so the thunk runs once per burst rather than once
  per event. This is the place to draw: record changes in the handler and
  render here, so a paste costs one frame, not one per character. The wait
  timeout is computed after the thunk, so time spent in it counts against the
  tick interval. The thunk is not called once the loop is stopping (the
  handler returned `stop`, or stdin reached EOF), and an error from it
  unwinds like a handler error.
- `:probe` (default `#t`) sends the capability probe at start.
- `:keyboard` (default `#t`) pushes kitty keyboard flags 1 once the probe
  shows support, and pops them during cleanup.
- `:handles` is a thunk returning a list of waitable handles (net connections,
  including ones still connecting from `net:connect :async #t`, HTTP streams)
  to wait on alongside stdin. It is called before every wait, so
  the handler or `:on-idle` can open and close connections. Each ready handle
  is delivered as a `handle-ready` event with the handle in its `handle`
  field, one event per ready handle, in input order. A ready handle still
  needs one operation call to advance it (readiness means "step me").
- `:wait-fn`, `:read-byte-fn`, `:available-fn`, `:tty-p` are test/embedding
  seams that default to the builtins. `:wait-fn` is called with the timeout
  alone when there are no handles, and with `(timeout handles)` otherwise.

When the probe is enabled, the handler receives exactly one `capabilities`
event (built from the environment alone when stdin is not a terminal),
after the probe's replies are folded, and `reply` events after that arrive
raw. Return the symbol `stop` from the handler to end the loop.

The `caps` alist has the keys `sixel`, `kitty-graphics`, `iterm2-images`,
`kitty-keyboard`, `pixel-size`, `cell-size`, `sync-output` and `source`.
`sync-output` is `#t` when the terminal answered the DECRQM query for
synchronized output (mode 2026) with a status that means it implements the
mode (1 set, 2 reset, 3 permanently set), and `nil` for status 0 (not
recognised), status 4 (permanently reset) or no answer. Emitting
`ESC[?2026h` ... `ESC[?2026l` is harmless on a terminal that does not know the
mode, so the flag is for callers that want to skip the wrapper there.

`call-with-raw` tracks nesting with its own depth counter, so only
the outermost session calls `tty:raw`/`tty:restore`. Code that
calls `tty:raw` directly bypasses the counter.

#### Legacy Escape limit

A legacy (non-kitty) escape sequence is assumed to arrive in one `write`, so a
lone Escape is recognised by the absence of an immediately available
continuation byte, without a timer. A sequence split across two writes reads as
`escape` followed by text. Terminals write a sequence in one `write`, and the
kitty keyboard protocol removes the issue wherever it is supported.

### Known limitations

- On Windows, `tty:pixel-size` returns `nil`: classic consoles expose no
  portable pixel dimensions. A terminal that answers the `CSI 14t` query
  (Windows Terminal does) still fills `pixel-size` in the `terminal`
  library's capabilities.
- An MSYS2/Cygwin shell feeds ditty through its own pty pipes, so `terminal`
  runs in its non-tty mode there (no raw mode, line-based input). Run ditty
  from cmd, PowerShell, Windows Terminal or a classic console window for
  interactive terminal applications.
- `tty:wait` waits on the console and the stdin pipe together, so a
  process that has both a console and a deliberately piped stdin receives
  keyboard events from the console alongside the piped bytes. Uncommon, and
  benign: the piped bytes arrive either way.
- Legacy (non-kitty) Escape detection assumes a sequence arrives in one
  `write`; a split sequence reads as `escape` plus text.
- The capability probe only handles CSI replies; kitty graphics (APC) and
  XTVERSION (DCS) replies are ignored.

---

## Time and Profiling

Timing and performance profiling.

### `current-time-ms`

Return current time in milliseconds.

#### Returns

Integer representing current monotonic time in milliseconds since an arbitrary epoch.

#### Examples

```lisp
(current-time-ms)        ; => 1234567890
(let ((start (current-time-ms)))
  (sleep 100)
  (- (current-time-ms) start))  ; => ~100
```

#### Notes

Uses monotonic clock. Intended for measuring elapsed time, not wall-clock time.

### `profile-start`

Start the profiler and clear previous data.

#### Returns

`#t`

#### Examples

```lisp
(profile-start)
(my-expensive-function)
(profile-stop)
(profile-report)         ; => list of (name calls ms)
```

#### Notes

Enables function-level profiling and resets all accumulated data.
While profiling is active, every function call's elapsed time is tracked.

#### See Also

- `profile-stop` - Stop profiling
- `profile-report` - View results

### `profile-stop`

Stop the profiler.

#### Returns

`#t`

#### Notes

Disables profiling. Data is preserved until `profile-start` or `profile-reset`.

#### See Also

- `profile-start` - Start profiling
- `profile-report` - View results

### `profile-report`

Return profiling results as a list.

#### Returns

List of `(name calls ms)` entries sorted by total time (descending):

- `name` - Function name (string)
- `calls` - Number of calls (integer)
- `ms` - Total time in milliseconds (float)

#### Examples

```lisp
(profile-report)
; => (("format-sexp" 12847 1523.45) ("concat" 98234 452.12) ...)
```

#### See Also

- `profile-start` - Start profiling
- `profile-reset` - Clear data

### `profile-reset`

Clear all profiling data.

#### Returns

`#t`

#### Notes

Clears accumulated profiling data without stopping the profiler.

#### See Also

- `profile-start` - Start profiling

---

## TTY (tty module)

Raw mode, terminal input and output. Granted by the host with
`lisp_register_tty(L)`; the `ditty` CLI grants it by default. The
higher-level event loop, key decoding and capability probes live in the
`terminal` library (`(require 'terminal)`), built on these primitives.

### `tty:raw`

Put the terminal into raw (non-canonical) mode. Disables line buffering and
echo so that single keypresses can be read without waiting for Enter.

On Windows this enables `ENABLE_VIRTUAL_TERMINAL_INPUT` (arrow keys and other
special keys arrive as their escape sequences), clears
`ENABLE_PROCESSED_INPUT` and quick-edit, switches the console code pages to
UTF-8 for the raw session (restored by `tty:restore`), and installs a
ctrl handler that restores the console when the window closes, where no Lisp
unwind ever runs. Ctrl+C and Ctrl+Break therefore arrive as the bytes `3`
(and `0`), i.e. the keys `"C-c"` and `"C-@"`, instead of killing the process.

#### Parameters

None.

#### Returns

`#t` on success. Returns `#t` even if stdin is not a tty (no-op).

#### Examples

```lisp
(tty:raw)
(tty:restore)
```

### `tty:restore`

Restore the terminal state saved by the most recent `tty:raw` call.
This is a no-op if raw mode was never set or if stdin is not a tty.

#### Parameters

None.

#### Returns

`#t`

#### Examples

```lisp
(condition-case err
  (progn
    (tty:raw)
    (read-char))
  (t (tty:restore)))
```

### `tty:size`

Return the current terminal size as `(rows . cols)`.

#### Parameters

None.

#### Returns

A cons pair `(rows . cols)` on success, or `nil` if the size cannot be
determined.

#### Examples

```lisp
(tty:size)              ; => (24 . 80)
(car (tty:size))          ; number of rows
(cdr (tty:size))          ; number of columns
```

### `tty:pixel-size`

Return the size of the terminal text area in pixels as `(width . height)`.

#### Parameters

None.

#### Returns

A cons pair `(width . height)` on success, or `nil` if the size cannot be
determined. This is the pixel size of the whole text area, not of one
character cell: divide by the `tty:size` columns and rows to get the cell
size. Many terminals do not report pixel dimensions (the values are 0), so
callers must handle `nil`.

#### Examples

```lisp
;; Size of one character cell in pixels
(define px (tty:pixel-size))
(when px
  (let ((size (tty:size)))
    (list (floor (/ (car px) (cdr size)))     ; cell width
          (floor (/ (cdr px) (car size))))))  ; cell height
```

### `tty:tty?`

Return `#t` if both standard input and standard output are terminals.

On Windows the console is reached through the process console, not only the
std handles: a ConPTY host (VS Code and other embedders) hands the child
pipes that never carry terminal bytes, while a genuine console exists behind
`CONIN$`/`CONOUT$`. When a std handle is a pipe and the process has a
console, that console counts, so those sessions report `#t`. A deliberate
redirect (a file, `NUL`, a closed handle) does not, so redirected runs keep
reporting `nil` however they are launched.

#### Parameters

None.

#### Returns

`#t` when stdin and stdout are both terminals, `nil` otherwise (for example
when either stream is redirected to a file or a pipe). Use this to decide
whether terminal queries make sense: writing an escape sequence when stdout is
a file would corrupt it.

#### Examples

```lisp
(when (tty:tty?)
  (princ "\033[?u"))          ; only ask a real terminal
```

### `tty:wait`

Block until input arrives, the terminal is resized, a waitable handle becomes
ready, or a timeout expires.

This is the single blocking point of an event loop: it never polls and never
sleeps, so the process uses no CPU while idle and reacts to input immediately.
It does not read any byte itself; after it returns `input`, call `tty:read-byte`.
It also accepts net connections and HTTP streams (any waitable handle), so a
terminal event loop can wait on the network and the keyboard together.

#### Parameters

- `timeout-ms` - Optional non-negative integer maximum wait in milliseconds.
  Omitted or `nil` waits forever.
- `handles` - Optional list of waitable handles (net connections, HTTP
  streams). An empty or `nil` list behaves as if no handles were given.

#### Returns

Without handles, one of the symbols:

- `resize` - the terminal was resized (pending resize flag cleared)
- `input` - stdin is readable; this includes end-of-file, which the following
  `tty:read-byte` reports as `nil`
- `timeout` - the timeout expired with nothing to report

With a non-empty handle list, a resize or stdin input still returns `resize`
or `input` as without handles, an expired timeout with nothing ready returns
`timeout`, and otherwise the result is a non-empty list of the ready handles
in input order. Readiness includes buffered connection data, decrypted TLS
plaintext, end of file, readable sockets, and HTTP streams that have a chunk,
finished, or need their next step.

On Windows the wait sleeps in bounded slices even without a timeout,
re-checking the console size in between: hosts that do not deliver a resize
event still produce a `resize` wake-up within a slice.

#### Examples

```lisp
;; Event loop skeleton: no sleeping, no polling.
(tty:raw)
(let loop ()
  (let ((why (tty:wait)))
    (cond ((eq? why 'resize) (redraw))
          ((eq? why 'input)
           (let ((b (tty:read-byte)))
             (when b (handle-byte b))))
          (#t nil))
    (loop)))

;; Wait for stdin, resize, and a connection together.
(define ready (tty:wait 1000 (list conn)))
```

#### Errors

Returns an error if the timeout is neither a non-negative integer nor `nil`,
or if `handles` is not a list of waitable handles (a closed handle signals
`network-error` `:closed`). An interpreter interrupt raises an error and
clears the interrupt flag.

### `tty:input-available?`

Return `#t` if stdin has input ready to read without blocking.

#### Parameters

None.

#### Returns

`#t` if input is available, `nil` otherwise. Prefer `tty:wait` in an
event loop: this function is a zero-timeout poll. On Windows, only keys that
can produce input count.

#### Examples

```lisp
;; Non-blocking event loop
(let loop ()
  (when (tty:input-available?)
    (handle-key (read-char)))
  (os:sleep 10)
  (loop))
```

### `tty:resized?`

Return `#t` once after each terminal resize. The flag is cleared by calling
this function, so a second call returns `nil` unless another resize occurred.

#### Parameters

None.

#### Returns

`#t` if the terminal was resized since the last call, `nil` otherwise. On
Windows, only real input and resize records count.

#### Examples

```lisp
(when (tty:resized?)
  (redraw-screen))
```

### `tty:read-byte`

Read a single byte from standard input.

The byte is the UTF-8 encoding of typed input, not a character: a non-ASCII
key arrives as several bytes. The `terminal` library's decoder reassembles
them (see "Text input and UTF-8"); use `tty:read-byte` directly only when raw
bytes are what you want. On Windows the read is byte-exact for any typed
character (UTF-8 is built from the console's UTF-16 key records) and honours
redirected stdin.

#### Parameters

None.

#### Returns

An integer in the range 0-255, or `nil` on end-of-file.

#### Examples

```lisp
(tty:raw)
(define b (tty:read-byte))     ; wait for a keypress
(tty:restore)
```

### `tty:read-byte-timeout`

Read a single byte from standard input, waiting at most the given number of
milliseconds.

#### Parameters

- `milliseconds` - Maximum time to wait for input

#### Returns

An integer in the range 0-255, or `nil` if the timeout expires or EOF is
reached.

On Windows a redirected stdin still honours the timeout: a pipe is polled
(`PeekNamedPipe`) until a byte, the timeout, or a broken pipe; a file or
character device reads directly, and those handles never stall.

#### Examples

```lisp
;; Non-blocking event loop
(let loop ()
  (define b (tty:read-byte-timeout 50))
  (when b (handle-input b))
  (loop))
```

#### Errors

Returns an error if the timeout is not a non-negative integer.

### `tty:write`

Write a string to standard output with as few `write(2)` calls as possible.

`princ` goes through stdio, which is line-buffered on a terminal with a small
buffer (1024 bytes on Linux): a long string is cut into several writes, and a
string holding a newline is cut at the newline. A screen frame written that way
reaches the terminal in pieces, which can show as flicker.
`tty:write` flushes anything stdio still holds, then writes the whole
string straight to the file descriptor, retrying on short writes and
interruption, so the terminal sees the frame as one contiguous byte run.

One `write(2)` is still not an atomic screen update: the kernel and the
terminal may split a large write. Wrap a frame in the synchronized-output mode
(`ESC[?2026h` ... `ESC[?2026l`) to make the terminal present it all at once.

#### Parameters

- `string` - The text to write, escape sequences included

#### Returns

`string`, like `princ`.

#### Examples

```lisp
(tty:write (concat "\033[?2026h" frame "\033[?2026l"))
```

#### Errors

Returns an error if the argument is not a string, or if the write fails (for
example when the terminal has gone away).

---

## Type Predicates

Functions for testing the type of a value.

### `null?`

Check if a value is nil (null/empty).

#### Parameters

- `value` - Any value to test

#### Returns

`#t` if the value is `nil`, `#f` otherwise.

#### Examples

```lisp
(null? nil)          ; => #t
(null? #f)           ; => #t (nil and #f are the same)
(null? '())          ; => #t (empty list is nil)
(null? 0)            ; => #f (0 is truthy)
(null? "")           ; => #f (empty string is truthy)
```

### `atom?`

Check if a value is an atom (not a list).

#### Parameters

- `value` - Any value to test

#### Returns

`#t` if the value is an atom (not a cons cell), `#f` otherwise.

#### Examples

```lisp
(atom? 42)           ; => #t
(atom? "hello")      ; => #t
(atom? nil)          ; => #t
(atom? '(1 2 3))     ; => #f (lists are not atoms)
```

### `pair?`

Test if object is a cons cell (pair).

#### Parameters

- `obj` - Object to test

#### Returns

`#t` if object is a cons cell (pair), `#f` otherwise.

#### Examples

```lisp
(pair? '(1 . 2))        ; => #t
(pair? '(a b c))        ; => #t
(pair? nil)             ; => #f (nil is not a pair)
(pair? 42)              ; => #f
(pair? "string")       ; => #f
```

#### Notes

- A pair is a cons cell (`LISP_CONS` type)
- `nil` is NOT a pair (unlike `list?` which returns true for both `nil` and cons cells)
- Useful for checking if an alist element is a key-value pair

#### See Also

- `list?` - Test if object is a list (nil or cons cell)
- `cons` - Create a cons cell

### `integer?`

Check if a value is an integer.

#### Parameters

- `value` - Any value to test

#### Returns

`#t` if the value is a 64-bit integer, `#f` otherwise.

#### Examples

```lisp
(integer? 42)        ; => #t
(integer? -100)      ; => #t
(integer? 3.14)      ; => #f (float)
(integer? "42")      ; => #f (string)
```

### `boolean?`

Check if a value is a boolean (#t or #f).

#### Parameters

- `value` - Any value to test

#### Returns

`#t` if the value is `#t` or `#f`, `#f` otherwise.

#### Examples

```lisp
(boolean? #t)        ; => #t
(boolean? #f)        ; => #t
(boolean? nil)       ; => #t (nil is #f)
(boolean? 1)         ; => #f
```

### `number?`

Check if a value is a number (integer or float).

#### Parameters

- `value` - Any value to test

#### Returns

`#t` if the value is an integer or float, `#f` otherwise.

#### Examples

```lisp
(number? 42)         ; => #t (integer)
(number? 3.14)       ; => #t (float)
(number? "42")       ; => #f (string)
```

### `vector?`

Check if a value is a vector.

#### Parameters

- `value` - Any value to test

#### Returns

`#t` if the value is a vector, `#f` otherwise.

#### Examples

```lisp
(vector? (make-vector 5))    ; => #t
(vector? #())                ; => #t (empty vector literal)
(vector? '(1 2 3))           ; => #f (list)
```

### `hash-table?`

Test if value is a hash table.

#### Parameters

- `value` - Value to test

#### Returns

`#t` if value is a hash table, `nil` otherwise.

#### Examples

```lisp
(define ht (make-hash-table))
(hash-table? ht)        ; => #t
(hash-table? '(1 2 3))  ; => nil
(hash-table? 42)        ; => nil
```

#### See Also

- `make-hash-table` - Create hash table
- `vector?` - Test if value is vector
- `list?` - Test if value is list

### `string?`

Check if a value is a string.

#### Parameters

- `value` - Any value to test

#### Returns

`#t` if the value is a string, `#f` otherwise.

#### Examples

```lisp
(string? "hello")    ; => #t
(string? "")         ; => #t (empty string)
(string? 'hello)     ; => #f (symbol)
(string? 42)         ; => #f
```

### `symbol?`

Check if a value is a symbol.

#### Parameters

- `value` - Any value to test

#### Returns

`#t` if the value is a symbol, `#f` otherwise.

#### Examples

```lisp
(symbol? 'foo)       ; => #t
(symbol? '+)         ; => #t
(symbol? "foo")      ; => #f (string)
(symbol? 42)         ; => #f
```

### `keyword?`

Check if a value is a keyword.

Keywords are self-evaluating symbols that start with a colon (`:`).

#### Parameters

- `value` - Any value to test

#### Returns

`#t` if the value is a keyword, `nil` otherwise.

#### Examples

```lisp
(keyword? :foo)      ; => #t
(keyword? :bar-baz)  ; => #t
(keyword? 'foo)      ; => nil (symbol, not keyword)
(keyword? "foo")     ; => nil (string)
```

#### See Also

- `keyword-name` - Get keyword name without colon
- `symbol?` - Check for symbols

### `list?`

Check if a value is a list (nil or cons cell).

#### Parameters

- `value` - Any value to test

#### Returns

`#t` if the value is `nil` or a cons cell, `#f` otherwise.

#### Examples

```lisp
(list? '(1 2 3))     ; => #t
(list? nil)          ; => #t
(list? '())          ; => #t
(list? 42)           ; => #f
```

### `function?`

Check if a value is a lambda (user-defined function).

#### Parameters

- `value` - Any value to test

#### Returns

`#t` if the value is a lambda, `#f` otherwise.

#### Examples

```lisp
(function? (lambda (x) x))  ; => #t
(function? +)               ; => #f (builtin)
(function? 42)              ; => #f
```

### `macro?`

Check if a value is a macro.

#### Parameters

- `value` - Any value to test

#### Returns

`#t` if the value is a macro, `#f` otherwise.

#### Examples

```lisp
(macro? when)    ; => #t
(macro? +)       ; => #f
```

### `builtin?`

Check if a value is a builtin function.

#### Parameters

- `value` - Any value to test

#### Returns

`#t` if the value is a builtin, `#f` otherwise.

#### Examples

```lisp
(builtin? +)                  ; => #t
(builtin? (lambda (x) x))    ; => #f
```

### `callable?`

Check if a value is callable (lambda, macro, or builtin).

#### Parameters

- `value` - Any value to test

#### Returns

`#t` if the value is callable, `#f` otherwise.

#### Examples

```lisp
(callable? +)                  ; => #t
(callable? (lambda (x) x))    ; => #t
(callable? when)              ; => #t
(callable? 42)                ; => #f
```

---

## Vectors

Mutable, indexed array operations.

### `make-vector`

Create a new vector with specified size and optional initial value.

#### Parameters

- `size` - Number of elements (integer)
- `initial-value` - Optional value to initialize all elements (defaults to `nil`)

#### Returns

A new vector with `size` elements, all initialized to `initial-value`.

#### Examples

```lisp
(make-vector 5)          ; => #(nil nil nil nil nil)
(make-vector 3 0)        ; => #(0 0 0)
(make-vector 4 "x")      ; => #("x" "x" "x" "x")
```

### `vector-ref`

Get element at index from vector.

#### Parameters

- `vector` - The vector to access
- `index` - Zero-based index (integer)

#### Returns

The element at the specified index.

#### Examples

```lisp
(define v (make-vector 3 0))
(vector-ref v 0)         ; => 0
(vector-ref v 2)         ; => 0
```

#### Errors

Returns error if index is out of bounds.

### `vector-set!`

Set element at index in vector (mutating operation).

#### Parameters

- `vector` - The vector to modify
- `index` - Zero-based index (integer)
- `value` - Value to store at index

#### Returns

The value that was set.

#### Examples

```lisp
(define v (make-vector 3))
(vector-set! v 0 "a")    ; => "a"
(vector-set! v 1 "b")    ; => "b"
v                        ; => #("a" "b" nil)
```

#### Notes

- Modifies vector in place
- Returns error if index out of bounds

### `vector-push!`

Append element to end of vector (mutating operation).

#### Parameters

- `vector` - The vector to modify
- `value` - Value to append

#### Returns

The value that was pushed.

#### Examples

```lisp
(define v (make-vector 0))
(vector-push! v 10)      ; => 10
(vector-push! v 20)      ; => 20
v                        ; => #(10 20)
```

#### Notes

Vector grows dynamically to accommodate new elements.

### `vector-pop!`

Remove and return last element from vector (mutating operation).

#### Parameters

- `vector` - The vector to modify

#### Returns

The element that was removed from the end.

#### Examples

```lisp
(define v #(10 20 30))
(vector-pop! v)          ; => 30
(vector-pop! v)          ; => 20
v                        ; => #(10)
```

#### Errors

Returns error if vector is empty.
