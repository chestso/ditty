# Terminal

The `terminal` library (`lisp/terminal.lisp`, loaded with
`(require 'terminal)`). It builds the higher-level terminal features —
keyboard decoding, mouse and focus events, bracketed paste, clipboard
integration, capability probes, and the event loop — on the raw-byte
primitives of the `tty` module (see the TTY category), by parsing the raw
byte sequences those primitives produce. It needs the `tty` grant; the
`ditty` CLI grants it by default.

## `terminal` library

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

### Design rules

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

### Public symbols exported from the `terminal` package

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

### Text input and UTF-8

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

### The loop contract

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

### Legacy Escape limit

A legacy (non-kitty) escape sequence is assumed to arrive in one `write`, so a
lone Escape is recognised by the absence of an immediately available
continuation byte, without a timer. A sequence split across two writes reads as
`escape` followed by text. Terminals write a sequence in one `write`, and the
kitty keyboard protocol removes the issue wherever it is supported.

## Known limitations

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
