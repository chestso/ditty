# Path Names

Pure path-name manipulation and the platform identifier. These reach
nothing, so they stay in core; touching the filesystem itself is the
`fs` module.

Path expansion, environment variables, and filesystem operations.

## `file-name-directory`

Return the directory part of a path.

### Parameters

- `path` - File path (string)

### Returns

String with the directory component including the trailing separator, or `nil` if the path has no directory component.

### Examples

```lisp
(file-name-directory "/home/user/file.txt")  ; => "/home/user/"
(file-name-directory "file.txt")             ; => nil
```

### See Also

- `directory-file-name` - Emacs alias for `file-name-directory`
- `file-name-nondirectory` - Get the filename component

## `directory-file-name`

Emacs alias for `file-name-directory`. Return the directory part of a path.

### Parameters

- `path` - File path (string)

### Returns

String with the directory component including the trailing separator, or `nil` if the path has no directory component.

### Examples

```lisp
(directory-file-name "/home/user/file.txt")  ; => "/home/user/"
(directory-file-name "file.txt")             ; => nil
```

## `file-name-nondirectory`

Return the filename component of a path.

### Parameters

- `path` - File path (string)

### Returns

String with the filename component after the last separator. Returns empty string if the path ends with a separator.

### Examples

```lisp
(file-name-nondirectory "/home/user/file.txt")  ; => "file.txt"
(file-name-nondirectory "file.txt")             ; => "file.txt"
(file-name-nondirectory "/home/user/")            ; => ""
```

### See Also

- `file-name-directory` - Get the directory component
- `directory-file-name` - Emacs alias for `file-name-directory`

Test whether a path is a directory.

### Parameters

- `path` - File or directory path (string)

### Returns

`#t` if the path exists and is a directory, `nil` otherwise (including if the path does not exist or is a regular file).

### Examples

```lisp
(fs:directory? "/tmp")            ; => #t
(fs:directory? "/etc/hosts")      ; => nil (regular file)
(fs:directory? "/no/such/path")   ; => nil (does not exist)

; Use to check before calling delete-directory
(if (fs:directory? path)
    (fs:delete-directory path :recursive)
    (fs:delete path))
```

### See Also

- `fs:exists?` - Check if path exists (file or directory)
- `fs:delete-directory` - Delete a directory
- `fs:mkdir` - Create a directory

## `system-type`

Return a symbol identifying the operating system family. Emacs Lisp style.

### Parameters

None.

### Returns

Symbol identifying the OS:

| Symbol       | Platform                             |
| ------------ | ------------------------------------ |
| `windows-nt` | Native Windows (MSVC/MinGW)          |
| `msys`       | MSYS2 / Cygwin (case-insensitive FS) |
| `darwin`     | macOS                                |
| `gnu/linux`  | Linux                                |
| `freebsd`    | FreeBSD                              |
| `netbsd`     | NetBSD                               |
| `openbsd`    | OpenBSD                              |
| `unknown`    | Unrecognized platform                |

### Examples

```lisp
(system-type)        ; => gnu/linux (on Linux)
(system-type)        ; => windows-nt (on native Windows)
(system-type)        ; => msys (on MSYS2/Cygwin)

;; Branch on platform
(if (eq? (system-type) 'windows-nt)
    (fs:load "windows-init.lisp")
    (fs:load "unix-init.lisp"))

;; Guard case-sensitive-filesystem assertions
(unless (eq? (system-type) 'msys)
  (assert-false (fs:exists? "MIXED-CASE-File")
    "case-sensitive filesystem distinguishes case"))
```

### Notes

- `msys` covers both Cygwin and MSYS2 (including UCRT64 and MINGW64
  shells). The filesystem is case-insensitive in these environments,
  which affects tests that assert file case sensitivity.
- On native Windows builds (not through MSYS2/Cygwin), `windows-nt` is
  returned instead.

### See Also

- `fs:home-directory` - Get home directory (platform-specific)
- `fs:config-directory` - Get config directory (platform-specific)
- `fs:data-directory` - Get data directory (platform-specific)
- `fs:current-directory` - Get current working directory

## `*load-pathname*`

Return the path of the file currently being loaded. Common Lisp style variable.

### Parameters

None.

### Returns

String with the absolute or resolved path of the file currently being loaded, or `nil` when no file is being loaded (e.g., in the REPL or from `eval-string`).

### Examples

```lisp
;; In a loaded file "foo.lisp":
*load-pathname*  ; => "/path/to/foo.lisp"

;; At the REPL
*load-pathname*  ; => nil
```

### See Also

- `fs:load` - Load and evaluate a Lisp file
- `fs:current-directory` - Get current working directory
