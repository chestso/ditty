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

## `package-save`

Save a package's own bindings to a file as valid Lisp source.

### Parameters

- `filename` - Path to write (string)
- `package` (optional) - Package name (symbol). Defaults to current package.
- `:defun` (optional) - Extract lambdas into named `defun` forms for readability.
- `:format` (optional) - Pretty-print the output (requires lisp-fmt.lisp to be loaded).

### Returns

`#t` on success.

### Examples

```lisp
(define x 42)
(package-save "my-pkg.lisp")
(package-save "math.lisp" 'math)
(package-save "my-pkg.lisp" :defun)
(package-save "math.lisp" 'math :defun)
(package-save "my-pkg.lisp" :defun :format)
```

### Notes

The output file can be loaded with `(load filename)`. Strings are also accepted
for the package name and converted to symbols internally.

With `:defun`, top-level lambdas emit as `(defun name ...)` and nested lambdas
are extracted into separate defun forms referenced by name.

With `:format`, the output is pretty-printed using `format-file` from lisp-fmt.lisp.
Load lisp-fmt.lisp first: `(load "lisp/lisp-fmt.lisp")`.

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
Host modules granted by the host (for example `dns`, `net`, `http`) succeed
here only when granted, without loading a file. Otherwise, searches load paths
for the library file, loads it (which should call `provide`), and verifies the
feature was provided.

Granted modules are not imported automatically: call their exports with a
qualified name (`net:connect`) or `(use-package 'net)` for unqualified access.

### Load Path Search Order

`require` consults the Lisp variable `*load-path*` when it is a non-empty
list of directory strings; entries are searched in list order (first match
wins). When `*load-path*` is nil (e.g. embedded use without CLI startup),
`require` falls back to the environment-derived search list below.

The CLI populates `*load-path*` at startup with, in order:

1. Directory of the entry script (so a self-contained app can `require`
   libraries sitting next to it, regardless of the current working
   directory). Only the first file's directory is added when multiple
   files are given on the command line.
2. Directories in `DITTY_LISP_PATH` (colon-separated on Unix, semicolon on Windows)
3. `$XDG_DATA_HOME/ditty/lisp/` (default: `~/.local/share/ditty/lisp/`)
4. Each dir in `$XDG_DATA_DIRS/ditty/lisp/` (default: `/usr/local/share:/usr/share`)

On Windows: `%APPDATA%\ditty\lisp\` (user) and exe-relative `..\share\ditty\lisp\` (system).

For each directory, `require` tries `<dir>/<name>.lisp` then
`<dir>/<name>/<name>.lisp`.

Mutating `*load-path*` at runtime (e.g.
`(set! *load-path* (cons "/path/to/plugins" *load-path*))`) is supported and
takes effect on the next `require` call.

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
Populated at startup by the CLI from the entry script's directory,
`DITTY_LISP_PATH`, and XDG data directories. In embedded use (no CLI) it
starts as `nil` and `require` falls back to the environment-derived search.

Mutating `*load-path*` at runtime is supported and affects subsequent
`require` calls, so an application can add plugin or per-user library
directories programmatically:

```lisp
(set! *load-path* (cons "/path/to/plugins" *load-path*))
(require 'my-plugin) ; now searches /path/to/plugins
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
