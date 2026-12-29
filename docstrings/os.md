# OS (os module)

Environment variables and sleeping. Granted by the host with
`lisp_register_os(L)`; the `ditty` CLI grants it by default.

## `os:getenv`

Read an environment variable.

### Parameters

- `name` - Environment variable name (string)

### Returns

String value of the variable, or nil if not set.

### Examples

```lisp
(os:getenv "HOME")            ; => "/home/alice"
(os:getenv "NONEXISTENT")     ; => nil
(os:getenv "PATH")            ; => "/usr/bin:/bin:..."
```

## `os:sleep`

Suspend execution for the given number of milliseconds.

### Parameters

- `milliseconds` - Non-negative integer duration

### Returns

`#t`

### Examples

```lisp
(os:sleep 100)                  ; pause for 100ms
(let ((start (current-time-ms)))
  (os:sleep 50)
  (- (current-time-ms) start)) ; => ~50
```

### Errors

Returns an error if the argument is not an integer or is negative.
