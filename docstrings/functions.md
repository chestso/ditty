# Functions

Function introspection and evaluation.

## `function-params`

Return the parameter list of a lambda or macro.

### Parameters

- `func` - A lambda or macro

### Returns

The parameter list of the function.

### Examples

```lisp
(function-params (lambda (x y) (+ x y)))  ; => (x y)
```

## `function-body`

Return the body expression list of a lambda or macro.

### Parameters

- `func` - A lambda or macro

### Returns

The body expressions as a list.

### Examples

```lisp
(function-body (lambda (x) (+ x 1)))  ; => ((+ x 1))
```

## `function-name`

Return the name of a lambda, macro, or builtin, or nil.

### Parameters

- `func` - A lambda, macro, or builtin

### Returns

The name as a string, or nil if anonymous.

### Examples

```lisp
(function-name +)              ; => "+"
(function-name (lambda (x) x)) ; => nil
```

## `documentation`

Get the documentation string of a binding. The symbol is resolved with the same
lookup as evaluation: local scope, the code's package, used packages, then
`core`; `pkg:name`, `pkg::name`, and macro-hygiene aliases are followed.

### Parameters

- `symbol` - Symbol name (quoted)

### Returns

String containing the documentation, or `nil` if the binding has no docstring.

### Examples

```lisp
; User-defined function
(define calculate-area
  (lambda (width height)
    "Calculate the area of a rectangle."
    (* width height)))

(documentation 'calculate-area)
; => "Calculate the area of a rectangle."

; Qualified and private package bindings
(documentation 'net:read)   ; => docs for the net module's read
(documentation 'net::read)  ; => same binding via private qualified syntax

; Unbound symbol without a docstring
(documentation 'nonexistent)  ; => nil

; Function without docstring
(define no-doc (lambda (x) (* x 2)))
(documentation 'no-doc)       ; => nil
```

### Notes

- Similar to Emacs Lisp's `documentation` function
- Docstrings are stored per binding, so packages can define the same name with
  different documentation (`net:read` and `http:read` are distinct)
- Special forms keep their documentation on the syntax name
- Docstrings use CommonMark (Markdown) format

### Errors

Returns error if:

- No argument is provided
- Argument is not a symbol

### See Also

- `bound?` - Check if symbol is bound
- `set-documentation!` - Set documentation for symbol

## `bound?`

Check if a symbol resolves to a binding.

### Parameters

- `symbol` - Symbol name (quoted)

### Returns

`#t` if the symbol is bound, `#f` otherwise.

### Examples

```lisp
(bound? 'car)              ; => #t (core fallback)
(bound? 'nonexistent)      ; => #f
(define my-var 42)
(bound? 'my-var)           ; => #t
(bound? 'net:read)         ; => #t when the net module is granted
(bound? 'net::private)     ; => #t only for private qualified names
```

### Notes

- Used by `defvar` macro to conditionally define variables
- Follows the same package lookup as evaluation (`pkg:name` requires export,
  `pkg::name` reaches private bindings) and macro-hygiene aliases
- Checks local/parent scopes, the code's package, used packages and `core`

### See Also

- `defvar` - Define variable only if unbound
- `documentation` - Get documentation for symbol

## `set-documentation!`

Set the documentation string of a binding. The symbol is resolved with the same
lookup as evaluation; the binding must exist.

### Parameters

- `symbol` - Symbol name (quoted)
- `docstring` - Documentation string (CommonMark format)

### Returns

`#t` on success.

### Examples

```lisp
; Set docstring on a bound symbol
(define my-var 42)
(set-documentation! 'my-var "The answer to everything.")
(documentation 'my-var)  ; => "The answer to everything."

; Set a package binding's docstring
(set-documentation! 'mylib:helper "Internal helper.")
```

### Notes

- Used by `defvar` and `defconst` macros
- Docstrings use CommonMark (Markdown) format
- Docstrings are stored per binding (not globally on the symbol), so two
  packages may document the same name differently
- Macro-hygiene aliases are followed

### Errors

Signals an error if:

- First argument is not a symbol
- Second argument is not a string
- The symbol is unbound (`unbound-variable`)
- The resolved binding belongs to a sealed package (`package-error`)

### See Also

- `documentation` - Get documentation for symbol
- `defvar` - Define variable with optional docstring
- `defconst` - Define constant with optional docstring

## `eval`

Evaluate an expression in the current environment.

### Parameters

- `expression` - A Lisp expression to evaluate

### Returns

The result of evaluating the expression.

### Examples

```lisp
(eval '(+ 1 2))         ; => 3
(eval 'my-function)      ; => #<lambda my-function ...>
```

### Notes

Useful for evaluating quoted expressions and symbols to get their bound values.

## `exit`

`(exit)` or `(exit code)`

Unwinds evaluation to the host with the given exit code (default 0).
`unwind-protect` cleanups run on the way out; `condition-case` cannot catch
an exit. At the C API boundary, `lisp_try_*` returns `LISP_EXIT` with the
code as an integer in `*out`; the `ditty` CLI leaves with that code after
the interpreter's cleanups. `quit` is an alias.

## `quit`

Alias for `exit`. See `exit`.

## `interrupt-error?`

`(interrupt-error? value)`

Returns `#t` when `value` is an error object of type `interrupt-error` —
the signal raised when evaluation is interrupted (Ctrl-C in the REPL, or the
host calling `lisp_interrupt()`), with the message `"Interrupted"`.

Use it in a catch-all `condition-case` handler so the user's abort is not
mistaken for a program failure:

```lisp
(condition-case err
  (do-work)
  (error (if (interrupt-error? err)
           (signal err)
         (recover-from err))))
```

## Standard Library Aliases

The following aliases are defined in the standard library via `defalias`. They resolve to the same function.

- `doc` - Alias for `documentation`
- `doc-set!` - Alias for `set-documentation!`
