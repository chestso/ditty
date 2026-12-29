#include "builtins_internal.h"
#include <unistd.h>

#ifdef _WIN32
#include <windows.h>
#endif

/* Return a symbol identifying the operating system family.
 * Emacs Lisp style: 'gnu/linux, 'windows-nt, 'darwin, 'msys, 'cygwin, etc.
 * Takes no arguments.
 * Returns: Symbol
 */
static LispObject *builtin_system_type(Lisp *L, LispObject *args, Environment *env)
{
    (void)args;
    (void)env;

#if defined(_WIN32) || defined(_WIN64)
    return lisp_make_symbol(L, "windows-nt");
#elif defined(__CYGWIN__)
    /* MSYS2 (including UCRT64/MINGW64 shells) defines __CYGWIN__ and
     * uname -s returns "MINGW64_NT-..." or "MSYS_NT-...".  MSYS2 is a
     * Cygwin derivative, so we report it as 'msys rather than
     * 'cygwin — the distinction matters for tests that need to know
     * the filesystem is case-insensitive. */
    return lisp_make_symbol(L, "msys");
#elif defined(__APPLE__)
    return lisp_make_symbol(L, "darwin");
#elif defined(__linux__)
    return lisp_make_symbol(L, "gnu/linux");
#elif defined(__FreeBSD__)
    return lisp_make_symbol(L, "freebsd");
#elif defined(__NetBSD__)
    return lisp_make_symbol(L, "netbsd");
#elif defined(__OpenBSD__)
    return lisp_make_symbol(L, "openbsd");
#else
    return lisp_make_symbol(L, "unknown");
#endif
}

/* Return directory part of a path (everything before last separator, including separator).
 * Emacs Lisp style: (directory-file-name PATH) and (file-name-directory PATH)
 * Returns: String with directory part, or nil if no directory.
 */
static LispObject *builtin_file_name_directory(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("file-name-directory");

    LispObject *arg = lisp_car(args);
    if (LISP_TYPE(arg) != LISP_STRING) {
        return lisp_raise_typed(L, sym_type_error, "file-name-directory: argument must be a string");
    }

    const char *path = LISP_STR_VAL(arg);
    const char *last_sep = strrchr(path, '/');

#if defined(_WIN32) || defined(_WIN64)
    const char *last_backslash = strrchr(path, '\\');
    if (last_backslash && (!last_sep || last_backslash > last_sep))
        last_sep = last_backslash;
#endif

    if (last_sep == NULL)
        return NIL;

    size_t len = (size_t)(last_sep - path + 1);
    char *result = GC_malloc(len + 1);
    memcpy(result, path, len);
    result[len] = '\0';

    return lisp_make_string(result);
}

/* Return non-directory part of a path (filename after last separator).
 * Emacs Lisp style: (file-name-nondirectory PATH)
 * Returns: String with filename component.
 */
static LispObject *builtin_file_name_nondirectory(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("file-name-nondirectory");

    LispObject *arg = lisp_car(args);
    if (LISP_TYPE(arg) != LISP_STRING) {
        return lisp_raise_typed(L, sym_type_error, "file-name-nondirectory: argument must be a string");
    }

    const char *path = LISP_STR_VAL(arg);
    size_t path_len = strlen(path);
    if (path_len == 0)
        return lisp_make_string("");

    const char *last_sep = strrchr(path, '/');

#if defined(_WIN32) || defined(_WIN64)
    const char *last_backslash = strrchr(path, '\\');
    if (last_backslash && (!last_sep || last_backslash > last_sep))
        last_sep = last_backslash;
#endif

    if (last_sep == NULL)
        return lisp_make_string(path);

    /* If path ends with a separator, the non-directory part is empty */
    if (last_sep == path + path_len - 1)
        return lisp_make_string("");

    return lisp_make_string(last_sep + 1);
}

void register_filesystem_builtins(Lisp *L, Environment *env)
{
    REGISTER("system-type", builtin_system_type);
    REGISTER("file-name-directory", builtin_file_name_directory);
    REGISTER("directory-file-name", builtin_file_name_directory);
    REGISTER("file-name-nondirectory", builtin_file_name_nondirectory);
}
