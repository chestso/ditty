# Bytevectors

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

## `make-bytevector`

Create a new bytevector of a given length.

### Parameters

- `length` - Number of bytes (non-negative integer)
- `fill` - Optional byte value 0–255 to initialize every element (default 0)

### Returns

A new mutable bytevector of `length` bytes.

### Examples

```lisp
(make-bytevector 4)        ; => #u8(0 0 0 0)
(make-bytevector 3 255)    ; => #u8(255 255 255)
(make-bytevector 0)        ; => #u8()
```

### Errors

Signals an error if `length` is negative or not an integer, or if `fill` is
not an integer between 0 and 255.

## `bytevector`

Create a bytevector from individual byte arguments.

### Parameters

- `bytes...` - Zero or more integers between 0 and 255

### Returns

A new bytevector containing the supplied bytes.

### Examples

```lisp
(bytevector 72 105)             ; => #u8(72 105)
(bytevector)                    ; => #u8()
(bytevector 0 255 10)           ; => #u8(0 255 10)
```

### Errors

Signals an error if any argument is not an integer between 0 and 255.

## `bytevector?`

Test whether a value is a bytevector.

### Parameters

- `value` - Any value

### Returns

`#t` if the value is a bytevector, `#f` otherwise.

### Examples

```lisp
(bytevector? #u8(1 2 3))        ; => #t
(bytevector? #(1 2 3))          ; => #f
(bytevector? "abc")             ; => #f
```

## `bytevector-length`

Return the number of bytes in a bytevector.

### Parameters

- `bytevector` - A bytevector

### Returns

The length in bytes as an integer. The generic `length` function returns the
same value.

### Examples

```lisp
(bytevector-length #u8(72 105 0 255))  ; => 4
(length #u8(72 105 0 255))             ; => 4
```

## `bytevector-u8-ref`

Return the byte at an index in a bytevector.

### Parameters

- `bytevector` - A bytevector
- `index` - Zero-based byte index (integer)

### Returns

The byte value (integer 0–255) at `index`.

### Examples

```lisp
(define bv #u8(10 20 255))
(bytevector-u8-ref bv 0)   ; => 10
(bytevector-u8-ref bv 2)   ; => 255
```

### Errors

Signals an error if the argument is not a bytevector or the index is out of
bounds.

## `bytevector-u8-set!`

Set the byte at an index in a bytevector (mutating operation).

### Parameters

- `bytevector` - A bytevector
- `index` - Zero-based byte index (integer)
- `byte` - New value (integer 0–255)

### Returns

The byte that was written.

### Examples

```lisp
(define bv (make-bytevector 3 0))
(bytevector-u8-set! bv 1 255)   ; => 255
bv                              ; => #u8(0 255 0)
```

### Errors

Signals an error if the index is out of bounds or the byte is not an integer
between 0 and 255.

## `bytevector-copy`

Copy a range of bytes from a bytevector into a new bytevector.

### Parameters

- `bytevector` - A bytevector
- `start` - Optional start byte index (default 0)
- `end` - Optional exclusive end byte index (default length)

### Returns

A new bytevector containing the selected bytes.

### Examples

```lisp
(bytevector-copy #u8(1 2 3 4))       ; => #u8(1 2 3 4)
(bytevector-copy #u8(1 2 3 4) 1 3)   ; => #u8(2 3)
(bytevector-copy #u8(1 2 3 4) 2)     ; => #u8(3 4)
```

### Errors

Signals an error if the index range is invalid or out of bounds.

## `bytevector-copy!`

Copy bytes between bytevectors, overwriting a range in the destination
(mutating operation).

### Parameters

- `to` - Destination bytevector
- `at` - Destination start index (integer)
- `from` - Source bytevector
- `start` - Optional source start byte index (default 0)
- `end` - Optional source exclusive end byte index (default length)

### Returns

`nil`.

### Examples

```lisp
(define dst (make-bytevector 5 0))
(bytevector-copy! dst 1 #u8(1 2 3))
dst   ; => #u8(0 1 2 3 0)
```

### Notes

The copy is safe when source and destination overlap (it behaves like
`memmove`).

### Errors

Signals an error if the source or destination range is invalid or out of
bounds.

## `bytevector-append`

Concatenate bytevectors into a new bytevector.

### Parameters

- `bytevectors...` - Zero or more bytevectors

### Returns

A new bytevector with the contents of all arguments in order.

### Examples

```lisp
(bytevector-append #u8(1 2) #u8(3 4))   ; => #u8(1 2 3 4)
(bytevector-append)                    ; => #u8()
```

### Errors

Signals an error if any argument is not a bytevector.

## `string->utf8`

Convert a string (or substring) to its UTF-8 bytevector.

### Parameters

- `string` - A string
- `start` - Optional start character index (default 0)
- `end` - Optional exclusive end character index (default length)

### Returns

A bytevector containing the UTF-8 encoding of the selected substring.
Indices are character indices (as used by `substring`), not byte indices.

### Examples

```lisp
(string->utf8 "Hi")          ; => #u8(72 105)
(string->utf8 "é")           ; => #u8(195 169)
(string->utf8 "Héllo" 1 2)   ; => #u8(195 169)
```

### Errors

Signals an error if the argument is not a string or the range is invalid.

## `utf8->string`

Decode a UTF-8 bytevector (or slice) into a string.

### Parameters

- `bytevector` - A bytevector
- `start` - Optional start byte index (default 0)
- `end` - Optional exclusive end byte index (default length)

### Returns

A string decoded from the selected UTF-8 bytes. Indices are byte indices.

### Examples

```lisp
(utf8->string #u8(72 105))       ; => "Hi"
(utf8->string #u8(195 169))      ; => "é"
```

### Errors

Signals an error if the bytes are not valid UTF-8 or contain a NUL byte
(strings are NUL-terminated, so a NUL cannot be represented).

## `utf8->string-lossy`

Decode a UTF-8 bytevector into a string, replacing invalid bytes and NUL bytes
with U+FFFD.

### Parameters

- `bytevector` - A bytevector

### Returns

A string; each invalid UTF-8 sequence or NUL byte becomes the Unicode
replacement character U+FFFD.

### Examples

```lisp
(utf8->string-lossy #u8(65 255 66))   ; => "A\uFFFD B" (three characters)
(utf8->string-lossy #u8(0))           ; => "\uFFFD"
```

### Notes

This is the safe way to bring arbitrary byte data into string-based APIs
without losing the rest of the content.
