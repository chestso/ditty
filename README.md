# Ditty Lisp

**Homepage:** <https://chest.so/ditty/>

An embeddable Lisp interpreter library and syntax highlighter written in C. This
implementation follows traditional Lisp naming conventions and provides a REPL
for testing and demonstration.

## Documentation

- **[Language Guide](LANGUAGE_GUIDE.md)** — Conceptual guide covering evaluation, special forms, macros, conventions, and more
- **[Built-in Function Reference](BUILTIN_REFERENCE.md)** — Auto-generated per-function documentation with parameters, return values, and examples
- **[Usage Guide](USAGE.md)** — Command-line tools, the interactive REPL, and the `flare` syntax highlighter CLI
- **[Embedding Guide](EMBEDDING.md)** — C API reference, object representation, Boehm GC rules, and the Flare highlighting API
- **[HTTP Stack Design Draft](HTTP_STACK.md)** — goals, decisions, and current design of the async HTTP(S) client
- **[Contributing Guide](CONTRIBUTING.md)** — Build instructions, test suite, code conventions, and architecture

## Overview

- **Embeddable C library** — `libditty.a` has no dependency on the terminal UI and can be linked into any C project
- **Lisp language** — Lexical scoping, tail call optimization, macros, packages, libraries, a condition system, and PCRE2 regexes
- **Syntax highlighting** — Flare, a runtime-driven highlighting module with Lisp and CommonMark lexers, four built-in styles, and a `flare` CLI
- **HTTP(S) client** — callback-driven, non-blocking HTTP/1.1 with gzip/deflate, redirects and mbedTLS (optional)
- **Interactive REPL** — Inline terminal REPL with live highlighting, multi-line editing, auto-indent, history, and completion
- **Emacs major mode** — `ditty-mode.el` for editing ditty source

## Example

```lisp
(defun square (n) (* n n))
(square 5)                           ; => 25
```

## Building

```bash
./autogen.sh
mkdir build && cd build
../configure
make -j$(nproc)
```

See **[CONTRIBUTING.md](CONTRIBUTING.md)** for prerequisites, build modes,
Windows instructions, installation, and the test suite.

## Authors

- Thomas Christensen

## Credits

Third-party libraries ditty builds against, all under permissive licenses:

- [Boehm GC](https://github.com/ivmai/bdwgc) — conservative garbage collector used for automatic memory management
- [PCRE2](https://github.com/PCRE2Project/pcre2) — regular expression engine
- [mbedTLS](https://github.com/Mbed-TLS/mbedtls) — optional TLS backend for the HTTP client (all platforms)

## License

[MIT License](COPYING)
