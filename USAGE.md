# Ditty Usage Guide

This guide covers the command-line tools shipped with ditty: the `ditty`
interpreter and REPL, and the `flare` syntax highlighter CLI.

For the language itself, see [LANGUAGE_GUIDE.md](LANGUAGE_GUIDE.md) and
[BUILTIN_REFERENCE.md](BUILTIN_REFERENCE.md). For build instructions, see
[CONTRIBUTING.md](CONTRIBUTING.md).

## `ditty` — Command Line Options

```bash
ditty                      # Start interactive REPL
ditty -e "CODE"            # Execute CODE and exit
ditty FILE [FILE...]       # Execute FILE(s) and exit
ditty FILE -- [ARG...]     # Run FILE with script arguments
ditty -h, --help           # Show help message
```

### Command-Line Execution

```bash
./cli/ditty -e "(+ 1 2 3)"                               # => 6
./cli/ditty -e "(map (lambda (x) (* x 2)) '(1 2 3 4 5))" # => (2 4 6 8 10)
./cli/ditty -e '(concat "hello" " " "world")'            # => "hello world"
```

Exit code is 0 on success, 1 on error.

### Running Files

```bash
./cli/ditty script.lisp
```

## REPL Mode

```bash
./cli/ditty
```

The REPL uses [nacre](https://github.com/chestso/nacre) for inline terminal
rendering — no alternate screen, output flows into the terminal's own
scrollback. Syntax highlighting is applied to the input as you type via
the Flare highlighting engine.

Features:

- **Live syntax highlighting** - Input is highlighted as you type using Flare
- **Inline rendering** - No alt-screen takeover; output appears in normal scrollback
- **Multi-line editing** - Incomplete forms get continuation lines with auto-indent
- **Eval on Enter** - Enter evaluates when the form is complete; inserts a newline otherwise
- **Input history** - Arrow keys navigate previous inputs
- **Tab completion** - Completes symbol names from the environment
- **Ctrl+C** - Aborts the current edit and starts a fresh prompt
- **Ctrl+D** - Exits the REPL on empty input; deletes char under cursor otherwise

REPL Commands:

- `/quit` - Exit the REPL
- `/load <filename>` - Load and execute a Lisp file

## `flare` — Syntax Highlighting CLI

```bash
flare FILE                        # Highlight FILE to stdout (truecolor + dracula)
flare -f 256 -s monokai FILE      # 256-color monokai
flare -l commonmark README.md    # Highlight Markdown
flare -                           # Read stdin
flare --help                      # Show options
```

Options: `-f`/`--format` (`truecolor`, `256`, `16`, `8`), `-s`/`--style`
(`dracula`, `monokai`, `github-dark`, `github-light`), `-l`/`--language`
(`auto`, `ditty`, `commonmark`/`markdown`). Auto-detection selects by file
extension.
