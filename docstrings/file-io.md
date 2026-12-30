# File I/O

Streams and ports you already hold. Obtaining a file stream is
`fs:open` (the `fs` module); these operations work on the stream value
and stay in core.

File reading, writing, and loading.

## `close`

Close a file stream.

### Parameters

- `stream` - File stream object from `fs:open`

### Returns

`nil`

### Examples

```lisp
(define f (fs:open "test.txt" "r"))
(read-line f)
(close f)
```

### Notes

Always close files when done. Closing an already-closed stream is safe (no-op).

### See Also

- `fs:open` - Open file stream

## `read-line`

Read one line from file stream.

### Parameters

- `stream` - File stream object from `fs:open`

### Returns

String containing the line (without newline), or `nil` at end-of-file.

### Examples

```lisp
(define f (fs:open "test.txt" "r"))
(define line (read-line f))  ; => "first line"
(read-line f)                ; => "second line"
(read-line f)                ; => nil (EOF)
(close f)
```

### Notes

- Handles Unix (LF), Windows (CRLF), and old Mac (CR) line endings
- Returns `nil` at end-of-file
- Does not include the newline character in returned string

### See Also

- `write-line` - Write line to file
- `read-sexp` - Read S-expressions from a stream or port

## `write-line`

Write string to file stream with a trailing newline.

### Parameters

- `stream` - File stream object from `fs:open`
- `text` - String to write

### Returns

The text that was written.

### Examples

```lisp
(define f (fs:open "out.txt" "w"))
(write-line f "first line")
(write-line f "second line")
(close f)
```

### Notes

- Automatically appends the stream's EOL after the text. This is
  `"\n"` by default for write-mode streams, `"\r\n"` for CRLF streams
  (auto-detected on read, or passed explicitly to `fs:open`).
- Any `\n` inside `text` is also translated to the stream's EOL.
- Flushes output immediately.

### See Also

- `read-line` - Read line from file
- `write-string` - Write without appending a terminator

## `write-string`

Write a string to a file stream verbatim (no trailing terminator).
Any `\n` in the string is translated to the stream's stored EOL.

### Parameters

- `stream` - File stream object from `fs:open`
- `text` - String to write

### Returns

The text that was written.

### Examples

```lisp
;; Round-trip a CRLF file without double newlines at EOF:
(let* ((in (fs:open "src.txt" "r"))           ; auto-detects CRLF
       (eol (stream-eol in)))
  (close in)
  (let ((out (fs:open "dest.txt" "w" eol)))   ; inherit the style
    (write-string out "line1\nline2\n")     ; "\n" becomes "\r\n"
    (close out)))                           ; file ends with exactly one \r\n
```

### Notes

- Unlike `write-line`, does **not** append any terminator. Pair it with
  content that already ends in `\n` if you want a trailing EOL.
- Any `\n` bytes inside the text are translated to the stream's EOL,
  so an LF-internal string round-trips cleanly through a CRLF stream.
- Flushes output immediately.

### See Also

- `write-line` - Write a line with a trailing terminator
- `stream-eol` - Query the stream's EOL style
- `fs:open` - Set the EOL style explicitly

## `stream-eol`

Return the EOL style stored on a file stream.

### Parameters

- `stream` - File stream object from `fs:open`

### Returns

`"\n"` for LF streams, `"\r\n"` for CRLF streams.

### Examples

```lisp
(define f (fs:open "windows.txt" "r"))
(stream-eol f)  ; => "\r\n"  (auto-detected)
(close f)

(define g (fs:open "unix.txt" "r"))
(stream-eol g)  ; => "\n"
(close g)
```

### Notes

- On read-mode streams the EOL is auto-detected at `fs:open` time by
  peeking the first 4 KB of the file for a `\r\n` pair.
- On write-mode streams the EOL is either `"\n"` (default) or the
  explicit string passed as the third argument to `fs:open`.
- The returned value is safe to pass as the third argument of `fs:open`
  when creating a matching write stream — this is the normal pattern
  for tools that want to round-trip a file's line-ending style.

### See Also

- `fs:open` - Set the EOL explicitly via the third argument
- `write-line` / `write-string` - Both respect the stream's EOL

## `read-sexp`

Read S-expressions from a file stream or input string port, as data.

### Parameters

- `stream-or-port` - File stream or input string port. Reading a string
  port consumes its remaining source.

### Returns

Single S-expression if the source contains one, or list of all
S-expressions. Raises the reader's typed error if parsing fails.

### Examples

```lisp
(read-sexp (open-input-string "(+ 1 2) (* 3 4)"))  ; => ((+ 1 2) (* 3 4))
(read-sexp (open-input-string "(define x 10)"))    ; => (define x 10)

(define f (fs:open "math.lisp" "r"))
(read-sexp f)
(close f)
```

### Notes

- Obtaining a file stream is `fs:open` (the `fs` module); this function
  works on a stream you already hold, so it stays in core
- Returns single expr if the source has one, list if multiple

### See Also

- `fs:load` - Load and evaluate file
- `read-json` - Read JSON from a stream or string port
- `read-from-string` - Read an S-expression from a string

## `read-from-string`

Read the first S-expression from a string, as data (unevaluated).

### Parameters

- `text` - String containing Lisp source

### Returns

The first S-expression in the string. Returns `nil` if the string is
empty or contains only whitespace and comments. Raises `reader-error`
(or its child `unclosed-input`) if parsing fails.

### Examples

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

### Notes

- Only the first expression is read; any remaining text is ignored
- The result is not evaluated — pass it to `eval` to evaluate it
- Parse failures raise the reader's typed errors: `unclosed-input` for
  incomplete forms, `reader-error` for malformed ones

### See Also

- `read-sexp` - Read S-expressions from a stream or port
- `eval` - Evaluate an expression

## `read-json`

Read one JSON value from a file stream or input string port.

### Parameters

- `stream-or-port` - File stream or input string port. Reading a string
  port consumes its remaining source.

### Returns

Lisp object representing JSON:

- JSON object → hash table with string keys (nested objects nest)
- JSON array → list (`[]` is `nil`)
- JSON string → string (escapes, including `\uXXXX` surrogate pairs, decoded)
- JSON number → integer or float
- JSON true → `#t`
- JSON false/null → `nil`

Empty or whitespace-only input returns `nil`.

### Errors

Malformed input signals `reader-error` with the offending position; trailing
content after the value is an error. Nesting is capped at 256 levels. An
unpaired `\u` surrogate or an escaped NUL decodes as U+FFFD, since ditty
strings are NUL-terminated UTF-8.

### Examples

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

### See Also

- `read-sexp` - Read Lisp S-expressions from a stream or port

## `read-bytes`

Read up to N bytes from a file stream into a bytevector.

### Parameters

- `stream` - File stream object from `fs:open`
- `n` - Maximum number of bytes to read (non-negative integer)

### Returns

A bytevector containing the bytes read (length 1..N), an empty bytevector
when `n` is 0, or `nil` at end-of-file.

### Examples

```lisp
(define f (fs:open "data.bin" "rb"))
(define chunk (read-bytes f 4))   ; => #u8(97 0 98 255)
(read-bytes f 4)                  ; => nil at EOF
(close f)
```

### Notes

- Reads raw bytes with no newline or CRLF translation.
- On Windows, byte I/O switches the underlying stream to binary mode so NUL,
  0xFF and CR LF bytes round-trip unchanged.
- A short read at EOF returns a bytevector of the bytes that remained.

### Errors

Returns an error if `stream` is not a file stream, is closed, `n` is negative,
or the read fails.

## `write-bytes`

Write a bytevector's bytes to a file stream verbatim.

### Parameters

- `stream` - File stream object from `fs:open`
- `bytevector` - The bytes to write

### Returns

The bytevector that was written.

### Examples

```lisp
(define f (fs:open "data.bin" "wb"))
(write-bytes f #u8(97 0 98 255 13 10))
(close f)
```

### Notes

- Writes raw bytes with no newline or CRLF translation.
- On Windows, byte I/O switches the underlying stream to binary mode.

### Errors

Returns an error if `stream` is not a file stream, is closed, the argument is
not a bytevector, or the write fails.
