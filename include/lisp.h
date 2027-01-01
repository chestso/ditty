#ifndef LISP_H
#define LISP_H

#include <gc.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define PCRE2_CODE_UNIT_WIDTH 8
#include "utf8.h"
#include <pcre2.h>

/* Forward declarations */
typedef struct Lisp Lisp;
typedef struct LispObject LispObject;
typedef struct Environment Environment;
typedef struct Package Package;
typedef struct Binding Binding;
typedef struct CallStackFrame CallStackFrame;
typedef struct EvalFrame EvalFrame;
typedef struct Symbol Symbol;
struct HandleNode;
struct MacroExpansion; /* internal: active macro-expansion context (eval.c) */
struct Machine;        /* internal: active evaluator drive (eval.c) */

/* Symbol structure - interned with optional docstring.
 * For package-qualified symbols (read from `pkg:sym` syntax), `namespace`
 * holds the package name and `name` holds the symbol name proper. For
 * unqualified symbols, `namespace` is NULL. The intern table key is always
 * the full printed form ("pkg:sym" or "sym"), so equality is preserved. */
struct Symbol
{
    char *name;
    char *namespace; /* NULL for unqualified symbols */
    char *docstring; /* Special-form documentation (CommonMark format) */
    /* Macro-hygiene alias: an uninterned symbol created by backquote renaming
     * inside a macro expansion. `base` is the symbol written in the template
     * (which may itself be an alias), `scope` is the lexical environment where
     * that template was written and `package` is its code package. */
    LispObject *base;
    Environment *scope;
    Package *package;
    int uninterned;        /* gensym or alias: never in the intern table */
    int namespace_private; /* pkg::name (private access) */
};

/* Call stack frame structure */
struct CallStackFrame
{
    char *function_name;
    CallStackFrame *parent;
    uint64_t entry_time_ns; /* Entry timestamp for profiling */
    Environment *closure;   /* Definition environment (NULL for builtins) */
    Package *package;       /* Code package (NULL for builtins) */
};

/* Profiling data structures */
typedef struct ProfileEntry
{
    char *function_name;
    uint64_t call_count;
    uint64_t total_time_ns; /* Inclusive time (includes children) */
    struct ProfileEntry *next;
} ProfileEntry;

typedef struct
{
    int enabled;
    ProfileEntry *entries;  /* Linked list of profile entries */
    uint64_t start_time_ns; /* When profiling started */
} ProfileState;

/* Profiling functions */
uint64_t profile_get_time_ns(void);
void profile_record(Lisp *L, const char *function_name, uint64_t elapsed_ns);
void profile_reset(Lisp *L);

/* Object types */
typedef enum
{
    LISP_NIL,
    LISP_NUMBER,
    LISP_INTEGER,
    LISP_CHAR,
    LISP_STRING,
    LISP_SYMBOL,
    LISP_KEYWORD,
    LISP_BOOLEAN,
    LISP_CONS,
    LISP_BUILTIN,
    LISP_LAMBDA,
    LISP_MACRO,
    LISP_ERROR,
    LISP_FILE_STREAM,
    LISP_HANDLE,
    LISP_VECTOR,
    LISP_BYTEVECTOR,
    LISP_HASH_TABLE,
    LISP_STRING_PORT,
    LISP_REGEX,
    LISP_FIBER
} LispType;

/* Built-in function pointer type */
typedef LispObject *(*BuiltinFunc)(Lisp *L, LispObject *args, Environment *env);

/* Host output sink for the printing builtins (see lisp_set_output). */
typedef void (*LispOutputFn)(void *data, const char *text);
/* Optional flush callback for the output sink (see lisp_set_output_flush). */
typedef void (*LispFlushFn)(void *data);

/* Host module export table (NULL-terminated). A module is a sealed package
 * named `module`; each export is a binding there with its own docstring. */
typedef struct LispExport
{
    const char *name; /* unqualified export name */
    BuiltinFunc func;
    const char *doc; /* docstring; NULL = none */
} LispExport;

/* Register a sealed host-module package in L. Scripts call its exports as
 * `module:name`, may `(use-package 'module)` for unqualified access, and
 * `(require 'module)` succeeds only in interpreters where it was granted. */
void lisp_define_module(Lisp *L, const char *module, const LispExport *exports);

/* Grant the `fs` module: files and directories, fs:load, fs:save-package,
 * fs:add-load-path. Core alone reaches no file. */
void lisp_register_fs(Lisp *L);
/* Grant the `os` module: os:getenv, os:sleep. */
void lisp_register_os(Lisp *L);
/* Grant the `tty` module: raw mode, terminal input/output, tty:wait. */
void lisp_register_tty(Lisp *L);

/* Host connect-policy bits for the dns/net/http grants. PUBLIC_ONLY refuses
 * loopback, private and link-local addresses. The policy is a floor the host
 * sets at grant time: scripts can tighten it per call (`:public-only`) but
 * never relax it. Bits accumulate across grants; nothing removes them. */
#define LISP_NET_PUBLIC_ONLY 0x1u

/* Per-interpreter name-resolution cache, created on first use. */
struct DittyDns;
struct DittyDns *lisp_dns(Lisp *L);
/* Grant the `dns` module: dns:resolve, dns:flush, dns:public?. With
 * LISP_NET_PUBLIC_ONLY, dns:resolve lists only public addresses. */
void lisp_register_dns(Lisp *L, unsigned policy);

/* Per-interpreter default TLS trust config (system anchors + DITTY_TLS_CA_FILE),
 * created on first use; NULL on failure with the reason in `err`. */
struct DittyTlsConfig;
struct DittyTlsConfig *lisp_tls_config(Lisp *L, char *err, size_t errcap);
/* Grant the `net` module: net:connect, net:write, net:read, net:read-line,
 * net:start-tls, net:close, net:connection?, net:tls-backend, net:wait.
 * LISP_NET_PUBLIC_ONLY applies to every net:connect, whatever the script
 * passes for :public-only. */
void lisp_register_net(Lisp *L, unsigned policy);

/* Per-interpreter HTTP client (created on first use; uses the interpreter's
 * DNS cache and default TLS config). */
struct HttpClient;
struct HttpClient *lisp_http_client(Lisp *L);
/* Grant the `http` module: http:request, http:open, http:response, http:read,
 * http:close. LISP_NET_PUBLIC_ONLY applies to every request and stream,
 * whatever the script passes for :public-only. */
void lisp_register_http(Lisp *L, unsigned policy);

/* Boxed-out info structs — separately allocated to keep sizeof(LispObject)
 * small (~24 bytes instead of ~80). Heap-only; immediates never reach them. */
typedef struct LambdaInfo
{
    LispObject *params;            /* Full parameter list (for display) */
    LispObject *required_params;   /* List of required parameter symbols */
    LispObject *optional_params;   /* List of optional parameter symbols */
    LispObject *optional_defaults; /* List of default expressions for optional params (parallel to optional_params) */
    LispObject *rest_param;        /* Rest parameter symbol (or NULL) */
    int required_count;            /* Number of required params */
    int optional_count;            /* Number of optional params */
    LispObject *body;              /* Body expressions */
    Environment *closure;          /* Lexical environment */
    Package *package;              /* Package where the lambda was written */
    char *name;                    /* Optional function name for debugging */
    char *docstring;               /* Documentation string (CommonMark format) */
} LambdaInfo;

typedef struct MacroInfo
{
    LispObject *params;
    LispObject *body;
    Environment *closure;
    Package *package; /* Package where the macro was written */
    char *name;       /* Optional macro name for debugging */
    char *docstring;  /* Documentation string (CommonMark format) */
} MacroInfo;

typedef struct ErrorInfo
{
    LispObject *error_type;  /* Symbol: 'error, 'division-by-zero, etc. */
    char *message;           /* Human-readable error message */
    LispObject *data;        /* Optional arbitrary data (can be NIL) */
    LispObject *stack_trace; /* List of function names, captured at the signal point */
} ErrorInfo;

/* Optional wait support for a generic handle (used by net:wait and
 * tty:wait). Callbacks are plain C: no GC allocation and no Lisp calls.
 * All three members may be NULL except the table itself.
 *   ready(ptr):    1 when the handle can be used without waiting (buffered
 *                  data, TLS plaintext already decrypted, EOF, step due).
 *   source(ptr, &interest): the socket to poll and its DITTY_IO_* interest
 *                  bits, or -1 when there is no socket to wait on now.
 *   wait_ms(ptr):  milliseconds until the handle needs stepping without a
 *                  socket becoming ready; -1 = none, 0 = now. */
typedef struct LispHandlePoll
{
    int (*ready)(void *ptr);
    intptr_t (*source)(void *ptr, unsigned *interest);
    int (*wait_ms)(void *ptr);
} LispHandlePoll;

/* Generic handle: an owned C resource with a type name, a close function and
 * a GC finalizer. The close function runs from lisp_handle_close(), lisp_free()
 * or the GC finalizer once; it must not allocate GC memory or call Lisp. */
typedef struct HandleInfo
{
    char *type;                  /* e.g. "net-connection" */
    void *ptr;                   /* owned resource; NULL after close */
    void (*close_fn)(void *ptr); /* non-GC cleanup */
    const LispHandlePoll *poll;  /* optional wait interface; NULL = not waitable */
    struct HandleNode *node;     /* open-handle registry link (internal) */
} HandleInfo;

/* Fiber state (LISP_FIBER, boxed out). The fiber runtime lives in eval.c;
 * Lisp code in lisp/async.lisp builds the public API. */
typedef enum
{
    FIBER_NEW,       /* created; start job not run yet */
    FIBER_RUNNING,   /* currently executing (observable from inside only) */
    FIBER_SUSPENDED, /* parked at an await; machine + continuation retained */
    FIBER_FULFILLED, /* returned normally; value set */
    FIBER_REJECTED,  /* uncaught ordinary error; error set */
    FIBER_ABORTED    /* interrupt/exit escaped; error set, result pending */
} FiberState;

typedef struct FiberInfo
{
    struct Machine *machine;  /* GC Machine while running/suspended, else NULL */
    LispObject *thunk;        /* lambda or builtin called with no arguments */
    LispObject *result;       /* Lisp promise settled on fulfilled/rejected */
    LispObject *value;        /* result value when fulfilled, else NIL */
    LispObject *error;        /* error object when rejected/aborted, else NIL */
    LispObject *wait_token;   /* token of the current suspension, else NIL */
    LispObject *cancel_error; /* sticky cancellation error, else NIL */
    int state;                /* FiberState */
    int cancel_pending;       /* sticky cancellation flag */
    LispObject *self;         /* the LISP_FIBER LispObject wrapper */
} FiberInfo;

typedef struct StringPortInfo
{
    char *buffer;    /* The string data */
    size_t byte_len; /* Total byte length (cached) */
    size_t char_len; /* Total character count (cached) */
    size_t byte_pos; /* Current byte position */
    size_t char_pos; /* Current character position */
    size_t capacity; /* Allocated bytes of buffer (output ports grow this) */
    int is_output;   /* Non-zero for output (writable) ports */
} StringPortInfo;

typedef struct VectorInfo
{
    LispObject **items;
    size_t size;
    size_t capacity;
} VectorInfo;

typedef struct HashTableInfo
{
    void *buckets; /* Array of hash entry lists */
    size_t bucket_count;
    size_t entry_count;
    size_t capacity;
} HashTableInfo;

/* Lisp object structure. `flags` uses the 4 bytes that would otherwise be
 * padding after the enum; see LISP_FLAG_* in lisp_value.h. */
struct LispObject
{
    LispType type;
    unsigned int flags;
    union
    {
        double number;
        long long integer;
        unsigned int character; /* Unicode codepoint for LISP_CHAR */
        char *string;
        Symbol *symbol; /* Interned symbol with name and docstring */
        int boolean;
        struct
        {
            LispObject *car;
            LispObject *cdr;
        } cons;
        struct
        {
            BuiltinFunc func;
            const char *name;
        } builtin;
        LambdaInfo *lambda; /* Boxed out — stable pointer */
        MacroInfo *macro;   /* Boxed out — stable pointer */
        char *error;        /* Legacy; LISP_ERROR uses error_with_stack */
        struct
        {
            FILE *fp;
            /* End-of-line style: "\n" (LF) or "\r\n" (CRLF). For read
             * streams, auto-detected on open by peeking up to 4 KB.
             * For write streams, defaults to "\n" and may be set via
             * set-stream-eol! or the optional third arg to open.
             * write-line always appends this suffix; write-string
             * translates each \n in its input to this string (Emacs
             * Lisp-style transparent EOL handling). */
            char eol[4];
        } file;
        VectorInfo *vector; /* Boxed out — stable pointer */
        struct
        {
            unsigned char *data; /* GC_malloc_atomic payload */
            size_t len;
        } bytevector;
        HashTableInfo *hash_table;   /* Boxed out — stable pointer */
        ErrorInfo *error_with_stack; /* Boxed out — stable pointer */
        StringPortInfo *string_port; /* Boxed out — stable pointer */
        HandleInfo *handle;          /* Boxed out — stable pointer */
        FiberInfo *fiber;            /* Boxed out — stable pointer */
        struct
        {
            pcre2_code *code; /* Compiled PCRE2 pattern; freed by GC finalizer */
        } regex;
    } value;
};

/* Environment structure for variable bindings */
#define ENV_INLINE_BUCKETS 8

struct Binding
{
    Symbol *symbol; /* Interned symbol (pointer comparison for lookup) */
    LispObject *value;
    char *docstring;      /* Per-binding documentation (CommonMark format) */
    Package *owner;       /* Owning package; NULL for lexical/special bindings */
    struct Binding *next; /* Next binding in same hash bucket */
};

struct Environment
{
    struct Binding *inline_buckets[ENV_INLINE_BUCKETS];
    struct Binding **buckets; /* Points to inline_buckets or heap-allocated */
    size_t bucket_count;
    size_t binding_count;
    Environment *parent;
    struct Lisp *L;   /* Owning interpreter (set on every environment) */
    Package *package; /* Fixed code package for this frame; NULL = root/dynamic */
    int is_root;      /* Top-level env: bindings here are special variables */
};

/* A package namespace. Owns its bindings, export list and used packages.
 * The core package and host modules are sealed: Lisp code cannot define or
 * set! their bindings. */
struct Package
{
    Symbol *name;          /* Interned unqualified package name symbol */
    Environment *bindings; /* Binding table (parent NULL, owner = this) */
    LispObject *exports;   /* List of exported unqualified Symbols (NIL = none) */
    LispObject *uses;      /* List of used package name Symbols, newest first */
    int exports_all;       /* core and host modules export everything */
    int sealed;            /* cannot be modified by scripts */
    int host_module;       /* registered by lisp_define_module() */
    Package *next;         /* Interpreter package registry link */
};

/* Iterate all bindings in an environment frame */
#define ENV_FOR_EACH_BINDING(env, binding)                            \
    for (size_t _efi = 0; _efi < (env)->bucket_count; _efi++)         \
        for (struct Binding *binding = (env)->buckets[_efi]; binding; \
             binding = binding->next)

/* An independent interpreter: its own name spaces, grants, eval state and
 * handles. Allocate with lisp_new(), release with lisp_free(). */
struct Lisp
{
    Environment *env;          /* Root/global environment */
    LispObject *symbol_table;  /* Interned symbols (per interpreter) */
    LispObject *keyword_table; /* Interned keywords (per interpreter) */
    Package *packages;         /* Registered packages */
    EvalFrame *eval_frame;     /* Innermost live eval frame */
    CallStackFrame *call_stack;
    CallStackFrame *frame_free_list;
    unsigned long call_stack_depth; /* live call_stack frames (env.c) */
    struct Machine *machine;        /* active evaluator drive; NULL outside eval */
    ProfileState profile;
    uint64_t random_state;
    LispObject *handles;             /* Open file streams, closed by lisp_free() */
    struct HandleNode *open_handles; /* Open generic handles (weak registry) */
    LispOutputFn output_fn;          /* Printing sink; NULL = stdout */
    void *output_data;
    LispFlushFn flush_fn; /* Optional sink flush; NULL = stdout */
    void *flush_data;
    int exit_pending; /* lisp_exit in flight: unwinding to the try boundary */
    int exit_code;
    unsigned net_policy;                 /* host connect-policy floor (LISP_NET_* bits) */
    struct DittyDns *dns;                /* Name-resolution cache (lazy; owned by Lisp) */
    void (*dns_destroy)(void *);         /* frees dns; keeps core from linking dns.o */
    struct DittyTlsConfig *tls_config;   /* Default TLS trust config (lazy; owned) */
    void (*tls_config_destroy)(void *);  /* frees it; keeps core from linking tls.o */
    struct HttpClient *http_client;      /* HTTP client (lazy; owned by Lisp) */
    void (*http_client_destroy)(void *); /* frees it; keeps core from linking http */
    /* Wait for pollable handles; set by the net/http grants, called through
     * this pointer by tty:wait so core-only links stay socket-free. */
    LispObject *(*wait_handles)(Lisp *L, LispObject *handles,
                                long long timeout_ms, const char *who);
    struct MacroExpansion *macro_expansion; /* active macro rename stack */
    unsigned long long gensym_counter;      /* per-interpreter gensym names */
    volatile sig_atomic_t interrupted;
};

/* NIL and LISP_TRUE are tagged immediate values defined as macros in
 * lisp_value.h (NIL = 0x3, LISP_TRUE = 0xB) — no heap objects behind them. */

/* Interpreter lifecycle. lisp_new() returns a fresh interpreter with core
 * bindings and the standard library loaded; lisp_free() closes its open
 * handles. */
Lisp *lisp_new(void);
void lisp_free(Lisp *L);
Environment *lisp_env(Lisp *L);
/* Ask a running evaluation to stop at the next eval check. Safe to call from
 * a signal handler or another thread. The stop surfaces as an
 * `interrupt-error` signal; lisp_interrupt_pending() lets a catch-all
 * condition-case re-signal it instead of swallowing the user's Ctrl-C. */
void lisp_interrupt(Lisp *L);
/* 1 while an interrupt request has not yet been consumed by the eval check
 * or a blocking wait. Safe to call from Lisp-facing builtins. */
int lisp_interrupt_pending(Lisp *L);
/* Clear and consume a pending interrupt, signaling `interrupt-error`
 * ("Interrupted"). Called at the top of every eval step and by blocking
 * waits; a host that polls the flag itself should use this to stop. */
void lisp_check_interrupt(Lisp *L);

/* Host-owned output sink for the printing builtins (princ, prin1, print,
 * format #t, terpri, flush-output). The default writes to stdout. Pass NULL
 * to restore the default. The callback is plain C: it must not call Lisp. */
void lisp_set_output(Lisp *L, LispOutputFn fn, void *data);
/* Optional flush callback for flush-output (FN receives DATA); NULL clears
 * it. Without one, flush-output flushes stdout when no sink is installed. */
void lisp_set_output_flush(Lisp *L, LispFlushFn fn, void *data);
/* Write TEXT through L's output sink (default stdout). */
void lisp_output_write(Lisp *L, const char *text);
/* Flush L's output sink (host flush callback, else stdout). */
void lisp_flush_output(Lisp *L);

/* Host-owned library load path: the directories `require` searches, in
 * order. Replaces the whole path and mirrors it into *load-path*, which
 * Lisp code can read but not set!. */
void lisp_set_load_path(Lisp *L, const char *const *dirs, int n_dirs);
/* Prepend one directory to the load path (what fs:add-load-path does). */
void lisp_add_load_path(Lisp *L, const char *dir);

/* Unwind evaluation to the innermost lisp_try_* boundary, running
 * unwind-protect cleanups on the way; condition-case cannot catch it.
 * The boundary returns LISP_EXIT with the code in *out. Requires an
 * active frame, like lisp_raise. */
_Noreturn void lisp_exit(Lisp *L, int code);

/* Advanced API
 *
 * Two modes, named apart:
 *
 *   Raising: lisp_eval / lisp_apply / lisp_call_N / lisp_load_file run Lisp
 *   and transfer control to the innermost condition-case (or lisp_try_*
 *   frame) when the code signals. They require an active frame — a builtin,
 *   a special form, or a lisp_try_* call — and are an internal error
 *   elsewhere.
 *
 *   Protected: lisp_try_* establish a frame and never raise. They return a
 *   status; *out holds the value on LISP_OK and the error object on
 *   LISP_SIGNALED. A returned error value (for example the value of a
 *   condition-case handler) is LISP_OK, never LISP_SIGNALED. */
LispObject *lisp_read(Lisp *L, const char **input);
LispObject *lisp_eval(Lisp *L, LispObject *expr, Environment *env);

/* Apply a function to already-evaluated arguments.
 * func must be LISP_BUILTIN or LISP_LAMBDA.
 * args is a Lisp list of evaluated argument values (or NIL for no args). */
LispObject *lisp_apply(Lisp *L, LispObject *func, LispObject *args, Environment *env);

/* Convenience wrappers for common arities */
LispObject *lisp_call_0(Lisp *L, LispObject *func, Environment *env);
LispObject *lisp_call_1(Lisp *L, LispObject *func, LispObject *arg1, Environment *env);
LispObject *lisp_call_2(Lisp *L, LispObject *func, LispObject *arg1, LispObject *arg2, Environment *env);
LispObject *lisp_call_3(Lisp *L, LispObject *func, LispObject *arg1, LispObject *arg2, LispObject *arg3, Environment *env);
char *lisp_print(LispObject *obj);
/* princ-style rendering (strings and characters without quotes/escapes)
 * as a GC string; what the princ builtin sends to the output sink. */
char *lisp_princ_string(LispObject *obj);
void lisp_princ(LispObject *obj);
void lisp_prin1(LispObject *obj);
void lisp_print_cl(LispObject *obj);
LispObject *lisp_load_file(Lisp *L, const char *filename, Environment *env);

/* Protected API — the boundary between C and Lisp signals. */
typedef enum
{
    LISP_OK = 0,
    LISP_SIGNALED = 1,
    /* Lisp called `exit`: evaluation unwound to this boundary, running
     * unwind-protect cleanups on the way (condition-case cannot catch it).
     * *out holds the exit code as an integer. */
    LISP_EXIT = 2
} LispStatus;

typedef LispObject *(*LispThunk)(void *data);

LispStatus lisp_try(Lisp *L, LispThunk fn, void *data, LispObject **out);
LispStatus lisp_try_eval(Lisp *L, LispObject *expr, Environment *env, LispObject **out);
LispStatus lisp_try_apply(Lisp *L, LispObject *func, LispObject *args, Environment *env, LispObject **out);
/* Parse and evaluate the first expression in CODE in the interpreter's root
 * environment. A parse error is reported as LISP_SIGNALED with the reader's
 * error object in *out. */
LispStatus lisp_try_eval_string(Lisp *L, const char *code, LispObject **out);
LispStatus lisp_try_load_file(Lisp *L, const char *filename, Environment *env, LispObject **out);

/* Signaling. lisp_raise transfers control to the innermost EvalFrame and
 * never returns. The error object is data everywhere else: returning one
 * from a builtin, binding one to a variable, or passing one to car/apply/
 * eval does not signal. */
_Noreturn LispObject *lisp_raise(Lisp *L, LispObject *error);
_Noreturn LispObject *lisp_raise_error(Lisp *L, const char *message); /* type 'simple-error */
/* `type` is an interned symbol — a pre-interned ERROR_TYPES symbol (sym_type_error,
 * sym_program_error, ...) for the runtime types, or lisp_intern(L, "name") for a custom
 * one. No interning happens here; pass the symbol you already have. */
_Noreturn LispObject *lisp_raise_typed(Lisp *L, LispObject *type, const char *message);
_Noreturn LispObject *lisp_raise_typed_data(Lisp *L, LispObject *type, const char *message, LispObject *data);

/* The multi-line diagnostic for a signaled error ("ERROR: [...] ... Call
 * stack:"). The CLI uses this on LISP_SIGNALED; lisp_print()/lisp_princ()
 * of an error object produce the single-line data form instead. */
char *lisp_error_report(LispObject *error);

/* Object creation */
LispObject *lisp_make_number(double value);
LispObject *lisp_make_integer(long long value);
LispObject *lisp_make_char(unsigned int codepoint);
LispObject *lisp_make_string(const char *value);
LispObject *lisp_make_symbol(Lisp *L, const char *name);
LispObject *lisp_make_boolean(int value);
LispObject *lisp_make_cons(LispObject *car, LispObject *cdr);
/* Mark every cons in LIST's cdr chain as containing a macro-hygiene alias.
 * Used when a list built by tail-appending gains an aliased element. */
void lisp_mark_cons_chain(LispObject *list);
/* Create an uninterned alias of BASE (a symbol object) for a template
 * written in SCOPE. Used by backquote renaming during macro expansion. */
LispObject *lisp_make_alias_symbol(Lisp *L, LispObject *base, Environment *scope);
/* Create a fresh uninterned symbol named "<prefix><counter>". */
LispObject *lisp_make_gensym(Lisp *L, const char *prefix);
/* Pure constructor: builds an error object. No stack trace is captured and
 * nothing is signaled. Most callers want lisp_raise* instead. */
LispObject *lisp_make_typed_error(LispObject *error_type, const char *message, LispObject *data);
LispObject *lisp_make_builtin(BuiltinFunc func, const char *name);
/* Like lisp_make_builtin, but marks the builtin as machine-native with the
 * given LISP_NATIVE_* kind (see include/lisp_value.h). */
LispObject *lisp_make_builtin_native(BuiltinFunc func, const char *name, int kind);
LispObject *lisp_make_lambda(LispObject *params, LispObject *body, Environment *closure, const char *name);
LispObject *lisp_make_lambda_ext(LispObject *params, LispObject *required_params, LispObject *optional_params,
                                 LispObject *optional_defaults, LispObject *rest_param, int required_count,
                                 int optional_count, LispObject *body, Environment *closure, const char *name);
LispObject *lisp_make_macro(LispObject *params, LispObject *body, Environment *closure, const char *name);
LispObject *lisp_make_file_stream(Lisp *L, FILE *file);
/* Track open file streams so lisp_free() can close them. */
void lisp_handle_register(Lisp *L, LispObject *handle);
void lisp_handle_unregister(Lisp *L, LispObject *handle);
/* Create a generic handle (registered with the finalizer and lisp_free). */
LispObject *lisp_make_handle(Lisp *L, const char *type, void *ptr,
                             void (*close_fn)(void *));
/* Like lisp_make_handle() but the handle can be passed to net:wait and
 * tty:wait. `poll` must outlive the handle (a static table). */
LispObject *lisp_make_handle_poll(Lisp *L, const char *type, void *ptr,
                                  void (*close_fn)(void *),
                                  const LispHandlePoll *poll);
/* Close a handle (idempotent). Returns 1 if it was open. */
int lisp_handle_close(LispObject *handle);
LispObject *lisp_make_vector(size_t capacity);
LispObject *lisp_make_bytevector(size_t length);
LispObject *lisp_make_hash_table(void);
LispObject *lisp_make_string_port(const char *str);
LispObject *lisp_make_output_string_port(void);
/* Append UTF-8 bytes to an output string port, growing its buffer. Returns 0
 * on success, -1 on allocation failure. char_count is the number of codepoints
 * in the appended bytes (kept in sync with char_len). */
int lisp_string_port_write(LispObject *port, const char *data, size_t byte_len,
                           size_t char_count);
LispObject *lisp_make_regex(pcre2_code *code);

/* Symbol interning */
LispObject *lisp_intern(Lisp *L, const char *name);
/* Intern a package-qualified symbol (namespace=name). The intern table key is
 * "namespace:name" (or "namespace::name" when `is_private`). */
LispObject *lisp_intern_qualified_ex(Lisp *L, const char *namespace, const char *name,
                                     int is_private);
LispObject *lisp_intern_qualified(Lisp *L, const char *namespace, const char *name);
void lisp_set_docstring(Lisp *L, const char *name, const char *docstring);

/* Keyword interning */
LispObject *lisp_make_keyword(Lisp *L, const char *name);

/* Semantic classification of special forms.
 * These categories describe the language-level role of each form,
 * independent of any particular consumer (highlighter, debugger, doc generator). */
typedef enum
{
    SF_KIND_QUOTE,     /* quote, quasiquote — data-shape, no eval */
    SF_KIND_DEFINE,    /* define, set!, lambda — env mutation or closure construction */
    SF_KIND_CONTROL,   /* if, cond, case, and, or, do — conditional or iterative */
    SF_KIND_MACRO_DEF, /* defmacro — macro definition */
    SF_KIND_BINDING,   /* let, let* — local scope introduction */
    SF_KIND_BODY,      /* progn — sequential evaluation */
    SF_KIND_EXCEPTION  /* condition-case, unwind-protect — non-local exit */
} SfKind;

/* X(c_name, lisp_name, kind) — single source of truth for special forms */
#define SPECIAL_FORMS(X)                                       \
    X(sym_quote, "quote", SF_KIND_QUOTE)                       \
    X(sym_quasiquote, "quasiquote", SF_KIND_QUOTE)             \
    X(sym_if, "if", SF_KIND_CONTROL)                           \
    X(sym_define, "define", SF_KIND_DEFINE)                    \
    X(sym_set, "set!", SF_KIND_DEFINE)                         \
    X(sym_lambda, "lambda", SF_KIND_DEFINE)                    \
    X(sym_defmacro, "defmacro", SF_KIND_MACRO_DEF)             \
    X(sym_let, "let", SF_KIND_BINDING)                         \
    X(sym_let_star, "let*", SF_KIND_BINDING)                   \
    X(sym_progn, "progn", SF_KIND_BODY)                        \
    X(sym_do, "do", SF_KIND_CONTROL)                           \
    X(sym_cond, "cond", SF_KIND_CONTROL)                       \
    X(sym_case, "case", SF_KIND_CONTROL)                       \
    X(sym_and, "and", SF_KIND_CONTROL)                         \
    X(sym_or, "or", SF_KIND_CONTROL)                           \
    X(sym_condition_case, "condition-case", SF_KIND_EXCEPTION) \
    X(sym_unwind_protect, "unwind-protect", SF_KIND_EXCEPTION)

/* Declare special form symbol globals (third column ignored) */
#define DECLARE_SYM(c_name, lisp_name, ...) extern LispObject *c_name;
SPECIAL_FORMS(DECLARE_SYM)
#undef DECLARE_SYM

/* Runtime condition taxonomy — a small, Common Lisp-leaning subset of the
 * CLHS condition types, right-sized for ditty. X(c_name, lisp_name, parent):
 * `parent` is another entry's c_name and must appear earlier in the table
 * (the root `error` is its own parent). condition.c turns this into an
 * ancestor bitmask per type so condition-case matches a handler against the
 * whole chain in O(1); an unregistered signal type is treated as a direct
 * child of `error`. `error` is both the hierarchy root and the catch-all
 * handler name; `simple-error` is the generic type the `error` function
 * signals. */
#define ERROR_TYPES(X)                                                \
    X(sym_error, "error", sym_error)                                  \
    X(sym_simple_error, "simple-error", sym_error)                    \
    X(sym_type_error, "type-error", sym_error)                        \
    X(sym_program_error, "program-error", sym_error)                  \
    X(sym_unbound_variable, "unbound-variable", sym_error)            \
    X(sym_arithmetic_error, "arithmetic-error", sym_error)            \
    X(sym_division_by_zero, "division-by-zero", sym_arithmetic_error) \
    X(sym_file_error, "file-error", sym_error)                        \
    X(sym_stream_error, "stream-error", sym_error)                    \
    X(sym_reader_error, "reader-error", sym_error)                    \
    X(sym_unclosed_input, "unclosed-input", sym_reader_error)         \
    X(sym_package_error, "package-error", sym_error)                  \
    X(sym_network_error, "network-error", sym_error)                  \
    X(sym_interrupt_error, "interrupt-error", sym_error)              \
    X(sym_cancel_error, "cancel-error", sym_error)                    \
    X(sym_timeout_error, "timeout-error", sym_error)

/* Declare error-type symbol globals (third column ignored) */
#define DECLARE_ERROR_SYM(c_name, lisp_name, ...) extern LispObject *c_name;
ERROR_TYPES(DECLARE_ERROR_SYM)
#undef DECLARE_ERROR_SYM

/* Non-special-form pre-interned symbols */
extern LispObject *sym_unquote;
extern LispObject *sym_unquote_splicing;
extern LispObject *sym_else;
extern LispObject *sym_optional;
extern LispObject *sym_rest;
extern LispObject *sym_star_package_star;
extern LispObject *sym_star_features_star;
extern LispObject *sym_star_load_path_star;
extern LispObject *sym_star_load_pathname_star;

/* Name array for completion API */
extern const char *lisp_special_forms[];
extern Symbol *pkg_core;
extern Symbol *pkg_user;

/* Special form classification API */
/* Returns the semantic kind of a special form, or -1 if not a special form.
 * Return type is int (not SfKind) so the -1 sentinel survives unsigned enum
 * comparison: casting an SfKind variable to int before >= 0 is also safe. */
int lisp_sf_kind(LispObject *sym);
size_t lisp_sf_count(void);

/* Hash table entry structure */
struct HashEntry
{
    LispObject *key;
    LispObject *value;
    struct HashEntry *next;
};

/* Hash table operations */
struct HashEntry *hash_table_get_entry(LispObject *table, LispObject *key);
struct HashEntry *hash_table_set_entry(LispObject *table, LispObject *key, LispObject *value);
int hash_table_remove_entry(LispObject *table, LispObject *key);
void hash_table_clear(LispObject *table);
int hash_keys_equal(LispObject *a, LispObject *b);

/* Copy plain data (numbers, strings, symbols, keywords, lists, vectors and
 * hash tables) into DST's interpreter. Returns NULL for functions, macros,
 * errors and handles. */
LispObject *lisp_copy(Lisp *dst, LispObject *value);

/* Object utilities */
int lisp_is_truthy(LispObject *obj);
int lisp_is_list(LispObject *obj);
int lisp_is_callable(LispObject *obj);
size_t lisp_list_length(LispObject *list);

/* Environment functions */
Environment *env_create(Environment *parent);
/* Define a local (lexical) binding / public package binding. `package` NULL
 * defines in ENV itself; a non-NULL package routes to that package (creating
 * it if needed). Local Lisp bindings use env_define_local(). */
void env_define(Environment *env, Symbol *sym, LispObject *value, Symbol *package);
Binding *env_define_local(Environment *env, Symbol *sym, LispObject *value, const char *docstring);
LispObject *env_lookup(Environment *env, Symbol *sym);
/* Lexical-chain lookup/update, ignoring packages. */
Binding *env_lookup_local(Environment *env, Symbol *sym);
int env_set(Environment *env, Symbol *sym, LispObject *value);
/* Package-aware resolution used by the evaluator and Lisp builtins. */
Package *lisp_package_find(Lisp *L, const char *name);
Package *lisp_package_find_symbol(Lisp *L, Symbol *name);
Package *lisp_package_ensure(Lisp *L, Symbol *name);
Package *lisp_package_ensure_named(Lisp *L, const char *name);
Package *lisp_core_package(Lisp *L);
Package *lisp_user_package(Lisp *L);
Package *lisp_code_package(Lisp *L, Environment *env);
Binding *lisp_package_lookup(Package *pkg, Symbol *sym);
Binding *lisp_package_define(Package *pkg, Symbol *sym, LispObject *value, const char *docstring);
int lisp_package_is_exported(Lisp *L, Package *pkg, Symbol *sym);
void lisp_package_export(Lisp *L, Package *pkg, Symbol *sym);
Binding *lisp_resolve_binding(Lisp *L, Environment *env, Symbol *sym);
LispObject *lisp_resolve_value(Lisp *L, Environment *env, Symbol *sym);
const char *lisp_resolve_documentation(Lisp *L, Environment *env, Symbol *sym);
void lisp_packages_init(Lisp *L);
void lisp_set_current_package(Lisp *L, Symbol *pkg_name);
LispObject *lisp_symbol_object(Lisp *L, Symbol *sym);
/* Compatibility wrappers. */
LispObject *env_lookup_symbol(Environment *env, Symbol *sym);
int env_set_symbol(Environment *env, Symbol *sym, LispObject *value);
LispObject *env_lookup_in_package(Environment *env, Symbol *sym, Symbol *package);
int env_set_in_package(Environment *env, Symbol *sym, Symbol *package, LispObject *value);
void env_free(Environment *env);
Symbol *env_current_package(Environment *env);
/* Call stack — dynamic-extent state owned by the interpreter (like the eval
 * frame stack): it describes what is currently *active*, not what is
 * reachable. Frames snapshot it and restore it on a non-local exit. */
void push_call_frame(Lisp *L, const char *function_name);
/* Like push_call_frame, also recording the callable's definition environment
 * and package so backquote renaming/hygiene uses its own scope. */
void push_call_frame_closure(Lisp *L, const char *function_name, Environment *closure);
void push_call_frame_context(Lisp *L, const char *function_name, Environment *closure,
                             Package *package);
void pop_call_frame(Lisp *L);
LispObject *capture_call_stack(Lisp *L);

/* Completion context for position-aware completion */
typedef enum
{
    LISP_COMPLETE_ALL,      /* Any symbol */
    LISP_COMPLETE_CALLABLE, /* Functions, macros, special forms only */
    LISP_COMPLETE_VARIABLE  /* Variables only (not callable) */
} LispCompleteContext;

/* Completion functions */
char **lisp_get_completions(Environment *env, const char *prefix, LispCompleteContext ctx);
void lisp_free_completions(char **completions);

/* List utilities */
LispObject *lisp_car(LispObject *obj);
LispObject *lisp_cdr(LispObject *obj);

/* c*r combination helpers */
LispObject *lisp_caar(LispObject *obj);
LispObject *lisp_cadr(LispObject *obj);
LispObject *lisp_cdar(LispObject *obj);
LispObject *lisp_cddr(LispObject *obj);
LispObject *lisp_caddr(LispObject *obj);
LispObject *lisp_cadddr(LispObject *obj);
LispObject *lisp_cdddr(LispObject *obj);

/* Regex helper functions */
pcre2_code *compile_regex_pattern(const char *pattern, char **error_msg);
pcre2_match_data *execute_regex(pcre2_code *re, const char *subject);
char *extract_capture(pcre2_match_data *match_data, const char *subject, int capture_num);
int get_capture_count(pcre2_code *re);
void free_regex_resources(pcre2_code *re, pcre2_match_data *match_data);

/* Accessor macros for the LispObject value (LISP_TYPE, LISP_INT_VAL, ...).
 * Pulled in last so it can reference everything declared above. */
#include "lisp_value.h"

#endif /* LISP_H */
