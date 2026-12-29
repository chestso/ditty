# Symbols

Symbol and keyword operations.

See also: `symbol?` in [Type Predicates](type-predicates.md), `documentation` and `set-documentation!` in [Functions](functions.md).

## `symbol->string`

Convert symbol to string.

### Parameters

- `symbol` - Symbol to convert

### Returns

String containing the symbol's name.

### Examples

```lisp
(symbol->string 'hello)      ; => "hello"
(symbol->string '+)           ; => "+"
(symbol->string 'my-var)      ; => "my-var"

; Using with variables
(define x 'test)
(symbol->string x)            ; => "test"
```

### Errors

Returns error if argument is not a symbol.

### See Also

- `symbol?` - Test if value is symbol
- `string->symbol` - Convert string to symbol

## `string->symbol`

Convert string to interned symbol.

### Parameters

- `string` - String containing symbol name

### Returns

Interned symbol with the given name.

### Examples

```lisp
(string->symbol "hello")     ; => hello
(string->symbol "+")         ; => +
(string->symbol "my-var")    ; => my-var

; Symbols are interned
(eq? (string->symbol "foo") 'foo)  ; => #t
```

### Errors

Returns error if argument is not a string.

### See Also

- `symbol?` - Test if value is symbol
- `symbol->string` - Convert symbol to string

## `keyword-name`

Get the name of a keyword without the leading colon.

### Parameters

- `keyword` - A keyword value

### Returns

A string containing the keyword's name without the colon prefix.

### Examples

```lisp
(keyword-name :foo)      ; => "foo"
(keyword-name :bar-baz)  ; => "bar-baz"
```

### See Also

- `keyword?` - Check if value is keyword
- `symbol->string` - Convert symbol to string

## `gensym`

Return a fresh uninterned symbol. Each call creates a new symbol distinct from every other symbol, even one with the same name.

Use `gensym` in macros when code is assembled with `list` or when a macro needs several distinct temporaries; symbols written literally in a backquote template already get a fresh alias per expansion.

### Parameters

- `prefix` - Optional string prefix for the generated name (default `"g"`)

### Returns

A new uninterned symbol whose name is `prefix` followed by a per-interpreter counter.

### Examples

```lisp
(eq? (gensym) (gensym))       ; => #f
(symbol? (gensym "tmp-"))     ; => #t

; Use a generated name as a macro temporary
(defmacro swap! (a b)
  (let ((tmp (gensym "tmp-")))
    `(let ((,tmp ,a)) (set! ,a ,b) (set! ,b ,tmp))))
```

### Errors

Returns error if `prefix` is not a string.

### See Also

- `symbol->string` - Convert symbol to string
- `string->symbol` - Convert string to interned symbol
