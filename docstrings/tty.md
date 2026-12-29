# TTY (tty module)

Raw mode, terminal input and output. Granted by the host with
`lisp_register_tty(L)`; the `ditty` CLI grants it by default. The
higher-level event loop, key decoding and capability probes live in the
`terminal` library (`(require 'terminal)`), built on these primitives.

## `tty:raw`

Put the terminal into raw (non-canonical) mode. Disables line buffering and
echo so that single keypresses can be read without waiting for Enter.

On Windows this enables `ENABLE_VIRTUAL_TERMINAL_INPUT` (arrow keys and other
special keys arrive as their escape sequences), clears
`ENABLE_PROCESSED_INPUT` and quick-edit, switches the console code pages to
UTF-8 for the raw session (restored by `tty:restore`), and installs a
ctrl handler that restores the console when the window closes, where no Lisp
unwind ever runs. Ctrl+C and Ctrl+Break therefore arrive as the bytes `3`
(and `0`), i.e. the keys `"C-c"` and `"C-@"`, instead of killing the process.

### Parameters

None.

### Returns

`#t` on success. Returns `#t` even if stdin is not a tty (no-op).

### Examples

```lisp
(tty:raw)
(tty:restore)
```

## `tty:restore`

Restore the terminal state saved by the most recent `tty:raw` call.
This is a no-op if raw mode was never set or if stdin is not a tty.

### Parameters

None.

### Returns

`#t`

### Examples

```lisp
(condition-case err
  (progn
    (tty:raw)
    (read-char))
  (t (tty:restore)))
```

## `tty:size`

Return the current terminal size as `(rows . cols)`.

### Parameters

None.

### Returns

A cons pair `(rows . cols)` on success, or `nil` if the size cannot be
determined.

### Examples

```lisp
(tty:size)              ; => (24 . 80)
(car (tty:size))          ; number of rows
(cdr (tty:size))          ; number of columns
```

## `tty:pixel-size`

Return the size of the terminal text area in pixels as `(width . height)`.

### Parameters

None.

### Returns

A cons pair `(width . height)` on success, or `nil` if the size cannot be
determined. This is the pixel size of the whole text area, not of one
character cell: divide by the `tty:size` columns and rows to get the cell
size. Many terminals do not report pixel dimensions (the values are 0), so
callers must handle `nil`.

### Examples

```lisp
;; Size of one character cell in pixels
(define px (tty:pixel-size))
(when px
  (let ((size (tty:size)))
    (list (floor (/ (car px) (cdr size)))     ; cell width
          (floor (/ (cdr px) (car size))))))  ; cell height
```

## `tty:tty?`

Return `#t` if both standard input and standard output are terminals.

On Windows the console is reached through the process console, not only the
std handles: a ConPTY host (VS Code and other embedders) hands the child
pipes that never carry terminal bytes, while a genuine console exists behind
`CONIN$`/`CONOUT$`. When a std handle is a pipe and the process has a
console, that console counts, so those sessions report `#t`. A deliberate
redirect (a file, `NUL`, a closed handle) does not, so redirected runs keep
reporting `nil` however they are launched.

### Parameters

None.

### Returns

`#t` when stdin and stdout are both terminals, `nil` otherwise (for example
when either stream is redirected to a file or a pipe). Use this to decide
whether terminal queries make sense: writing an escape sequence when stdout is
a file would corrupt it.

### Examples

```lisp
(when (tty:tty?)
  (princ "\033[?u"))          ; only ask a real terminal
```

## `tty:wait`

Block until input arrives, the terminal is resized, a waitable handle becomes
ready, or a timeout expires.

This is the single blocking point of an event loop: it never polls and never
sleeps, so the process uses no CPU while idle and reacts to input immediately.
It does not read any byte itself; after it returns `input`, call `tty:read-byte`.
It also accepts net connections and HTTP streams (any waitable handle), so a
terminal event loop can wait on the network and the keyboard together.

### Parameters

- `timeout-ms` - Optional non-negative integer maximum wait in milliseconds.
  Omitted or `nil` waits forever.
- `handles` - Optional list of waitable handles (net connections, HTTP
  streams). An empty or `nil` list behaves as if no handles were given.

### Returns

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

### Examples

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

### Errors

Returns an error if the timeout is neither a non-negative integer nor `nil`,
or if `handles` is not a list of waitable handles (a closed handle signals
`network-error` `:closed`). An interpreter interrupt raises an error and
clears the interrupt flag.

## `tty:input-available?`

Return `#t` if stdin has input ready to read without blocking.

### Parameters

None.

### Returns

`#t` if input is available, `nil` otherwise. Prefer `tty:wait` in an
event loop: this function is a zero-timeout poll. On Windows, only keys that
can produce input count.

### Examples

```lisp
;; Non-blocking event loop
(let loop ()
  (when (tty:input-available?)
    (handle-key (read-char)))
  (os:sleep 10)
  (loop))
```

## `tty:resized?`

Return `#t` once after each terminal resize. The flag is cleared by calling
this function, so a second call returns `nil` unless another resize occurred.

### Parameters

None.

### Returns

`#t` if the terminal was resized since the last call, `nil` otherwise. On
Windows, only real input and resize records count.

### Examples

```lisp
(when (tty:resized?)
  (redraw-screen))
```

## `tty:read-byte`

Read a single byte from standard input.

The byte is the UTF-8 encoding of typed input, not a character: a non-ASCII
key arrives as several bytes. The `terminal` library's decoder reassembles
them (see "Text input and UTF-8"); use `tty:read-byte` directly only when raw
bytes are what you want. On Windows the read is byte-exact for any typed
character (UTF-8 is built from the console's UTF-16 key records) and honours
redirected stdin.

### Parameters

None.

### Returns

An integer in the range 0-255, or `nil` on end-of-file.

### Examples

```lisp
(tty:raw)
(define b (tty:read-byte))     ; wait for a keypress
(tty:restore)
```

## `tty:read-byte-timeout`

Read a single byte from standard input, waiting at most the given number of
milliseconds.

### Parameters

- `milliseconds` - Maximum time to wait for input

### Returns

An integer in the range 0-255, or `nil` if the timeout expires or EOF is
reached.

On Windows a redirected stdin still honours the timeout: a pipe is polled
(`PeekNamedPipe`) until a byte, the timeout, or a broken pipe; a file or
character device reads directly, and those handles never stall.

### Examples

```lisp
;; Non-blocking event loop
(let loop ()
  (define b (tty:read-byte-timeout 50))
  (when b (handle-input b))
  (loop))
```

### Errors

Returns an error if the timeout is not a non-negative integer.

## `tty:write`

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

### Parameters

- `string` - The text to write, escape sequences included

### Returns

`string`, like `princ`.

### Examples

```lisp
(tty:write (concat "\033[?2026h" frame "\033[?2026l"))
```

### Errors

Returns an error if the argument is not a string, or if the write fails (for
example when the terminal has gone away).
