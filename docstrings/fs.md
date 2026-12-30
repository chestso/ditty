# Filesystem (fs module)

Files and directories. Granted by the host with `lisp_register_fs(L)`; the
`ditty` CLI grants it by default. A core-only interpreter has no way to
open a file or inspect the filesystem. Working with a stream you already
hold (`close`, `read-line`, `write-string`, `read-bytes`, ...) stays in
core — see the File I/O category.

## `fs:open`

Open a file for reading or writing.

### Parameters

- `filename` - Path to file (string)
- `mode` - Optional mode: `"r"` (read, default), `"w"` (write), `"a"` (append).
  A `"b"` suffix (`"rb"`, `"wb"`, `"ab"`) is accepted and passed to `fopen`:
  on Windows it disables CRLF translation; on POSIX it changes nothing.
  Use binary modes with `read-bytes`/`write-bytes` so arbitrary bytes
  survive.
- `eol` - Optional explicit end-of-line style: `"\n"` or `"\r\n"`.
  If omitted, read-mode streams auto-detect the EOL by peeking up to
  4 KB of the file; write-mode streams default to `"\n"`.

### Returns

File stream object for use with `read-line`, `write-line`, `write-string`,
`close`, etc. Returns error if file cannot be opened.

### Examples

```lisp
(define f (fs:open "test.txt" "r"))          ; Open for reading, auto-detect EOL
(define f (fs:open "out.txt" "w"))           ; Open for writing, defaults to LF
(define f (fs:open "out.txt" "w" "\r\n"))    ; Open for writing with CRLF
(define f (fs:open "log.txt" "a"))           ; Open for appending
```

### Notes

- Always close files with `(close stream)` when done. Files are not auto-closed.
- The EOL style is stored on the stream and drives `write-line` and
  `write-string`: both translate any `\n` in their input to the stored
  EOL, Emacs-Lisp-style.

### See Also

- `close` - Close file stream
- `read-line` - Read line from file
- `write-line` - Write line to file
- `write-string` - Write string verbatim (with EOL translation)
- `stream-eol` - Query the stream's current EOL style

## `fs:delete`

Delete a file from filesystem. Refuses to delete directories — use `fs:delete-directory` instead.

### Parameters

- `filename` - Path to file (string)

### Returns

`nil` on success, error if deletion fails.

### Examples

```lisp
(fs:delete "temp.txt")  ; => nil
(fs:delete "/no/such/file")  ; => Error: ...
```

### Notes

Permanent operation - deleted files cannot be recovered.
If the path is a directory, an error is raised directing you to `fs:delete-directory`.

### Errors

Returns error with system message if deletion fails (permission denied, file not found, is a directory, etc.)

### See Also

- `fs:delete-directory` - Delete a directory

## `fs:load`

Load and evaluate Lisp file.

### Parameters

- `filename` - Path to Lisp file (string)

### Returns

Result of last expression in file, or error if load fails.

### Examples

```lisp
(fs:load "utils.lisp")       ; Load utility functions
(fs:load "~/.lisprc")         ; Load config file
```

### Notes

- Evaluates all expressions in file sequentially
- Returns value of last expression
- File must be valid Lisp syntax
- Definitions are added to current environment
- Use `fs:expand` to handle `~/` in paths

### See Also

- `read-sexp` - Read without evaluating
- `fs:expand` - Expand `~/` paths

## `fs:read-file`

Read an entire file as exact bytes, preserving every byte including NUL,
0xFF and carriage returns.

### Parameters

- `filename` - Path to file (string)

### Returns

A bytevector with the exact file contents (no newline normalisation).

### Errors

Signals `file-error` if the file cannot be opened or read.

### Examples

```lisp
(fs:read-file "unix.txt")     ; => #u8(108 105 110 101 49 10 ...)
(fs:read-file "windows.txt")  ; => bytes with 13 10 pairs preserved
(utf8->string-lossy (fs:read-file "note.txt"))  ; text, decoded lossily
```

### Notes

- Unlike `read-line`, this preserves CRLF sequences — useful for tools
  that need to detect or round-trip the original line-ending style.
- Opens the file in binary mode; the result is a bytevector, so binary
  files round-trip exactly. Decode text with `utf8->string` (strict) or
  `utf8->string-lossy`.
- Reads the entire file into memory; avoid on very large files.

### See Also

- `fs:write-file` - Write a string or bytevector to a file
- `read-line` - Read line by line with newline normalisation
- `read-bytes` - Read bytes from an open stream

## `fs:home-directory`

Get the user's home directory path.

### Parameters

None.

### Returns

String with home directory path, or `nil` if home directory cannot be determined.

### Examples

```lisp
(fs:home-directory)                    ; => "/home/alice" (Unix)
(fs:home-directory)                    ; => "C:\\Users\\Alice" (Windows)

; Use in paths
(define config-dir (concat (fs:home-directory) "/.config"))
; => "/home/alice/.config"
```

### Platform Behavior

- **Unix/Linux/macOS**: Uses `$HOME` environment variable
- **Windows**: Uses `%USERPROFILE%` or `%HOMEDRIVE%%HOMEPATH%`

### See Also

- `fs:expand` - Expand `~/` prefix in paths

## `fs:expand`

Expand `~/` prefix in file paths to the user's home directory.

### Parameters

- `path` - File path (string), may start with `~/`

### Returns

String with expanded path (if path starts with `~/`), or original string (if path does not start with `~/`).

### Examples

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

### Notes

- Detects `~/` at start of path
- Replaces `~/` with home directory from `fs:home-directory`
- Handles cross-platform path separators
- Works with both forward and backslashes after `~`

### Errors

Returns error if:

- Home directory cannot be determined
- Argument is not a string

### Use Cases

- Reading/writing user configuration files
- Loading user-specific scripts
- Saving data to user directories
- Cross-platform file operations

### See Also

- `fs:home-directory` - Get home directory path
- `fs:open` - Open file
- `fs:load` - Load Lisp file

## `fs:data-directory`

Return the platform-specific user data directory for an application.

### Parameters

- `app` - Application name (string)

### Returns

String path. Does not create the directory.

### Platform Behavior

- **Linux/macOS**: `$XDG_DATA_HOME/app` or `~/.local/share/app`
- **Windows**: `%LOCALAPPDATA%\app` or `%APPDATA%\app`

### Examples

```lisp
(fs:data-directory "my-app")  ; => "/home/alice/.local/share/my-app"
(fs:mkdir (fs:data-directory "my-app"))  ; create it if needed
```

### See Also

- `fs:config-directory` - Get platform config directory
- `fs:mkdir` - Create directories
- `os:getenv` - Read environment variables

## `fs:config-directory`

Return the platform-specific user config directory for an application.

### Parameters

- `app` - Application name (string)

### Returns

String path. Does not create the directory.

### Platform Behavior

- **Linux/macOS**: `$XDG_CONFIG_HOME/app` or `~/.config/app`
- **Windows**: `%APPDATA%\app`

### Examples

```lisp
(fs:config-directory "my-app")  ; => "/home/alice/.config/my-app"
(fs:mkdir (fs:config-directory "my-app"))  ; create it if needed
```

### See Also

- `fs:data-directory` - Get platform data directory
- `fs:mkdir` - Create directories
- `os:getenv` - Read environment variables

## `fs:exists?`

Check if a file or directory exists.

### Parameters

- `path` - File path (string)

### Returns

#t if path exists, nil otherwise.

### Examples

```lisp
(fs:exists? "/tmp")          ; => #t
(fs:exists? "/no/such/path") ; => nil
```

## `fs:mkdir`

Create a directory and all parent directories (like mkdir -p).

### Parameters

- `path` - Directory path (string)

### Returns

#t on success. Succeeds silently if directory already exists.

### Examples

```lisp
(fs:mkdir "/tmp/my-app/data")  ; creates /tmp/my-app and /tmp/my-app/data
(fs:mkdir (fs:data-directory "my-app"))  ; create app data dir
```

### See Also

- `fs:data-directory` - Get platform data directory
- `fs:config-directory` - Get platform config directory
- `fs:exists?` - Check if path exists

## `fs:delete-directory`

Delete a directory. Like Emacs Lisp's `fs:delete-directory`.

### Parameters

- `path` - Directory path (string)
- `:recursive` - Optional keyword; if present, delete directory and all its contents

### Returns

`nil` on success, error if deletion fails.

### Examples

```lisp
(fs:delete-directory "/tmp/empty-dir")                  ; remove empty directory
(fs:delete-directory "/tmp/parent-dir" :recursive)     ; remove directory and all contents
```

### Notes

Without `:recursive`, only empty directories can be removed (like `rmdir`).
With `:recursive`, the directory and all files and subdirectories inside it are deleted.
Use `fs:delete` for files — `fs:delete` will refuse to delete directories.

### Errors

- Error if path is not a directory
- Error if directory is not empty and `:recursive` is not specified
- Error if deletion fails (permission denied, etc.)

### See Also

- `fs:delete` - Delete a file
- `fs:mkdir` - Create a directory
- `fs:exists?` - Check if path exists

## `fs:directory?`

Check if a path is a directory.

### Parameters

- `path` - File path (string)

### Returns

`#t` if path is a directory, nil otherwise (or if path doesn't exist).

### Examples

```lisp
(fs:directory? "/tmp")          ; => #t
(fs:directory? "/etc/passwd")   ; => nil
(fs:directory? "/no/such/path") ; => nil
```

## `fs:temp-directory`

Return the directory used for temporary files. Emacs Lisp style.

### Parameters

None.

### Returns

String with the system temporary directory path.

### Platform Behavior

- **Unix/Linux/macOS**: `$TMPDIR` environment variable, or `/tmp` if unset
- **Windows**: `GetTempPath()` (checks `%TEMP%`, `%TMP%`, `%USERPROFILE%` in order)

### Examples

```lisp
(fs:temp-directory)  ; => "/tmp" (Unix)
(fs:temp-directory)  ; => "C:\\Users\\Alice\\AppData\\Local\\Temp" (Windows)

;; Use with fs:make-temp-file for explicit temp path
(define tmp (fs:make-temp-file "myapp-"))
```

### See Also

- `fs:make-temp-file` - Create a unique temporary file or directory

## `fs:make-temp-file`

Create a unique temporary file (or directory) and return its path. Emacs Lisp style.

The file or directory is created atomically with a unique name derived from the given prefix. The caller is responsible for deleting the file or directory when done (using `fs:delete` or `fs:delete-directory`).

### Parameters

- `prefix` - String prefix for the generated name (may be empty)
- `:directory` - Optional keyword; if present, create a directory instead of a file

### Returns

String with the path to the created file or directory.

### Examples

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

### Notes

- The returned path includes the system temp directory prefix from `fs:temp-directory`
- On Unix, files are created with `0600` permissions and directories with `0700`
- The caller must clean up the created file or directory

### Errors

Returns error if:

- No prefix argument is provided
- Prefix is not a string
- Temp file or directory cannot be created (permissions, disk full, etc.)

### See Also

- `fs:temp-directory` - Get the system temp directory
- `fs:delete` - Delete a file
- `fs:delete-directory` - Delete a directory

## `fs:current-directory`

Return the current working directory. Racket style.

### Parameters

None.

### Returns

String with the current working directory path.

### Platform Behavior

- **Unix/Linux/macOS**: Standard `getcwd()` system call
- **Windows**: `GetCurrentDirectoryA()` (ANSI path)

### Examples

```lisp
(fs:current-directory)  ; => "/home/user/projects"
(fs:current-directory)  ; => "C:\\Users\\Alice\\Projects" (Windows)
```

### See Also

- `fs:home-directory` - Get home directory (platform-specific)
- `fs:config-directory` - Get config directory (platform-specific)
- `fs:data-directory` - Get data directory (platform-specific)
- `*load-pathname*` - Get path of currently loading file

## `fs:save-package`

Save a package's own bindings to a file as valid Lisp source.

### Parameters

- `filename` - Path to write (string)
- `package` (optional) - Package name (symbol). Defaults to current package.
- `:defun` (optional) - Extract lambdas into named `defun` forms for readability.
- `:format` (optional) - Pretty-print the output (requires `(require 'lisp-fmt)` first).

### Returns

`#t` on success.

### Examples

```lisp
(define x 42)
(fs:save-package "my-pkg.lisp")
(fs:save-package "math.lisp" 'math)
(fs:save-package "my-pkg.lisp" :defun)
(fs:save-package "math.lisp" 'math :defun)
(fs:save-package "my-pkg.lisp" :defun :format)
```

### Notes

The output file can be loaded with `(fs:load filename)`. Strings are also accepted
for the package name and converted to symbols internally.

With `:defun`, top-level lambdas emit as `(defun name ...)` and nested lambdas
are extracted into separate defun forms referenced by name.

With `:format`, the output is pretty-printed using `lisp-fmt:format-file`
from the `lisp-fmt` library.
Load lisp-fmt.lisp first: `(fs:load "lisp/lisp-fmt.lisp")`.

## `fs:write-file`

Write a string (its UTF-8 bytes, without the terminating NUL) or a
bytevector to a file, replacing its contents. Binary: no EOL translation.

### Parameters

- `path` - File path (string).
- `data` - String or bytevector.

### Returns

`#t` on success.

### Errors

Signals `file-error` when the file cannot be opened or written.

### Examples

```lisp
(fs:write-file "out.bin" #u8(0 255 13 10))
(fs:write-file "note.txt" "hello\n")
```

## `fs:add-load-path`

Prepend a directory to the host-owned library load path. This is the
Lisp-level extension point: `require` searches `*load-path*`, which Lisp
code can read but not `set!`.

### Parameters

- `dir` - Directory path (string).

### Returns

The new `*load-path*` list.

### Examples

```lisp
(fs:add-load-path "/opt/my-app/plugins")
(require 'my-plugin)
```

### Notes

The host sets the initial path with `lisp_set_load_path`. The `ditty` CLI
derives it from `DITTY_LISP_PATH` and the platform data directories, and
prepends the entry script's directory.
