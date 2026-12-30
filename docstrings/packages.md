# Packages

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

## `in-package`

Create or switch the current package. Definitions made at top level belong to
this package. Switching to a sealed package (`core` or a host module) is
allowed, but `define` and `set!` in it signal `package-error`.

### Parameters

- `name` - Package name (symbol). Strings also accepted for convenience.

### Returns

The package name as a symbol.

### Examples

```lisp
(in-package 'math)
(in-package 'user)
```

## `current-package`

Return the current package name as a symbol.

### Examples

```lisp
(current-package) ; => user
```

## `package-symbols`

Return an alist of the named package's own bindings (private and exported).

### Parameters

- `name` - Package name (symbol). Strings also accepted for convenience.

### Returns

An alist of `(symbol . value)` pairs.

### Examples

```lisp
(package-symbols 'user) ; => ((x . 42) ...)
```

## `list-packages`

Return a list of distinct package names as symbols.

### Examples

```lisp
(list-packages) ; => (core user)
```

## `provide`

Register a feature as loaded by adding it to `*features*`.

Calling `provide` multiple times with the same feature is idempotent —
the feature is only added once.

### Parameters

- `feature` - Feature name (symbol). Strings also accepted.

### Returns

The feature symbol.

### Examples

```lisp
(provide 'mylib)
(provide "mylib") ; string also accepted
```

## `require`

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

### Load Path Search Order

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

### Parameters

- `feature` - Feature name (symbol). Strings also accepted.

### Returns

The feature symbol on success.

### Errors

- If the library file cannot be found.
- If the file loads but does not call `(provide 'feature)` for the expected feature.

### Examples

```lisp
(require 'mylib)
(require "mylib") ; string also accepted
```

### Notes

`require` saves and restores `*package*`, so a library's `in-package` does not
leak to the caller. Transitive dependencies work naturally: if `mylib` calls
`(require 'utils)` at its top, loading `mylib` automatically pulls in `utils`.

## `provided?`

Check if a feature has been provided (is in `*features*`).

### Parameters

- `feature` - Feature name (symbol). Strings also accepted.

### Returns

`#t` if the feature is loaded, `nil` otherwise.

### Examples

```lisp
(provided? 'mylib) ; => #t if (provide 'mylib) or (require 'mylib) was called
(provided? 'nonexistent) ; => nil
```

## `export`

Mark symbols as exported from the current package.

Exported symbols are the public API of a package; reachable from other
packages as `pkg:name` and imported by `use-package`. Non-exported names are
private: they require `pkg::name` qualified access and are not imported.

Names are private unless exported. `export` signals `package-error` in a
sealed package.

### Parameters

- `symbol` ... - One or more quoted symbols to export.

### Returns

`#t` on success.

### Examples

```lisp
(in-package 'mylib)
(export 'greet 'farewell)
(defun greet (name) (concat "Hello, " name))
(defun farewell (name) (concat "Goodbye, " name))
(defun internal-helper () "secret") ; not exported
(provide 'mylib)
```

## `package-exports`

Return the list of exported symbols for a package.

### Parameters

- `name` - Package name (symbol). Strings also accepted.

### Returns

A list of exported symbols, or `nil` if no explicit exports were set.

### Examples

```lisp
(package-exports 'mylib) ; => (greet farewell)
(package-exports 'core) ; => nil (no explicit exports)
```

### Notes

Returns `nil` when no `export` has been called for the package. In this case,
`use-package` treats all bindings as exported (Emacs Lisp convention).

## `use-package`

Add a package to the current package's use list.

After `use-package`, the source package's exported symbols resolve unqualified
in the current package (after its own bindings and before `core`). Bindings
are resolved live, not copied. Non-exported names remain accessible only via
`pkg::name`.

### Parameters

- `name` - Package name (symbol). Strings also accepted.

### Returns

`#t` on success. Using the same package twice is idempotent.

### Errors

- `package-error` if the named package does not exist.
- `package-error` if an exported name conflicts with an own binding or an
  already-used package's export.
- `package-error` in a sealed current package.

### Examples

```lisp
(require 'mylib)
(use-package 'mylib)
(greet "World") ; now accessible unqualified
(mylib::internal-helper) ; private names still need pkg::name
```

## `*features*`

A list of loaded feature symbols. Updated by `provide` and checked by `require`.
Initially `nil`.

```lisp
*features* ; => (mylib utils lisp-fmt)
```

## `*load-path*`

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

## `*command-line-args*`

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

## Package Aliases

The following aliases are defined in the standard library for tab-completion discoverability. They resolve to the same function via `defalias`.

- `package-set` - Alias for `in-package`
- `package-current` - Alias for `current-package`
- `package-list` - Alias for `list-packages`
