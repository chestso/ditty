# Embedding Ditty in Your Application

Ditty is a self-contained C library (`libditty.a`) that can be integrated into any C project. This document covers the embedder-facing API, the tagged-pointer object representation, and the Boehm GC rules you must follow when holding live `LispObject *` values in your own structs.

For the Lisp language itself, see [LANGUAGE_GUIDE.md](LANGUAGE_GUIDE.md) (concepts) and [BUILTIN_REFERENCE.md](BUILTIN_REFERENCE.md) (function reference). For build instructions, see [CONTRIBUTING.md](CONTRIBUTING.md). For the command-line tools, see [USAGE.md](USAGE.md).

## Minimal example

```c
#include <ditty/lisp.h>

int main(void) {
    Lisp* L = lisp_new();

    LispObject* result = NULL;
    if (lisp_try_eval_string(L, "(+ 1 2 3)", &result) == LISP_OK) {
        char* output = lisp_print(result);
        printf("%s\n", output);  // Prints: 6
    } else {
        fprintf(stderr, "%s\n", lisp_error_report(result));
    }

    lisp_free(L);
    return 0;
}
```

A fresh `lisp_new()` is **core only**: it reaches no file, environment
variable, terminal or network. The host grants what the script may use —
`lisp_register_fs/os/tty/dns/net/http` — and owns the library load path
(`lisp_set_load_path`) and the output sink (`lisp_set_output`). The `ditty`
CLI grants everything.

Each `Lisp *` is an independent interpreter: it owns its root environment,
symbol and keyword tables, package registry, eval frames, call stack,
profiling and random state, and open handles. Memory is managed by Boehm GC;
call `lisp_free(L)` when done to close its open handles. To stop a running
evaluation, call `lisp_interrupt(L)` (safe from a signal handler or another
thread); the next eval check (and the blocking net/http/tty waits) signals
`interrupt-error` with the message `Interrupted`. It is catchable so a REPL
can report it and keep going; a catch-all handler that should not swallow the
user's Ctrl-C re-signals it — see `interrupt-error?` in
`docstrings/functions.md`. `lisp_interrupt_pending(L)` reports an unconsumed
request and `lisp_check_interrupt(L)` consumes one, signaling.

Do not pass a `LispObject *` from one interpreter to another: symbols and
closures belong to their interpreter. `lisp_copy(dst, value)` copies plain
data (numbers, strings, symbols, keywords, lists, vectors and hash tables)
into `dst`; it returns `NULL` for functions, macros, errors and handles.

> **Signals versus data.** Lisp signaling is a non-local exit, not an error
> return value. `condition-case` and `unwind-protect` are frames on the
> evaluator's heap continuation chain; `lisp_raise` captures the stack trace
> once at the signal point and `longjmp`s to the innermost C `EvalFrame` (the
> root of the current evaluation drive, a `LISP_UNWIND_PROTECT` resource
> guard, or a `lisp_try_*` boundary), where the drive unwinds the heap chain
> running cleanups and matching handlers. Run Lisp from C through the
> **protected** API — `lisp_try`, `lisp_try_eval`, `lisp_try_apply`,
> `lisp_try_eval_string`, `lisp_try_load_file` — which returns a `LispStatus`
> (`LISP_OK` / `LISP_SIGNALED` / `LISP_EXIT`) plus an out-parameter. On
> `LISP_OK` the out-parameter holds the value, which may itself be an error
> object (that is data, not a failure). On `LISP_SIGNALED` it holds the
> signaled error. On `LISP_EXIT` — Lisp called `exit` — it holds the exit code
> as an integer; `unwind-protect` cleanups ran on the way out and
> `condition-case` could not catch it.
>
> `lisp_eval`, `lisp_apply`, `lisp_call_*` and `lisp_load_file` **raise** and
> are only valid while an eval frame is active — from inside a builtin or a
> `lisp_try_*` call. Calling them with no frame aborts with an internal-error
> diagnostic. Each call runs a (possibly nested) evaluator drive; a raise
> that the Lisp heap frames do not handle propagates to the enclosing
> `lisp_try_*` boundary or C guard unchanged.

> **Embedder contract.** A `LispObject *` is **not** always a real pointer — it may be a tagged immediate value (small integer, char, `NIL`, `LISP_TRUE`). Never read `obj->type` or `obj->value.X` directly; always go through the `LISP_*` accessor macros (`LISP_TYPE`, `LISP_INT_VAL`, `LISP_CAR`, `LISP_CDR`, `LISP_LAMBDA_NAME`, ...). The macros are defined in `<ditty/lisp_value.h>` and decode the tag bits and follow boxed-out pointers transparently. See [Object representation & GC](#object-representation--gc) below.

## Integration options

**pkg-config (after `make install`):**

```bash
# ditty (interpreter + syntax highlighting)
cc myapp.c $(pkg-config --cflags --libs ditty) -o myapp
```

**Copy into your project** and link directly:

```bash
cc -I./libs/ditty/include \
   myapp.c \
   ./libs/ditty/src/libditty.a \
   $(pkg-config --libs bdw-gc libpcre2-8) -lm \
   -o myapp
```

**Autotools subproject:**

```bash
# In your configure.ac
AC_CONFIG_SUBDIRS([libs/ditty])
```

```makefile
# In your Makefile.am
SUBDIRS = libs/ditty
myapp_LDADD = libs/ditty/src/libditty.a
```

## C API reference

### Core functions

| Function                                     | Description                                                          |
| -------------------------------------------- | -------------------------------------------------------------------- |
| `lisp_new()`                                 | Create an independent interpreter, return `Lisp *`                   |
| `lisp_env(L)`                                | Return the interpreter's root `Environment *`                        |
| `lisp_free(L)`                               | Close its open handles and release the interpreter                   |
| `lisp_interrupt(L)`                          | Ask a running evaluation to stop at its next eval check              |
| `lisp_try_eval_string(L, code, &out)`        | Protected: parse and evaluate first expression in string             |
| `lisp_try_load_file(L, filename, env, &out)` | Protected: load and evaluate a file (all expressions)                |
| `lisp_try_eval(L, expr, env, &out)`          | Protected: evaluate a parsed expression                              |
| `lisp_try_apply(L, func, args, env, &out)`   | Protected: call a function with an evaluated argument list           |
| `lisp_try(L, thunk, data, &out)`             | Protected: run an arbitrary C thunk with a frame installed           |
| `lisp_load_file(L, filename, env)`           | Raising: load and evaluate a file                                    |
| `lisp_copy(dst, value)`                      | Copy plain data into `dst`; `NULL` for functions, macros and handles |
| `lisp_define_module(L, name, exports)`       | Grant a sealed host module package; exports are `name:export`        |
| `lisp_register_fs(L)`                        | Grant the `fs` module (files, directories, `fs:load`)                |
| `lisp_register_os(L)`                        | Grant the `os` module (`os:getenv`, `os:sleep`)                      |
| `lisp_register_tty(L)`                       | Grant the `tty` module (raw mode, terminal I/O, `tty:wait`)          |
| `lisp_set_output(L, fn, data)`               | Redirect the printing builtins; `NULL` restores stdout               |
| `lisp_set_output_flush(L, fn, data)`         | Pair a flush callback with the output sink (`NULL` clears it)        |
| `lisp_output_write(L, text)`                 | Write through the interpreter's output sink                          |
| `lisp_flush_output(L)`                       | Flush the output sink (host flush callback, else stdout)             |
| `lisp_set_load_path(L, dirs, n)`             | Set the host-owned library load path (mirrored in `*load-path*`)     |
| `lisp_add_load_path(L, dir)`                 | Prepend a directory to the load path                                 |
| `lisp_exit(L, code)`                         | Unwind to the `lisp_try_*` boundary with an exit code                |
| `lisp_register_dns(L, policy)`               | Grant the `dns` module (`dns:resolve`, `dns:flush`, `dns:public?`)   |
| `lisp_dns(L)`                                | The interpreter's `DittyDns` cache (created on first use)            |
| `lisp_register_net(L, policy)`               | Grant the `net` module (TCP/TLS connections)                         |
| `lisp_tls_config(L, err, cap)`               | The interpreter's default TLS trust config (created on first use)    |
| `lisp_register_http(L, policy)`              | Grant the `http` module (requests and streaming bodies)              |
| `lisp_http_client(L)`                        | The interpreter's `HttpClient` (created on first use)                |

### Parsing and evaluation

| Function                  | Description                                              |
| ------------------------- | -------------------------------------------------------- |
| `lisp_read(L, input)`     | Parse input into AST (`const char **`, advances pointer) |
| `lisp_eval(L, expr, env)` | Evaluate an expression                                   |
| `lisp_print(obj)`         | Convert object to string (GC-managed)                    |
| `lisp_princ(obj)`         | Print without quotes to stdout (human-readable)          |
| `lisp_princ_string(obj)`  | princ-style rendering as a GC string                     |
| `lisp_prin1(obj)`         | Print with quotes (machine-readable)                     |
| `lisp_print_cl(obj)`      | Print Emacs Lisp–style                                   |

### Function invocation

| Function                                | Description                             |
| --------------------------------------- | --------------------------------------- |
| `lisp_apply(L, func, args, env)`        | Call a function with evaluated arg list |
| `lisp_call_0(L, func, env)`             | Call a function with 0 arguments        |
| `lisp_call_1(L, func, arg1, env)`       | Call a function with 1 argument         |
| `lisp_call_2(L, func, arg1, arg2, env)` | Call a function with 2 arguments        |
| `lisp_call_3(L, func, a1, a2, a3, env)` | Call a function with 3 arguments        |

A builtin function has type
`LispObject *fn(Lisp *L, LispObject *args, Environment *env)`.

### Object creation

| Function                                        | Description                                       |
| ----------------------------------------------- | ------------------------------------------------- |
| `lisp_make_number(value)`                       | Create floating-point number                      |
| `lisp_make_integer(value)`                      | Create integer (tagged fixnum or heap)            |
| `lisp_make_char(codepoint)`                     | Create character (tagged immediate)               |
| `lisp_make_string(value)`                       | Create string                                     |
| `lisp_intern(L, name)`                          | Intern a symbol in `L` (reuse existing)           |
| `lisp_make_symbol(L, name)`                     | Alias for `lisp_intern`                           |
| `lisp_make_keyword(L, name)`                    | Create keyword (per-interpreter table)            |
| `lisp_make_boolean(value)`                      | Create boolean                                    |
| `lisp_make_cons(car, cdr)`                      | Create cons cell                                  |
| `lisp_make_lambda(params, body, closure, name)` | Create lambda (simple)                            |
| `lisp_make_lambda_ext(...)`                     | Create lambda with optional/rest params           |
| `lisp_make_macro(params, body, closure, name)`  | Create macro                                      |
| `lisp_make_vector(capacity)`                    | Create vector                                     |
| `lisp_make_bytevector(length)`                  | Create bytevector (`GC_malloc_atomic` data)       |
| `lisp_make_hash_table()`                        | Create hash table                                 |
| `lisp_make_typed_error(type, msg, data)`        | Pure error constructor (no raise, no trace)       |
| `lisp_make_builtin(func, name)`                 | Create builtin function                           |
| `lisp_make_string_port(str)`                    | Create input string port                          |
| `lisp_make_output_string_port()`                | Create output string port                         |
| `lisp_make_regex(code)`                         | Wrap compiled PCRE2 pattern (GC finalizer)        |
| `lisp_make_file_stream(L, file)`                | Wrap `FILE*` as a tracked file stream             |
| `lisp_make_handle(L, type, ptr, close_fn)`      | Create a generic handle (finalizer + `lisp_free`) |
| `lisp_handle_close(handle)`                     | Close a handle (idempotent); 1 if it was open     |

### Error handling

| Function                                    | Description                                                            |
| ------------------------------------------- | ---------------------------------------------------------------------- |
| `lisp_make_typed_error(type, msg, data)`    | Build an error object. Does not signal or capture a trace              |
| `lisp_raise(L, error)`                      | Signal an existing error object to the innermost frame (never returns) |
| `lisp_raise_error(L, msg)`                  | Signal a new `'error` (never returns)                                  |
| `lisp_raise_typed(L, type_name, msg)`       | Signal a new typed error from a C string (never returns)               |
| `lisp_raise_typed_data(L, type, msg, data)` | Signal a new typed error with a data payload (never returns)           |
| `lisp_error_report(error)`                  | Multi-line diagnostic for a signaled error (`ERROR: [...] ...`)        |

The stack trace is captured by `lisp_raise` at the signal point, so every
error that is signaled carries the stack where it was raised. A returned
`LISP_ERROR` object is data: printing it yields `#<error TYPE "MESSAGE">`.

### Semantic classification

| Function            | Description                                   |
| ------------------- | --------------------------------------------- |
| `lisp_sf_kind(sym)` | Return `SfKind` for special form, or `-1`     |
| `lisp_sf_count()`   | Return number of special forms (currently 17) |

`lisp_sf_kind()` classifies special forms by role (quote, define, control,
macro-def, binding, body, exception). Flare uses it for accurate highlighting
without hardcoded keyword lists; embedders can use it the same way.

### Object inspection

| Function                 | Description                     |
| ------------------------ | ------------------------------- |
| `lisp_is_truthy(obj)`    | Test if object is truthy        |
| `lisp_is_list(obj)`      | Test if object is a proper list |
| `lisp_is_callable(obj)`  | Test if object is callable      |
| `lisp_list_length(list)` | Return length of a list         |

### List access

| Function           | Description           |
| ------------------ | --------------------- |
| `lisp_car(obj)`    | First element of cons |
| `lisp_cdr(obj)`    | Rest of cons          |
| `lisp_cadr(obj)`   | Second element        |
| `lisp_caddr(obj)`  | Third element         |
| `lisp_cadddr(obj)` | Fourth element        |
| `lisp_cdddr(obj)`  | Rest after three      |

> Mutating `set-car!` and `set-cdr!` are available as Lisp builtins, not as C API functions. Use `LISP_CAR(v)` and `LISP_CDR(v)` as lvalues to mutate cons cells from C.

### Value accessors (read these instead of `obj->value.X`)

Defined in `<ditty/lisp_value.h>`. Required for correctness — see [Object representation & GC](#object-representation--gc).

| Macro                                       | What it returns                                        |
| ------------------------------------------- | ------------------------------------------------------ |
| `LISP_TYPE(v)`                              | The `LispType` of `v` (decodes tag bits transparently) |
| `LISP_INT_VAL(v)`                           | `long long` value of a fixnum (tagged or heap)         |
| `LISP_NUM_VAL(v)`                           | `double` value of a heap-allocated number              |
| `LISP_CHAR_VAL(v)`                          | `uint32_t` Unicode codepoint                           |
| `LISP_BOOL_VAL(v)`                          | `int` — `1` if `v == LISP_TRUE`, else `0`              |
| `LISP_STR_VAL(v)`                           | `char *` for `LISP_STRING`                             |
| `LISP_SYM_VAL(v)`                           | `Symbol *` for `LISP_SYMBOL`/`LISP_KEYWORD`            |
| `LISP_CAR(v)`, `LISP_CDR(v)`                | Cons fields (lvalues — assignable)                     |
| `LISP_LAMBDA_NAME(v)`, etc.                 | Lambda fields (follows the boxed-out `LambdaInfo *`)   |
| `LISP_ERROR_MESSAGE(v)`, etc.               | Error fields (follows the boxed-out `ErrorInfo *`)     |
| `LISP_HANDLE_TYPE(v)`, `LISP_HANDLE_PTR(v)` | Generic handle fields (follows `HandleInfo *`)         |
| `LISP_HANDLE_CLOSED(v)`                     | `1` after the handle's resource has been closed        |
| `LISP_HANDLE_POLL(v)`                       | `const LispHandlePoll *` wait interface, or `NULL`     |
| `LISP_VECTOR_ITEMS(v)`, etc.                | Vector fields                                          |
| `LISP_BYTEVECTOR_DATA(v)`                   | `unsigned char *` bytevector payload                   |
| `LISP_BYTEVECTOR_LEN(v)`                    | `size_t` bytevector length                             |
| `LISP_HT_BUCKETS(v)`, etc.                  | Hash-table fields                                      |
| `LISP_REGEX_CODE(v)`                        | `pcre2_code *` for `LISP_REGEX`                        |
| `LISP_STRING_PORT_BUFFER(v)`, etc.          | String port fields                                     |

There's one of these per (type, field) pair for boxed-out variants and one per scalar/struct member otherwise. Field names match the union member names.

### Hash table operations

| Function                                | Description             |
| --------------------------------------- | ----------------------- |
| `hash_table_get_entry(table, key)`      | Look up entry by key    |
| `hash_table_set_entry(table, key, val)` | Insert or update entry  |
| `hash_table_remove_entry(table, key)`   | Remove entry by key     |
| `hash_table_clear(table)`               | Remove all entries      |
| `hash_keys_equal(a, b)`                 | Key equality comparison |

### Environment management

| Function                                   | Description                                     |
| ------------------------------------------ | ----------------------------------------------- |
| `env_create(parent)`                       | Create child environment frame                  |
| `env_define(env, sym, value, package)`     | Define a package binding (NULL = local frame)   |
| `env_define_local(env, sym, value, doc)`   | Define a lexical binding with a docstring       |
| `env_lookup(env, sym)`                     | Look up a symbol using package resolution       |
| `env_lookup_local(env, sym)`               | Look up only the lexical chain                  |
| `env_lookup_in_package(env, sym, package)` | Look up a binding in a specific package         |
| `env_set(env, sym, value)`                 | Update an existing lexical/special variable     |
| `env_current_package(env)`                 | Get current package symbol                      |
| `lisp_package_define(pkg, sym, val, doc)`  | Define a binding with per-binding documentation |
| `lisp_resolve_binding(L, env, sym)`        | Resolve local/package/used/core binding         |
| `lisp_resolve_value(L, env, sym)`          | Same, returning the value                       |
| `lisp_resolve_documentation(L, env, sym)`  | Same, returning binding documentation           |
| `lisp_package_find(L, name)`               | Find a package by name                          |

## Host modules and grants

Core itself reaches no files, environment variables, terminal or network. The
host grants a module with `lisp_define_module()`; it creates a sealed package
whose exports are visible only in that interpreter. Scripts call them
qualified (`module:name`), may `(use-package 'module)` for unqualified access,
and `(require 'module)` succeeds only when the module was granted. Docstrings
live on each binding, not on the symbol, so modules with the same export name
keep distinct documentation.

```c
static LispObject *builtin_mud_send(Lisp *L, LispObject *args, Environment *env)
{
    (void)args;
    (void)env;
    return lisp_make_string("sent");
}

static const LispExport mud_exports[] = {
    { "send", builtin_mud_send, "Send a line to the server." },
    { NULL, NULL, NULL },
};

lisp_define_module(L, "mud", mud_exports); /* scripts call (mud:send ...) */
```

`lisp_register_dns(L, policy)` grants the `dns` module: `dns:resolve`,
`dns:flush` and `dns:public?`. Name resolution lives in `<ditty/dns.h>`
(`ditty_dns_new`, `ditty_dns_free`, `ditty_dns_flush`,
`ditty_dns_resolve`). `ditty_dns_resolve` is a `DittyResolveFn` that caches
answers per instance (8 entries × 16 addresses, 60 s, no negative caching),
applies IDN encoding and then calls blocking `getaddrinfo`. Each interpreter
owns one cache, returned by `lisp_dns(L)`; pass it as
`HttpClientConfig.resolve_ud` with `ditty_dns_resolve` as the callback so HTTP
shares the same cache.

`ditty_addr_format()` renders a resolved `DittyAddr` as numeric text and
`ditty_addr_parse()` parses a numeric IPv4/IPv6 literal (`<ditty/net.h>`).
`<ditty/net.h>` also provides non-blocking `ditty_net_send()` /
`ditty_net_recv()` shared by HTTP and the `net` module.

`lisp_register_net(L, policy)` grants the `net` module: `net:connect`,
`net:write`,
`net:read`, `net:read-line`, `net:wait`, `net:start-tls`, `net:close`,
`net:connection?` and `net:tls-backend`. Connections are generic `LISP_HANDLE`
objects created with `lisp_make_handle_poll(L, type, ptr, close_fn, poll)`:
the close function runs from `lisp_handle_close()`, `lisp_free()` or the GC
finalizer, and must not allocate GC memory or call Lisp. Use after close
signals. The optional `LispHandlePoll` table makes a handle waitable by
`net:wait` and `tty:wait`: `ready(ptr)` reports data/EOF/buffered TLS
plaintext, `source(ptr, &interest)` returns the socket and `DITTY_IO_*`
interest bits, and `wait_ms(ptr)` reports a step deadline (-1 for none). The
net and http grants also set `L->wait_handles`; `tty:wait` calls it
through that pointer so core-only links stay free of socket code on Windows.
Each interpreter owns its default TLS trust config
(`lisp_tls_config(L, err, errcap)`); `:ca` in Lisp takes PEM text and uses
`ditty_tls_config_new_pem()`, so the module never reads files.

`lisp_register_http(L, policy)` grants the `http` module: `http:request`
(collect a
response: an alist with `status`, `headers`, `url` and `body`) and the
pull-based stream `http:open` / `http:response` / `http:read` / `http:close`.
Each interpreter owns one `HttpClient`, returned by `lisp_http_client(L)` and
created on first use with `ditty_dns_resolve` over `lisp_dns(L)` as the
resolver and `lisp_tls_config(L, ...)` as the TLS config; keep-alive is off.
Network failures signal `network-error` with `error-data` set to `:dns`,
`:socket`, `:tls`, `:timeout`, `:closed` or `:protocol`. `http:request` runs
the request engine with no Lisp callbacks, so a signal may not jump through
the C stack; block waits poll in short slices and honour `lisp_interrupt()`.
See `docstrings/http.md`.

### Connect policy

The `policy` argument of the `dns`, `net` and `http` grants is a host-owned
floor made of `LISP_NET_*` bits (currently `LISP_NET_PUBLIC_ONLY`, which
refuses loopback, private and link-local addresses). It is stored on the
interpreter and OR-ed into every `net:connect`, `http:request` and
`http:open`; with `LISP_NET_PUBLIC_ONLY`, `dns:resolve` lists only public
addresses. Scripts can tighten the policy per call (`:public-only #t`) but
never relax it: `:public-only nil` cannot lift a host bit. Bits accumulate
across grants — granting `http` with `LISP_NET_PUBLIC_ONLY` floors `net`
too — and nothing removes them. Pass `0` for no floor (the CLI does).

```c
lisp_register_net(L, LISP_NET_PUBLIC_ONLY);  /* scripts cannot lift this */
lisp_register_http(L, LISP_NET_PUBLIC_ONLY);
```

## HTTP(S) client (async, callback-driven)

The HTTP stack is compiled into `libditty.a` and exposed through
`<ditty/http.h>`. It is a callback-driven, non-blocking HTTP/1.1 client:
plain HTTP over BSD sockets / Winsock, chunked framing, gzip/deflate
decoding, redirects and TLS through **mbedTLS on every platform**.

```c
#include <ditty/http.h>

static void on_headers(void *ud, HttpRequest *req, const HttpHead *head)
{
    printf("status %d\n", head->status);
}

static int on_body(void *ud, HttpRequest *req, const char *data, size_t len)
{
    fwrite(data, 1, len, stdout);
    return 0; /* non-zero aborts with HTTP_ERR_ABORTED */
}

static void on_done(void *ud, HttpRequest *req, HttpStatus status,
                    const char *detail)
{
    printf("done: %d %s\n", (int)status, detail);
}

void fetch(const char *url)
{
    HttpClientConfig cfg = { .keepalive = 1 };
    HttpClient *client = http_client_new(&cfg);
    HttpCallbacks cb = { NULL, on_headers, on_body, on_done };
    HttpRequestOptions opts = { .url = url, .timeout_ms = 5000 };
    HttpRequest *req = http_request_start(client, &opts, &cb);
    http_request_run(req); /* blocking convenience; see below for async */
    http_request_free(req);
    http_client_free(client);
}
```

**The event-loop contract.** Requests never block inside
`http_request_step()`. A caller with its own event loop drives a request
with three calls:

- `http_request_step(req)` makes progress and returns `HTTP_PENDING`, or
  the terminal `HTTP_OK` / `HTTP_ERR_*` status.
- `http_request_source(req, &src)` reports the socket and interest
  (`HTTP_IO_READ` / `HTTP_IO_WRITE`, kind `HTTP_SRC_FD` or
  `HTTP_SRC_SOCKET`) to wait on.
- `http_request_wait_ms(req)` reports `-1` (purely readiness-driven),
  `0` (step now) or a positive deadline in milliseconds (connect walk,
  TLS handshake, or the request's inactivity timeout).

Callbacks fire only from `step()` (or the blocking `http_request_run()`):
`on_headers` when the response head is parsed (not for intermediate
redirect hops), `on_body` per decoded body chunk, and `on_done` exactly
once at the terminal state. This is the seam a future ditty asyncio can
own; the stack itself invents no event loop or scheduler.

**Response headers.** Read the final response's headers and chunked trailers
with `http_request_header(req, name)`, `http_request_header_count(req)` and
`http_request_header_at(req, i, &name, &value)`; `head->content_type` is a
borrowed pointer when present.

**Memory reuse.** Each `HttpClient` owns a fixed-size idle-connection
pool and a free list of request objects. Connection request/response-head
buffers, retained response headers and per-request buffers grow
geometrically and keep their capacity across exchanges and resets;
scratch windows are fixed fields. `HttpClient` and `HttpRequest` are
allocated with `GC_malloc_uncollectable`, so Boehm GC sees `LispObject *`
userdata held across an asynchronous request and never collects the
handle; connections are plain `calloc` structs owned by the pool.

**TLS.** mbedTLS (2.28 through 4.x) is the single TLS backend on Linux,
macOS and Windows (system trust anchors from the usual PEM bundles on
Unix and the Windows ROOT certificate store). Pass a `DittyTlsConfig *`
in `HttpClientConfig.tls` — create one with
`ditty_tls_config_new(ca_file, err, errcap)` to add a private CA, or
`ditty_tls_config_new_pem(pem_text, err, errcap)` for in-memory PEM — or set
`DITTY_TLS_CA_FILE`. With no config, each `HttpClient` lazily creates its own
system-trust default (there is no process-global config; Lisp interpreters
own theirs through `lisp_tls_config`). `ditty_tls_new()` requires a config.
Configure with `--with-tls=none` to build plain HTTP only;
`ditty_tls_backend()` reports `"mbedtls"` or `NULL`. The TLS client
is also usable on its own through `<ditty/tls.h>`; a standalone
handshake loop over a connected socket looks like:

```c
DittyTlsConfig *cfg = ditty_tls_config_new("/path/to/ca.pem", err, sizeof(err));
DittyTls *tls = ditty_tls_new(cfg, sock, "example.com", err, sizeof(err));
for (;;) {
    DittyTlsStatus st = ditty_tls_handshake(tls);
    if (st != DITTY_TLS_WANT_READ && st != DITTY_TLS_WANT_WRITE)
        break;
    ditty_net_wait(sock, st == DITTY_TLS_WANT_WRITE ? DITTY_IO_WRITE : DITTY_IO_READ, -1);
}
/* st == DITTY_TLS_OK: ditty_tls_write/read; otherwise ditty_tls_error(tls). */
```

## Flare syntax highlighting

Flare is a built-in syntax highlighting module (compiled into `libditty.a`)
that produces ANSI terminal output at 8-color, 16-color, 256-color, and
truecolor depths. Its public API is in `<ditty/highlight.h>`.

- **Runtime-driven classification**: Uses the ditty interpreter (`Lisp *`) as the single source of truth for symbol classification — no parallel hardcoded keyword lists; the lexers take a `Lisp *`
- **Two lexers**: Ditty Lisp and CommonMark/Markdown (fenced code blocks with `lisp`/`ditty` info strings are sub-lexed through the Lisp lexer)
- **Four built-in styles**: Dracula, Monokai, GitHub Dark, GitHub Light
- **Modular pipeline**: Lex → [Reflow] → Format. Lex and Reflow implement the `FlareTokenSource` vtable (swappable). The formatter consumes a `FlareStyle` lookup table — reusable across formatters (e.g., ANSI terminal, HTML). Reflow wraps text at word boundaries when a `FlareLayout` width is provided
- **`flare` CLI**: A `cat`-like tool that highlights source files to the terminal, with auto-detection of file language. See [USAGE.md](USAGE.md)

## Object representation & GC

`sizeof(LispObject) == 24 bytes`. Every value passed around the C API is either a real pointer to a 24-byte heap object or a tagged immediate encoded directly in the `LispObject *` value itself. Both kinds coexist with Boehm GC's conservative scanner without violating its invariants.

### Tag scheme

The low 3 bits of the `LispObject *` value act as a tag:

| Low 3 bits | Meaning      | Encoding                                        |
| ---------- | ------------ | ----------------------------------------------- |
| `000`      | heap pointer | 8-byte-aligned `LispObject *` (real heap obj)   |
| `001`      | fixnum       | `(int64 << 3) \| 1` — 61-bit signed integer     |
| `010`      | char         | `(uint32 << 3) \| 2` — 21-bit Unicode codepoint |
| `011`      | singleton    | `NIL = 0x3`, `LISP_TRUE = 0xB`                  |
| `100..111` | reserved     | (future tags)                                   |

Fixnums up to ±2<sup>60</sup>, all chars, `NIL`, and `LISP_TRUE` need no allocation at all — they're encoded in the pointer value. Bigger integers, doubles, strings, symbols, conses, lambdas, etc. live on the heap with the low 3 bits zero.

### How this stays Boehm-GC-safe

Boehm GC scans memory looking for bit patterns that match real allocated heap pointers. Two failure modes to consider:

1. **A real heap pointer being missed by GC.** This would cause use-after-free. We avoid it by keeping every heap pointer as a real, untouched 8-byte-aligned address — Boehm sees those as pointers exactly as it always has.

2. **A tagged immediate being mistaken for a pointer.** A fixnum or char with low bits `001`/`010` could occasionally land on a value that falls inside a Boehm-managed heap region. When that happens GC conservatively keeps the pointed-at block alive longer than necessary. This is **false retention**, not corruption — the wrong object isn't freed, it's the _right_ object that lingers an extra cycle. Stress tests show the overhead is well under 5%.

### Boxed-out info structs

Lambda, macro, error, string-port, handle, vector, and hash-table objects don't fit comfortably in 24 bytes. They live as separately-allocated `*Info` structs (`LambdaInfo`, `MacroInfo`, `ErrorInfo`, `StringPortInfo`, `HandleInfo`, `VectorInfo`, `HashTableInfo`) with the wrapping `LispObject` holding only an 8-byte pointer to them. The `LISP_LAMBDA_NAME(v)`, `LISP_ERROR_MESSAGE(v)`, `LISP_HANDLE_PTR(v)`, etc. macros follow that indirection for you.

### What this means for embedders

- **`obj->type` is illegal.** Use `LISP_TYPE(obj)`. It checks tag bits before dereferencing, so it's correct on tagged immediates too.
- **`obj->value.integer` is illegal for tagged fixnums.** Use `LISP_INT_VAL(obj)` — for tagged values it shifts the tag off; for big-int heap objects it reads the field.
- **`obj == NIL` and `obj == LISP_TRUE` are fine.** Both are compile-time constants; pointer comparison just compares against `0x3` / `0xB`.
- **Constructing heap objects from C** (e.g. building a custom builtin that returns a `LispObject`): use `lisp_make_*` constructors, never hand-roll a `LispObject` on the stack — Boehm needs to see the allocation.
- **Holding a `LispObject *` across a possible GC trigger.** Per the [Boehm GC allocation rule](#boehm-gc-allocation-rule-internal-data-structures), any C struct that holds a `LispObject *` must itself be allocated with `GC_malloc`, otherwise GC can't see the pointer. Locals on the stack are scanned automatically — but declare short-lived locals `volatile` if the optimizer might elide them.

### Boehm GC allocation rule (internal data structures)

When you write internal C structs that hold `LispObject *` or `Environment *` fields:

- Allocate the struct with `GC_malloc`, not `malloc`/`calloc`. Boehm only scans GC-allocated memory; a `malloc`-ed struct holding a `LispObject *` is invisible to it, and GC may collect what looks like an unreferenced object.
- Use `GC_strdup` (not `strdup`) for any string field that lives inside a GC-visible struct.
- Plain `malloc` is still fine for buffers that don't contain `LispObject *` (e.g. a temporary character buffer).

Symptoms of violation: intermittent "Undefined symbol" errors for builtins, or content-dependent random failures.
