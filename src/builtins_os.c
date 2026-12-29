/* builtins_os.c - the `os` module (granted by lisp_register_os). */

#include "builtins_internal.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif

/* Read an environment variable.
 * Takes: String (variable name)
 * Returns: String (value) or nil if not set
 */
static LispObject *builtin_os_getenv(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    if (args == NIL)
        return lisp_raise_typed(L, sym_program_error, "os:getenv requires 1 argument");

    LispObject *name = lisp_car(args);
    if (LISP_TYPE(name) != LISP_STRING)
        return lisp_raise_typed(L, sym_type_error, "os:getenv requires a string argument");

    const char *value = getenv(LISP_STR_VAL(name));
    if (!value)
        return NIL;

    return lisp_make_string(value);
}

/* ========================================================================== */
/* Sleep                                                                      */
/* ========================================================================== */

static LispObject *builtin_os_sleep(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;

    if (args == NIL)
        return lisp_raise_typed(L, sym_program_error, "os:sleep requires 1 argument");

    LispObject *arg = LISP_CAR(args);
    if (LISP_TYPE(arg) != LISP_INTEGER)
        return lisp_raise_typed(L, sym_type_error, "os:sleep: argument must be an integer");

    long long ms = LISP_INT_VAL(arg);
    if (ms < 0)
        return lisp_raise_typed(L, sym_type_error, "os:sleep: duration cannot be negative");

#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000;
    nanosleep(&ts, NULL);
#endif

    return LISP_TRUE;
}

static const LispExport os_exports[] = {
    { "getenv", builtin_os_getenv, "Read an environment variable; nil when unset." },
    { "sleep", builtin_os_sleep, "Sleep for the given milliseconds." },
    { NULL, NULL, NULL },
};

void lisp_register_os(Lisp *L)
{
    if (!L)
        return;
    lisp_define_module(L, "os", os_exports);
}
