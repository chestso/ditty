# Terminal

Terminal primitives. These functions provide the minimal
OS-level support needed for interactive terminal applications: raw mode, byte
input, unbuffered output, size, resize notification, and a blocking wait that
an event loop can build on. The higher-level features (keyboard decoding, mouse and focus events,
bracketed paste, clipboard integration, capability probes, and the event loop
itself) are implemented in the `terminal.lisp` library by parsing the raw byte
sequences produced by these primitives.

## `terminal` library

The `terminal.lisp` library is a proper Ditty module. It lives in its own
`terminal` package, exports a public API, and registers itself via `provide`
so it can be loaded with `require`:

```lisp
(require 'terminal)
(use-package 'terminal)

(terminal-event-loop
  (lambda (ev)
    (cond ((terminal-key-event? ev) (princ (terminal-key-name ev)))
          ((eq? (cdr (assoc 'type ev)) 'resize) (redraw))))
  '((:mouse . #t) (:tick-ms 100)))
```

### Design rules

- **No blocking waits, no polling.** The loop blocks in exactly one place,
  `terminal-wait`, which wakes on input, resize, a ready handle, or the next
  timer deadline. It never calls `sleep` and never spins on
  `terminal-input-available-p`.
- **Escape is not guessed with a timeout.** A lone Escape is detected because
  no continuation byte is already available, and the kitty keyboard protocol
  (flag 1, "disambiguate") makes Escape arrive as `ESC [ 27 u`. No timer is
  involved.
- **Queries are events too.** Inside the loop, capability replies arrive as
  `reply` events. The blocking `terminal-query` exists only for plain scripts.
- **Errors unwind to the loop.** An error raised by the handler, the event
  reader, `terminal-wait` or `:on-start` unwinds the loop (running its
  cleanups) to the loop's own `condition-case`, which returns the error
  object. The loop never prints an error and never exits the process.

### Public symbols exported from the `terminal` package

- `terminal-read-event`, `terminal-read-escape-sequence`,
  `terminal-make-decoder`
- `terminal-key-event?`, `terminal-key-name`, `terminal-key-code`,
  `terminal-key-text`, `terminal-key-mods`
- `terminal-reply-event?`, `terminal-parse-csi-reply`
- `terminal-mouse-event?`, `terminal-focus-event?`
- `terminal-paste-start?`, `terminal-paste-end?`
- `terminal-enable-mouse`, `terminal-disable-mouse`
- `terminal-enable-focus-events`, `terminal-disable-focus-events`
- `terminal-enable-bracketed-paste`, `terminal-disable-bracketed-paste`
- `terminal-set-clipboard`, `terminal-request-clipboard`
- `terminal-enter-alt-screen`, `terminal-exit-alt-screen`,
  `terminal-hide-cursor`, `terminal-show-cursor`
- `terminal-enable-autowrap`, `terminal-disable-autowrap`
- `terminal-push-keyboard-flags`, `terminal-pop-keyboard-flags`,
  `terminal-query-keyboard-flags`
- `terminal-call-with-raw`, `terminal-event-loop`
- `terminal-env-capabilities`, `terminal-capabilities-from-replies`,
  `terminal-capabilities`, `terminal-query`

Internal helpers are not exported and can only be accessed via the private
`terminal::` package syntax (for example, `terminal::terminal-last`).

### Event shapes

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
| `capabilities` | `caps` (the alist from `terminal-capabilities-from-replies`)                                            |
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
final `"y"`, and `intermediates` `"$"`. `terminal-parse-csi-reply` returns the
same as an optional fourth element, `("?" (2026 2) "y" "$")`; replies without
intermediates stay three-element triples.

### Text input and UTF-8

Keyboard input is UTF-8 text, so the parser works on Unicode scalar values:
an incremental decoder sits under the existing ESC/CSI/SS3/OSC grammar and
turns the byte stream into code points before any sequence logic sees it.
Every sequence byte is below 0x80, so the grammar itself is unchanged, and
OSC payloads (titles, clipboard replies) carry real characters rather than
Latin-1 lookalikes.

Decoding is split-safe: `terminal-make-decoder` returns a mutable decoder,
and `(terminal-read-event READ-BYTE [DECODER])` keeps its state when the byte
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

### The loop contract

`(terminal-event-loop HANDLER [OPTS])` calls `HANDLER` with one event per call
and returns `nil` after a clean stop or stdin EOF, or the error object.

`OPTS` is an alist:

- Session modes (`:mouse`, `:focus`, `:paste`, `:alt-screen`,
  `:hide-cursor`, `:no-wrap`), all off by default, applied through
  `terminal-call-with-raw`. `:no-wrap` turns autowrap off, so a line longer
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
  HTTP streams) to wait on alongside stdin. It is called before every wait, so
  the handler or `:on-idle` can open and close connections. Each ready handle
  is delivered as a `handle-ready` event with the handle in its `handle`
  field, one event per ready handle, in input order.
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

`terminal-call-with-raw` tracks nesting with its own depth counter, so only
the outermost session calls `set-terminal-raw`/`restore-terminal`. Code that
calls `set-terminal-raw` directly bypasses the counter.

### Legacy Escape limit

A legacy (non-kitty) escape sequence is assumed to arrive in one `write`, so a
lone Escape is recognised by the absence of an immediately available
continuation byte, without a timer. A sequence split across two writes reads as
`escape` followed by text. Terminals write a sequence in one `write`, and the
kitty keyboard protocol removes the issue wherever it is supported.

## `sleep`

Suspend execution for the given number of milliseconds.

### Parameters

- `milliseconds` - Non-negative integer duration

### Returns

`#t`

### Examples

```lisp
(sleep 100)                  ; pause for 100ms
(let ((start (current-time-ms)))
  (sleep 50)
  (- (current-time-ms) start)) ; => ~50
```

### Errors

Returns an error if the argument is not an integer or is negative.

## `set-terminal-raw`

Put the terminal into raw (non-canonical) mode. Disables line buffering and
echo so that single keypresses can be read without waiting for Enter.

On Windows this enables `ENABLE_VIRTUAL_TERMINAL_INPUT` (arrow keys and other
special keys arrive as their escape sequences), clears
`ENABLE_PROCESSED_INPUT` and quick-edit, switches the console code pages to
UTF-8 for the raw session (restored by `restore-terminal`), and installs a
ctrl handler that restores the console when the window closes, where no Lisp
unwind ever runs. Ctrl+C and Ctrl+Break therefore arrive as the bytes `3`
(and `0`), i.e. the keys `"C-c"` and `"C-@"`, instead of killing the process.

### Parameters

None.

### Returns

`#t` on success. Returns `#t` even if stdin is not a tty (no-op).

### Examples

```lisp
(set-terminal-raw)
(restore-terminal)
```

## `restore-terminal`

Restore the terminal state saved by the most recent `set-terminal-raw` call.
This is a no-op if raw mode was never set or if stdin is not a tty.

### Parameters

None.

### Returns

`#t`

### Examples

```lisp
(condition-case err
  (progn
    (set-terminal-raw)
    (read-char))
  (t (restore-terminal)))
```

## `terminal-size`

Return the current terminal size as `(rows . cols)`.

### Parameters

None.

### Returns

A cons pair `(rows . cols)` on success, or `nil` if the size cannot be
determined.

### Examples

```lisp
(terminal-size)              ; => (24 . 80)
(car (terminal-size))          ; number of rows
(cdr (terminal-size))          ; number of columns
```

## `terminal-pixel-size`

Return the size of the terminal text area in pixels as `(width . height)`.

### Parameters

None.

### Returns

A cons pair `(width . height)` on success, or `nil` if the size cannot be
determined. This is the pixel size of the whole text area, not of one
character cell: divide by the `terminal-size` columns and rows to get the cell
size. Many terminals do not report pixel dimensions (the values are 0), so
callers must handle `nil`.

### Examples

```lisp
;; Size of one character cell in pixels
(define px (terminal-pixel-size))
(when px
  (let ((size (terminal-size)))
    (list (floor (/ (car px) (cdr size)))     ; cell width
          (floor (/ (cdr px) (car size))))))  ; cell height
```

## `terminal-tty-p`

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
(when (terminal-tty-p)
  (princ "\033[?u"))          ; only ask a real terminal
```

## `terminal-wait`

Block until input arrives, the terminal is resized, a waitable handle becomes
ready, or a timeout expires.

This is the single blocking point of an event loop: it never polls and never
sleeps, so the process uses no CPU while idle and reacts to input immediately.
It does not read any byte itself; after it returns `input`, call `read-byte`.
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
  `read-byte` reports as `nil`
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
(set-terminal-raw)
(let loop ()
  (let ((why (terminal-wait)))
    (cond ((eq? why 'resize) (redraw))
          ((eq? why 'input)
           (let ((b (read-byte)))
             (when b (handle-byte b))))
          (#t nil))
    (loop)))

;; Wait for stdin, resize, and a connection together.
(define ready (terminal-wait 1000 (list conn)))
```

### Errors

Returns an error if the timeout is neither a non-negative integer nor `nil`,
or if `handles` is not a list of waitable handles (a closed handle signals
`network-error` `:closed`). An interpreter interrupt raises an error and
clears the interrupt flag.

## `terminal-input-available-p`

Return `#t` if stdin has input ready to read without blocking.

### Parameters

None.

### Returns

`#t` if input is available, `nil` otherwise. Prefer `terminal-wait` in an
event loop: this function is a zero-timeout poll. On Windows, only keys that
can produce input count.

### Examples

```lisp
;; Non-blocking event loop
(let loop ()
  (when (terminal-input-available-p)
    (handle-key (read-char)))
  (sleep 10)
  (loop))
```

## `terminal-resized-p`

Return `#t` once after each terminal resize. The flag is cleared by calling
this function, so a second call returns `nil` unless another resize occurred.

### Parameters

None.

### Returns

`#t` if the terminal was resized since the last call, `nil` otherwise. On
Windows, only real input and resize records count.

### Examples

```lisp
(when (terminal-resized-p)
  (redraw-screen))
```

## `read-byte`

Read a single byte from standard input.

The byte is the UTF-8 encoding of typed input, not a character: a non-ASCII
key arrives as several bytes. The `terminal` library's decoder reassembles
them (see "Text input and UTF-8"); use `read-byte` directly only when raw
bytes are what you want. On Windows the read is byte-exact for any typed
character (UTF-8 is built from the console's UTF-16 key records) and honours
redirected stdin.

### Parameters

None.

### Returns

An integer in the range 0-255, or `nil` on end-of-file.

### Examples

```lisp
(set-terminal-raw)
(define b (read-byte))     ; wait for a keypress
(restore-terminal)
```

## `read-byte-timeout`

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
  (define b (read-byte-timeout 50))
  (when b (handle-input b))
  (loop))
```

### Errors

Returns an error if the timeout is not a non-negative integer.

## `terminal-write`

Write a string to standard output with as few `write(2)` calls as possible.

`princ` goes through stdio, which is line-buffered on a terminal with a small
buffer (1024 bytes on Linux): a long string is cut into several writes, and a
string holding a newline is cut at the newline. A screen frame written that way
reaches the terminal in pieces, which can show as flicker.
`terminal-write` flushes anything stdio still holds, then writes the whole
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
(terminal-write (concat "\033[?2026h" frame "\033[?2026l"))
```

### Errors

Returns an error if the argument is not a string, or if the write fails (for
example when the terminal has gone away).

## Known limitations

- On Windows, `terminal-pixel-size` returns `nil`: classic consoles expose no
  portable pixel dimensions. A terminal that answers the `CSI 14t` query
  (Windows Terminal does) still fills `pixel-size` in the `terminal`
  library's capabilities.
- An MSYS2/Cygwin shell feeds ditty through its own pty pipes, so `terminal`
  runs in its non-tty mode there (no raw mode, line-based input). Run ditty
  from cmd, PowerShell, Windows Terminal or a classic console window for
  interactive terminal applications.
- `terminal-wait` waits on the console and the stdin pipe together, so a
  process that has both a console and a deliberately piped stdin receives
  keyboard events from the console alongside the piped bytes. Uncommon, and
  benign: the piped bytes arrive either way.
- Legacy (non-kitty) Escape detection assumes a sequence arrives in one
  `write`; a split sequence reads as `escape` plus text.
- The capability probe only handles CSI replies; kitty graphics (APC) and
  XTVERSION (DCS) replies are ignored.
