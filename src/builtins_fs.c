/* builtins_fs.c - the `fs` module (granted by lisp_register_fs).
 *
 * Files and directories leave core: obtaining a stream or touching the
 * filesystem is a grant. Working with a stream you already hold (close,
 * read-line, write-string, read-bytes, ...) stays in core. */

#include "builtins_internal.h"
#include "condition_internal.h"
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

/* Peek up to 4 KB of the file looking for a \r\n pair. If found, set
 * the stream's eol to "\r\n"; otherwise leave it as "\n". Restores
 * the file position so the probe is invisible to subsequent reads. */
static void detect_eol_from_file(LispObject *stream_obj)
{
    FILE *fp = LISP_FILE_FP(stream_obj);
    if (fp == NULL) {
        return;
    }
    long saved_pos = ftell(fp);
    if (saved_pos < 0) {
        return; /* non-seekable stream — keep default */
    }
    char probe[4096];
    size_t n = fread(probe, 1, sizeof(probe), fp);
    /* Restore position regardless of what we found. */
    fseek(fp, saved_pos, SEEK_SET);
    for (size_t i = 0; i + 1 < n; i++) {
        if (probe[i] == '\r' && probe[i + 1] == '\n') {
            LISP_FILE_EOL(stream_obj)
            [0] = '\r';
            LISP_FILE_EOL(stream_obj)
            [1] = '\n';
            LISP_FILE_EOL(stream_obj)
            [2] = '\0';
            return;
        }
    }
}

static LispObject *builtin_fs_open(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    if (args == NIL) {
        return lisp_raise_typed(L, sym_program_error, "fs:open requires at least 1 argument");
    }

    LispObject *filename_obj = lisp_car(args);
    if (LISP_TYPE(filename_obj) != LISP_STRING) {
        return lisp_raise_typed(L, sym_type_error, "fs:open requires a string filename");
    }

    /* Default mode is "r" (read) */
    const char *mode = "r";
    LispObject *rest = lisp_cdr(args);
    if (rest != NIL && rest != NULL) {
        LispObject *mode_obj = lisp_car(rest);
        if (LISP_TYPE(mode_obj) != LISP_STRING) {
            return lisp_raise_typed(L, sym_type_error, "fs:open mode must be a string");
        }
        mode = LISP_STR_VAL(mode_obj);
        rest = lisp_cdr(rest);
    }

    FILE *file = file_open(LISP_STR_VAL(filename_obj), mode);
    if (file == NULL) {
        char error[512];
        snprintf(error, sizeof(error), "fs:open: cannot open file '%s'", LISP_STR_VAL(filename_obj));
        return lisp_raise_typed_data(L, sym_file_error, error, filename_obj);
    }

    LispObject *stream = lisp_make_file_stream(L, file);

    /* Optional third argument: explicit EOL style ("\n" or "\r\n"). */
    if (rest != NIL && rest != NULL) {
        LispObject *eol_obj = lisp_car(rest);
        if (eol_obj != NIL && eol_obj != NULL) {
            if (LISP_TYPE(eol_obj) != LISP_STRING) {
                fclose(file);
                LISP_FILE_FP(stream) = NULL;
                lisp_handle_unregister(L, stream);
                return lisp_raise_typed(L, sym_type_error, "fs:open: eol argument must be a string or nil");
            }
            const char *e = LISP_STR_VAL(eol_obj);
            if (strcmp(e, "\n") == 0) {
                LISP_FILE_EOL(stream)
                [0] = '\n';
                LISP_FILE_EOL(stream)
                [1] = '\0';
            } else if (strcmp(e, "\r\n") == 0) {
                LISP_FILE_EOL(stream)
                [0] = '\r';
                LISP_FILE_EOL(stream)
                [1] = '\n';
                LISP_FILE_EOL(stream)
                [2] = '\0';
            } else {
                fclose(file);
                LISP_FILE_FP(stream) = NULL;
                lisp_handle_unregister(L, stream);
                return lisp_raise_typed(L, sym_type_error, "fs:open: eol must be \"\\n\" or \"\\r\\n\"");
            }
            return stream;
        }
    }

    /* No explicit EOL: for read mode, auto-detect from the file bytes. */
    if (mode[0] == 'r') {
        detect_eol_from_file(stream);
    }

    return stream;
}

/* Delete a file (not a directory — use fs:delete-directory for directories). */
static LispObject *builtin_fs_delete(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("fs:delete");

    LispObject *filename_obj = lisp_car(args);
    if (LISP_TYPE(filename_obj) != LISP_STRING) {
        return lisp_raise_typed(L, sym_type_error, "fs:delete requires a string filename");
    }

    if (file_is_directory(LISP_STR_VAL(filename_obj))) {
        char errbuf[512];
        snprintf(errbuf, sizeof(errbuf),
                 "fs:delete: '%s' is a directory; use fs:delete-directory instead",
                 LISP_STR_VAL(filename_obj));
        return lisp_raise_typed_data(L, sym_file_error, errbuf, filename_obj);
    }

    /* Attempt to delete the file */
    if (file_remove(LISP_STR_VAL(filename_obj)) == 0) {
        /* Success */
        return NIL;
    } else {
        /* Failure - return error with errno message */
        char error[512];
        snprintf(error, sizeof(error), "fs:delete: failed to delete '%s': %s", LISP_STR_VAL(filename_obj),
                 strerror(errno));
        return lisp_raise_typed_data(L, sym_file_error, error, filename_obj);
    }
}

/* Load and evaluate a Lisp file */
static LispObject *builtin_fs_load(Lisp *L, LispObject *args, Environment *env)
{
    CHECK_ARGS_1("load");

    LispObject *filename_obj = lisp_car(args);
    if (LISP_TYPE(filename_obj) != LISP_STRING) {
        return lisp_raise_typed(L, sym_type_error, "fs:load requires a string filename");
    }

    /* Save current *package* and restore it on the normal path and on any
     * signal that unwinds out of the loaded file. */
    LispObject *volatile saved_pkg = env_lookup(env, LISP_SYM_VAL(sym_star_package_star));

    LispObject *result;
    LISP_UNWIND_PROTECT(L, result, lisp_load_file(L, LISP_STR_VAL(filename_obj), env), {
        if (saved_pkg)
            env_set(env, LISP_SYM_VAL(sym_star_package_star), saved_pkg);
    });

    /* Return the last evaluated expression, or nil if the file was empty */
    return result ? result : NIL;
}

/* Read a whole file as exact bytes (binary; NUL and 0xFF survive). */
static LispObject *builtin_fs_read_file(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("fs:read-file");

    LispObject *filename_obj = lisp_car(args);
    if (LISP_TYPE(filename_obj) != LISP_STRING) {
        return lisp_raise_typed(L, sym_type_error, "fs:read-file requires a string filename");
    }

    FILE *file = file_open(LISP_STR_VAL(filename_obj), "rb");
    if (file == NULL) {
        char error[512];
        snprintf(error, sizeof(error), "fs:read-file: cannot open file '%s'",
                 LISP_STR_VAL(filename_obj));
        return lisp_raise_typed_data(L, sym_file_error, error, filename_obj);
    }

    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return lisp_raise_typed(L, sym_file_error, "fs:read-file: fseek failed");
    }
    long size = ftell(file);
    if (size < 0) {
        fclose(file);
        return lisp_raise_typed(L, sym_file_error, "fs:read-file: ftell failed");
    }
    rewind(file);

    LispObject *bv = lisp_make_bytevector((size_t)size);
    size_t got = fread(LISP_BYTEVECTOR_DATA(bv), 1, (size_t)size, file);
    fclose(file);
    if (got != (size_t)size) {
        return lisp_raise_typed(L, sym_file_error, "fs:read-file: short read");
    }
    return bv;
}

/* Write a string (its UTF-8 bytes, no NUL) or bytevector to a file,
 * replacing its contents. Binary: no EOL translation. */
static LispObject *builtin_fs_write_file(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_2("fs:write-file");

    LispObject *filename_obj = lisp_car(args);
    LispObject *data = lisp_car(lisp_cdr(args));
    if (LISP_TYPE(filename_obj) != LISP_STRING)
        return lisp_raise_typed(L, sym_type_error, "fs:write-file requires a string filename");

    const unsigned char *bytes;
    size_t len;
    if (LISP_TYPE(data) == LISP_STRING) {
        bytes = (const unsigned char *)LISP_STR_VAL(data);
        len = strlen((const char *)bytes);
    } else if (LISP_TYPE(data) == LISP_BYTEVECTOR) {
        bytes = LISP_BYTEVECTOR_DATA(data);
        len = LISP_BYTEVECTOR_LEN(data);
    } else {
        return lisp_raise_typed(L, sym_type_error,
                                "fs:write-file: data must be a string or bytevector");
    }

    FILE *file = file_open(LISP_STR_VAL(filename_obj), "wb");
    if (file == NULL) {
        char error[512];
        snprintf(error, sizeof(error), "fs:write-file: cannot open '%s': %s",
                 LISP_STR_VAL(filename_obj), strerror(errno));
        return lisp_raise_typed_data(L, sym_file_error, error, filename_obj);
    }
    size_t written = len ? fwrite(bytes, 1, len, file) : 0;
    int failed = (written != len) || fclose(file) != 0;
    if (failed)
        return lisp_raise_typed(L, sym_file_error, "fs:write-file: write failed");
    return LISP_TRUE;
}

/* Prepend a directory to the host-owned load path. */
static LispObject *builtin_fs_add_load_path(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("fs:add-load-path");
    LispObject *dir = lisp_car(args);
    if (LISP_TYPE(dir) != LISP_STRING)
        return lisp_raise_typed(L, sym_type_error, "fs:add-load-path requires a string directory");
    lisp_add_load_path(L, LISP_STR_VAL(dir));
    return env_lookup(L->env, LISP_SYM_VAL(sym_star_load_path_star));
}

/* ========================================================================== */
/* Directories and paths                                                      */
/* ========================================================================== */

/* Get user's home directory path (cross-platform)
 * Unix/Linux/macOS: $HOME
 * Windows: %USERPROFILE% or %HOMEDRIVE%%HOMEPATH%
 * Returns: String with home directory or NIL if not found
 */
static LispObject *builtin_fs_home_directory(Lisp *L, LispObject *args, Environment *env)
{
    (void)L;
    (void)args; /* Takes no arguments */
    (void)env;

    const char *home = NULL;

#if defined(_WIN32) || defined(_WIN64)
    /* Windows: Try USERPROFILE first */
    home = getenv("USERPROFILE");

    /* Fallback: HOMEDRIVE + HOMEPATH */
    if (home == NULL) {
        const char *homedrive = getenv("HOMEDRIVE");
        const char *homepath = getenv("HOMEPATH");

        if (homedrive != NULL && homepath != NULL) {
            size_t len = strlen(homedrive) + strlen(homepath) + 1;
            char *combined = GC_malloc(len);
            snprintf(combined, len, "%s%s", homedrive, homepath);
            home = combined;
        }
    }
#else
    /* Unix/Linux/macOS: Use HOME */
    home = getenv("HOME");
#endif

    if (home == NULL) {
        return NIL; /* No home directory found */
    }

    return lisp_make_string(home);
}

/* Return the current working directory.
 * Racket style: (fs:current-directory)
 * Unix/Linux/macOS: getcwd()
 * Windows: GetCurrentDirectory()
 * Returns: String with the current working directory path
 */
static LispObject *builtin_fs_current_directory(Lisp *L, LispObject *args, Environment *env)
{
    (void)args;
    (void)env;

    char buf[4096];
#if defined(_WIN32) || defined(_WIN64)
    DWORD len = GetCurrentDirectoryA(sizeof(buf), buf);
    if (len == 0 || len >= sizeof(buf))
        return lisp_raise_typed(L, sym_file_error, "fs:current-directory: cannot determine current directory");
#else
    if (getcwd(buf, sizeof(buf)) == NULL)
        return lisp_raise_typed(L, sym_file_error, "fs:current-directory: cannot determine current directory");
#endif

    return lisp_make_string(buf);
}

/* Expand ~/ in file paths to home directory (cross-platform)
 * Takes: String (file path)
 * Returns: String (expanded path) or original if no ~/ prefix
 * Example: (fs:expand "~/config.lisp") => "/home/user/config.lisp"
 */
static LispObject *builtin_fs_expand(Lisp *L, LispObject *args, Environment *env)
{
    CHECK_ARGS_1("fs:expand");

    LispObject *path_obj = lisp_car(args);
    if (LISP_TYPE(path_obj) != LISP_STRING) {
        return lisp_raise_typed(L, sym_type_error, "fs:expand requires a string argument");
    }

    const char *path = LISP_STR_VAL(path_obj);

    /* Check if path starts with ~/ */
    if (path[0] != '~' || (path[1] != '/' && path[1] != '\\' && path[1] != '\0')) {
        /* Not a ~/ path - return original */
        return path_obj;
    }

    /* Get home directory */
    LispObject *home_obj = builtin_fs_home_directory(L, NIL, env);
    if (home_obj == NIL || LISP_TYPE(home_obj) != LISP_STRING) {
        /* No home directory - return error */
        return lisp_raise_typed(L, sym_file_error, "fs:expand: cannot determine home directory");
    }

    const char *home = LISP_STR_VAL(home_obj);

    /* Calculate expanded path length */
    /* If path is just "~", use home directory directly */
    if (path[1] == '\0') {
        return home_obj;
    }

    /* Skip ~/ or ~\ */
    const char *rest = path + 2;

    /* Build expanded path: home + / + rest */
    size_t home_len = strlen(home);
    size_t rest_len = strlen(rest);
    size_t total_len = home_len + 1 + rest_len + 1;

    char *expanded = GC_malloc(total_len);

#if defined(_WIN32) || defined(_WIN64)
    /* Windows: Use backslash separator */
    snprintf(expanded, total_len, "%s\\%s", home, rest);
#else
    /* Unix: Use forward slash separator */
    snprintf(expanded, total_len, "%s/%s", home, rest);
#endif

    return lisp_make_string(expanded);
}

/* Return platform-specific user data directory for an application.
 * Takes: String (app name)
 * Returns: String (path, not created) or error
 * Unix: $XDG_DATA_HOME/app or ~/.local/share/app
 * Windows: %LOCALAPPDATA%\app or %APPDATA%\app (or XDG_DATA_HOME if set)
 */
static LispObject *builtin_fs_data_directory(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    if (args == NIL)
        return lisp_raise_typed(L, sym_program_error, "fs:data-directory requires 1 argument");

    LispObject *app = lisp_car(args);
    if (LISP_TYPE(app) != LISP_STRING)
        return lisp_raise_typed(L, sym_type_error, "fs:data-directory requires a string argument");

    const char *app_name = LISP_STR_VAL(app);
    char path[PATH_MAX];

#if defined(_WIN32) || defined(_WIN64)
    const char *xdg_data = getenv("XDG_DATA_HOME");
    if (xdg_data && xdg_data[0]) {
        snprintf(path, sizeof(path), "%s\\%s", xdg_data, app_name);
    } else {
        const char *dir = getenv("LOCALAPPDATA");
        if (!dir)
            dir = getenv("APPDATA");
        if (!dir)
            return lisp_raise_typed(L, sym_file_error, "fs:data-directory: cannot determine data directory");
        snprintf(path, sizeof(path), "%s\\%s", dir, app_name);
    }
#else
    const char *dir = getenv("XDG_DATA_HOME");
    if (dir && dir[0]) {
        snprintf(path, sizeof(path), "%s/%s", dir, app_name);
    } else {
        const char *home = getenv("HOME");
        if (!home)
            return lisp_raise_typed(L, sym_file_error, "fs:data-directory: cannot determine home directory");
        snprintf(path, sizeof(path), "%s/.local/share/%s", home, app_name);
    }
#endif

    return lisp_make_string(path);
}

/* Return platform-specific user config directory for an application.
 * Takes: String (app name)
 * Returns: String (path, not created) or error
 * Unix: $XDG_CONFIG_HOME/app or ~/.config/app
 * Windows: %APPDATA%\app (or XDG_CONFIG_HOME if set)
 */
static LispObject *builtin_fs_config_directory(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    if (args == NIL)
        return lisp_raise_typed(L, sym_program_error, "fs:config-directory requires 1 argument");

    LispObject *app = lisp_car(args);
    if (LISP_TYPE(app) != LISP_STRING)
        return lisp_raise_typed(L, sym_type_error, "fs:config-directory requires a string argument");

    const char *app_name = LISP_STR_VAL(app);
    char path[PATH_MAX];

#if defined(_WIN32) || defined(_WIN64)
    const char *xdg = getenv("XDG_CONFIG_HOME");
    if (xdg && xdg[0]) {
        snprintf(path, sizeof(path), "%s\\%s", xdg, app_name);
    } else {
        const char *dir = getenv("APPDATA");
        if (!dir)
            return lisp_raise_typed(L, sym_file_error, "fs:config-directory: cannot determine config directory");
        snprintf(path, sizeof(path), "%s\\%s", dir, app_name);
    }
#else
    const char *dir = getenv("XDG_CONFIG_HOME");
    if (dir && dir[0]) {
        snprintf(path, sizeof(path), "%s/%s", dir, app_name);
    } else {
        const char *home = getenv("HOME");
        if (!home)
            return lisp_raise_typed(L, sym_file_error, "fs:config-directory: cannot determine home directory");
        snprintf(path, sizeof(path), "%s/.config/%s", home, app_name);
    }
#endif

    return lisp_make_string(path);
}

/* Check if a file or directory exists.
 * Takes: String (path)
 * Returns: #t or nil
 */
static LispObject *builtin_fs_exists_question(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    if (args == NIL)
        return lisp_raise_typed(L, sym_program_error, "fs:exists? requires 1 argument");

    LispObject *path = lisp_car(args);
    if (LISP_TYPE(path) != LISP_STRING)
        return lisp_raise_typed(L, sym_type_error, "fs:exists? requires a string argument");

    return file_exists(LISP_STR_VAL(path)) ? LISP_TRUE : NIL;
}

/* Create directory and all parents (mkdir -p).
 * Takes: String (path)
 * Returns: #t or error
 */
static LispObject *builtin_fs_mkdir(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    if (args == NIL)
        return lisp_raise_typed(L, sym_program_error, "fs:mkdir requires 1 argument");

    LispObject *path = lisp_car(args);
    if (LISP_TYPE(path) != LISP_STRING)
        return lisp_raise_typed(L, sym_type_error, "fs:mkdir requires a string argument");

    if (file_exists(LISP_STR_VAL(path)))
        return LISP_TRUE;

    if (file_mkdir_p(LISP_STR_VAL(path)) != 0) {
        char errbuf[256];
        snprintf(errbuf, sizeof(errbuf), "fs:mkdir: %s: %s", LISP_STR_VAL(path),
                 strerror(errno));
        return lisp_raise_typed_data(L, sym_file_error, errbuf, path);
    }

    return LISP_TRUE;
}

/* Delete a directory.
 * (fs:delete-directory path)            — delete empty directory only
 * (fs:delete-directory path :recursive) — delete directory and all contents
 * Like Emacs Lisp's fs:delete-directory with :recursive keyword. */
static LispObject *builtin_fs_delete_directory(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    if (args == NIL)
        return lisp_raise_typed(L, sym_program_error, "fs:delete-directory requires at least 1 argument");

    LispObject *path = lisp_car(args);
    if (LISP_TYPE(path) != LISP_STRING)
        return lisp_raise_typed(L, sym_type_error, "fs:delete-directory requires a string path");

    int recursive = 0;
    LispObject *recursive_kw = lisp_make_keyword(L, ":recursive");
    LispObject *rest = lisp_cdr(args);
    while (rest != NIL) {
        LispObject *kw = lisp_car(rest);
        if (kw == recursive_kw) {
            recursive = 1;
            break;
        }
        rest = lisp_cdr(rest);
    }

    if (!file_is_directory(LISP_STR_VAL(path))) {
        char errbuf[512];
        snprintf(errbuf, sizeof(errbuf),
                 "fs:delete-directory: '%s' is not a directory",
                 LISP_STR_VAL(path));
        return lisp_raise_typed_data(L, sym_file_error, errbuf, path);
    }

    if (file_remove_directory(LISP_STR_VAL(path), recursive) != 0) {
        char errbuf[512];
        snprintf(errbuf, sizeof(errbuf),
                 "fs:delete-directory: failed to delete '%s': %s",
                 LISP_STR_VAL(path), strerror(errno));
        return lisp_raise_typed_data(L, sym_file_error, errbuf, path);
    }

    return NIL;
}

static LispObject *builtin_fs_directory_question(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    CHECK_ARGS_1("fs:directory?");

    LispObject *path = lisp_car(args);
    if (LISP_TYPE(path) != LISP_STRING)
        return lisp_raise_typed(L, sym_type_error, "fs:directory? requires a string path");

    return file_is_directory(LISP_STR_VAL(path)) ? LISP_TRUE : NIL;
}

/* Return the system temporary file directory.
 * Emacs Lisp style: (fs:temp-directory)
 * Unix: $TMPDIR or /tmp
 * Windows: GetTempPath() (checks %TEMP%, %TMP%, %USERPROFILE%)
 * Returns: String with temp directory path
 */
static LispObject *builtin_fs_temp_directory(Lisp *L, LispObject *args, Environment *env)
{
    (void)args;
    (void)env;

    char buf[4096];
    if (file_temp_directory(buf, sizeof(buf)) != 0)
        return lisp_raise_typed(L, sym_file_error, "fs:temp-directory: cannot determine temp directory");

    return lisp_make_string(buf);
}

/* Create a unique temporary file or directory.
 * Emacs Lisp style: (fs:make-temp-file prefix &optional :directory)
 * Creates a temp file by default, or a temp directory with :directory keyword.
 * Returns: String with the created path
 */
static LispObject *builtin_fs_make_temp_file(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;
    if (args == NIL)
        return lisp_raise_typed(L, sym_program_error, "fs:make-temp-file requires at least 1 argument");

    LispObject *prefix_obj = lisp_car(args);
    if (LISP_TYPE(prefix_obj) != LISP_STRING)
        return lisp_raise_typed(L, sym_type_error, "fs:make-temp-file requires a string prefix");

    int make_dir = 0;
    LispObject *directory_kw = lisp_make_keyword(L, ":directory");
    LispObject *rest = lisp_cdr(args);
    while (rest != NIL) {
        if (lisp_car(rest) == directory_kw) {
            make_dir = 1;
            break;
        }
        rest = lisp_cdr(rest);
    }

    char buf[8192];
    const char *prefix = LISP_STR_VAL(prefix_obj);
    int rc;

    if (make_dir)
        rc = file_make_temp_dir(prefix, buf, sizeof(buf));
    else
        rc = file_make_temp_file(prefix, buf, sizeof(buf));

    if (rc != 0)
        return lisp_raise_typed(L, sym_file_error, "fs:make-temp-file: failed to create temp file");

    return lisp_make_string(buf);
}

/* ========================================================================== */
/* Package saving                                                             */
/* ========================================================================== */

/* Check if a value needs constructor forms (not just lisp_print + quote) */
static int needs_constructor(LispObject *obj)
{
    if (obj == NULL || obj == NIL)
        return 0;
    switch (LISP_TYPE(obj)) {
    case LISP_LAMBDA:
    case LISP_MACRO:
    case LISP_BUILTIN:
    case LISP_HASH_TABLE:
        return 1;
    case LISP_CONS:
    {
        LispObject *cur = obj;
        while (cur != NIL && LISP_TYPE(cur) == LISP_CONS) {
            if (needs_constructor(lisp_car(cur)))
                return 1;
            cur = lisp_cdr(cur);
        }
        if (cur != NIL && needs_constructor(cur))
            return 1;
        return 0;
    }
    case LISP_VECTOR:
        for (size_t i = 0; i < LISP_VECTOR_SIZE(obj); i++) {
            if (needs_constructor(LISP_VECTOR_ITEMS(obj)[i]))
                return 1;
        }
        return 0;
    default:
        return 0;
    }
}

/* Write a string to FILE with proper escaping for Lisp readability */
static void write_escaped_string(FILE *f, const char *str)
{
    fputc('"', f);
    for (const char *p = str; *p; p++) {
        switch (*p) {
        case '\\':
            fputs("\\\\", f);
            break;
        case '"':
            fputs("\\\"", f);
            break;
        case '\n':
            fputs("\\n", f);
            break;
        case '\t':
            fputs("\\t", f);
            break;
        case '\r':
            fputs("\\r", f);
            break;
        default:
            fputc(*p, f);
            break;
        }
    }
    fputc('"', f);
}

/* Extracted lambda tracking for :defun mode */
typedef struct ExtractedLambda
{
    LispObject *obj;
    char name[256];
    struct ExtractedLambda *next;
} ExtractedLambda;

static void collect_lambdas(LispObject *val, ExtractedLambda **list, int *counter,
                            const char *binding_name)
{
    if (val == NULL || val == NIL)
        return;
    switch (LISP_TYPE(val)) {
    case LISP_LAMBDA:
    {
        /* Check if already collected (pointer equality) */
        for (ExtractedLambda *e = *list; e != NULL; e = e->next) {
            if (e->obj == val)
                return;
        }
        ExtractedLambda *entry = GC_MALLOC(sizeof(ExtractedLambda));
        entry->obj = val;
        if (LISP_LAMBDA_NAME(val) && strncmp(LISP_LAMBDA_NAME(val), "lambda", 6) != 0) {
            snprintf(entry->name, sizeof(entry->name), "%s", LISP_LAMBDA_NAME(val));
        } else {
            snprintf(entry->name, sizeof(entry->name), "%s--fn-%d", binding_name, (*counter)++);
        }
        entry->next = NULL;
        /* Append to end of list to maintain discovery order */
        if (*list == NULL) {
            *list = entry;
        } else {
            ExtractedLambda *tail = *list;
            while (tail->next != NULL)
                tail = tail->next;
            tail->next = entry;
        }
        /* Recurse into lambda body to find nested lambdas */
        LispObject *body = LISP_LAMBDA_BODY(val);
        while (body != NIL && LISP_TYPE(body) == LISP_CONS) {
            collect_lambdas(lisp_car(body), list, counter, binding_name);
            body = lisp_cdr(body);
        }
        break;
    }
    case LISP_CONS:
    {
        LispObject *cur = val;
        while (cur != NIL && LISP_TYPE(cur) == LISP_CONS) {
            collect_lambdas(lisp_car(cur), list, counter, binding_name);
            cur = lisp_cdr(cur);
        }
        if (cur != NIL)
            collect_lambdas(cur, list, counter, binding_name);
        break;
    }
    case LISP_VECTOR:
        for (size_t i = 0; i < LISP_VECTOR_SIZE(val); i++) {
            collect_lambdas(LISP_VECTOR_ITEMS(val)[i], list, counter, binding_name);
        }
        break;
    case LISP_HASH_TABLE:
    {
        struct HashEntry **buckets = (struct HashEntry **)LISP_HT_BUCKETS(val);
        size_t bucket_count = LISP_HT_BUCKET_COUNT(val);
        for (size_t i = 0; i < bucket_count; i++) {
            struct HashEntry *entry = buckets[i];
            while (entry != NULL) {
                collect_lambdas(entry->value, list, counter, binding_name);
                entry = entry->next;
            }
        }
        break;
    }
    default:
        break;
    }
}

static const char *find_lambda_name(ExtractedLambda *list, LispObject *obj)
{
    for (ExtractedLambda *e = list; e != NULL; e = e->next) {
        if (e->obj == obj)
            return e->name;
    }
    return NULL;
}

static void write_defun(FILE *f, const char *name, LispObject *lambda)
{
    fprintf(f, "(defun %s %s", name, lisp_print(LISP_LAMBDA_PARAMS(lambda)));
    if (LISP_LAMBDA_DOCSTRING(lambda)) {
        fprintf(f, "\n  ");
        write_escaped_string(f, LISP_LAMBDA_DOCSTRING(lambda));
    }
    LispObject *body = LISP_LAMBDA_BODY(lambda);
    while (body != NIL && LISP_TYPE(body) == LISP_CONS) {
        fprintf(f, "\n  %s", lisp_print(lisp_car(body)));
        body = lisp_cdr(body);
    }
    fprintf(f, ")\n\n");
}

static void write_value_expr(FILE *f, LispObject *val, ExtractedLambda *extracted)
{
    if (val == NULL || val == NIL) {
        fprintf(f, "nil");
        return;
    }
    switch (LISP_TYPE(val)) {
    case LISP_LAMBDA:
    {
        /* In defun mode, emit extracted name instead of inline lambda */
        const char *extracted_name = extracted ? find_lambda_name(extracted, val) : NULL;
        if (extracted_name) {
            fprintf(f, "%s", extracted_name);
        } else {
            fprintf(f, "(lambda %s", lisp_print(LISP_LAMBDA_PARAMS(val)));
            /* Emit docstring if present */
            if (LISP_LAMBDA_DOCSTRING(val)) {
                fprintf(f, " ");
                write_escaped_string(f, LISP_LAMBDA_DOCSTRING(val));
            }
            LispObject *body = LISP_LAMBDA_BODY(val);
            while (body != NIL && LISP_TYPE(body) == LISP_CONS) {
                fprintf(f, " %s", lisp_print(lisp_car(body)));
                body = lisp_cdr(body);
            }
            fprintf(f, ")");
        }
        break;
    }
    case LISP_MACRO:
    {
        /* Macros are handled at the define level, but if we get here
           (e.g. nested in a list), emit as a lambda-like form */
        fprintf(f, "(lambda %s", lisp_print(LISP_MACRO_PARAMS(val)));
        if (LISP_MACRO_DOCSTRING(val)) {
            fprintf(f, " ");
            write_escaped_string(f, LISP_MACRO_DOCSTRING(val));
        }
        LispObject *body = LISP_MACRO_BODY(val);
        while (body != NIL && LISP_TYPE(body) == LISP_CONS) {
            fprintf(f, " %s", lisp_print(lisp_car(body)));
            body = lisp_cdr(body);
        }
        fprintf(f, ")");
        break;
    }
    case LISP_BUILTIN:
        /* Emit the builtin's name as a symbol reference */
        fprintf(f, "%s", LISP_BUILTIN_NAME(val));
        break;
    case LISP_HASH_TABLE:
    {
        fprintf(f, "(let ((ht (make-hash-table)))");
        struct HashEntry **buckets = (struct HashEntry **)LISP_HT_BUCKETS(val);
        size_t bucket_count = LISP_HT_BUCKET_COUNT(val);
        for (size_t i = 0; i < bucket_count; i++) {
            struct HashEntry *entry = buckets[i];
            while (entry != NULL) {
                fprintf(f, " (hash-set! ht ");
                write_value_expr(f, entry->key, extracted);
                fprintf(f, " ");
                write_value_expr(f, entry->value, extracted);
                fprintf(f, ")");
                entry = entry->next;
            }
        }
        fprintf(f, " ht)");
        break;
    }
    case LISP_CONS:
    {
        if (needs_constructor(val)) {
            /* Use (list ...) constructor form */
            fprintf(f, "(list");
            LispObject *cur = val;
            while (cur != NIL && LISP_TYPE(cur) == LISP_CONS) {
                fprintf(f, " ");
                write_value_expr(f, lisp_car(cur), extracted);
                cur = lisp_cdr(cur);
            }
            if (cur != NIL) {
                /* Dotted pair - can't use list, fall back to cons */
                /* This is a rare edge case */
                fprintf(f, " . ");
                write_value_expr(f, cur, extracted);
            }
            fprintf(f, ")");
        } else {
            fprintf(f, "'%s", lisp_print(val));
        }
        break;
    }
    case LISP_VECTOR:
    {
        if (needs_constructor(val)) {
            fprintf(f, "(vector");
            for (size_t i = 0; i < LISP_VECTOR_SIZE(val); i++) {
                fprintf(f, " ");
                write_value_expr(f, LISP_VECTOR_ITEMS(val)[i], extracted);
            }
            fprintf(f, ")");
        } else {
            fprintf(f, "%s", lisp_print(val));
        }
        break;
    }
    case LISP_BOOLEAN:
        fprintf(f, "%s", LISP_BOOL_VAL(val) ? "#t" : "#f");
        break;
    case LISP_SYMBOL:
        /* Quote the symbol to prevent evaluation */
        fprintf(f, "'%s", lisp_print(val));
        break;
    default:
        /* Numbers, integers, chars, strings, keywords — lisp_print roundtrips */
        fprintf(f, "%s", lisp_print(val));
        break;
    }
}

/* Save user session bindings to a file */
static LispObject *builtin_fs_save_package(Lisp *L, LispObject *args, Environment *env)
{
    if (args == NIL) {
        return lisp_raise_typed(L, sym_program_error, "fs:save-package requires 1-2 arguments");
    }

    LispObject *first_arg = lisp_car(args);
    LispObject *filename_obj = first_arg;
    Package *target_pkg = NULL;
    int defun_mode = 0;
    int format_mode = 0;

    /* Scan remaining args for package name, :defun, and :format keywords */
    LispObject *rest = lisp_cdr(args);
    while (rest != NIL && LISP_TYPE(rest) == LISP_CONS) {
        LispObject *arg = lisp_car(rest);
        if (LISP_TYPE(arg) == LISP_KEYWORD && strcmp(LISP_SYM_VAL(arg)->name, ":defun") == 0) {
            defun_mode = 1;
        } else if (LISP_TYPE(arg) == LISP_KEYWORD && strcmp(LISP_SYM_VAL(arg)->name, ":format") == 0) {
            format_mode = 1;
        } else if (LISP_TYPE(arg) == LISP_STRING) {
            target_pkg = lisp_package_ensure_named(L, LISP_STR_VAL(arg));
        } else if (LISP_TYPE(arg) == LISP_SYMBOL) {
            target_pkg = lisp_package_ensure(L, LISP_SYM_VAL(arg));
        }
        rest = lisp_cdr(rest);
    }
    if (target_pkg == NULL) {
        target_pkg = lisp_code_package(L, env);
    }

    if (LISP_TYPE(filename_obj) != LISP_STRING) {
        return lisp_raise_typed(L, sym_type_error, "fs:save-package requires a string filename");
    }

    FILE *f = file_open(LISP_STR_VAL(filename_obj), "w");
    if (f == NULL) {
        char error[512];
        snprintf(error, sizeof(error), "fs:save-package: cannot open '%s': %s", LISP_STR_VAL(filename_obj),
                 strerror(errno));
        return lisp_raise_typed_data(L, sym_file_error, error, filename_obj);
    }

    fprintf(f, ";; Ditty Lisp package saved by fs:save-package\n");
    fprintf(f, ";; Load with: (fs:load \"%s\")\n", LISP_STR_VAL(filename_obj));
    fprintf(f, "(in-package \"%s\")\n\n", target_pkg->name->name);

    /* Collect this package's own bindings (private and exported). */
    LispObject *bindings = NIL;
    if (target_pkg->bindings != NULL) {
        ENV_FOR_EACH_BINDING(target_pkg->bindings, binding)
        {
            if (binding->symbol == LISP_SYM_VAL(sym_star_package_star))
                continue;
            if (binding->symbol->base != NULL || binding->symbol->uninterned)
                continue;
            LispObject *name_obj = lisp_symbol_object(L, binding->symbol);
            LispObject *doc_obj = binding->docstring ? lisp_make_string(binding->docstring) : NIL;
            LispObject *info =
                lisp_make_cons(name_obj, lisp_make_cons(binding->value, lisp_make_cons(doc_obj, NIL)));
            bindings = lisp_make_cons(info, bindings);
        }
    }

    /* Iterate in definition order */
    LispObject *cur = bindings;
    while (cur != NIL && LISP_TYPE(cur) == LISP_CONS) {
        LispObject *info = lisp_car(cur);
        const char *name = lisp_print(lisp_car(info));
        LispObject *val = lisp_car(lisp_cdr(info));
        LispObject *doc_obj = lisp_car(lisp_cdr(lisp_cdr(info)));

        /* Skip non-serializable types */
        if (val != NULL && (LISP_TYPE(val) == LISP_FILE_STREAM ||
                            LISP_TYPE(val) == LISP_STRING_PORT ||
                            LISP_TYPE(val) == LISP_HANDLE)) {
            const char *kind = LISP_TYPE(val) == LISP_FILE_STREAM ? "file-stream"
                               : LISP_TYPE(val) == LISP_HANDLE    ? "handle"
                                                                  : "string-port";
            fprintf(f, ";; Skipped %s (non-serializable %s)\n", name, kind);
            cur = lisp_cdr(cur);
            continue;
        }

        if (val != NULL && LISP_TYPE(val) == LISP_MACRO) {
            /* Emit defmacro form */
            fprintf(f, "(defmacro %s %s", name, lisp_print(LISP_MACRO_PARAMS(val)));
            if (LISP_MACRO_DOCSTRING(val)) {
                fprintf(f, "\n  ");
                write_escaped_string(f, LISP_MACRO_DOCSTRING(val));
            }
            LispObject *body = LISP_MACRO_BODY(val);
            while (body != NIL && LISP_TYPE(body) == LISP_CONS) {
                fprintf(f, "\n  %s", lisp_print(lisp_car(body)));
                body = lisp_cdr(body);
            }
            fprintf(f, ")\n\n");
        } else if (defun_mode && val != NULL && LISP_TYPE(val) == LISP_LAMBDA) {
            /* Top-level lambda: emit as defun directly */
            write_defun(f, name, val);
        } else if (defun_mode && val != NULL) {
            /* Extract nested lambdas, emit defuns, then define */
            ExtractedLambda *extracted = NULL;
            int counter = 0;
            collect_lambdas(val, &extracted, &counter, name);
            for (ExtractedLambda *el = extracted; el != NULL; el = el->next) {
                write_defun(f, el->name, el->obj);
            }
            fprintf(f, "(define %s ", name);
            write_value_expr(f, val, extracted);
            fprintf(f, ")\n\n");
        } else {
            fprintf(f, "(define %s ", name);
            write_value_expr(f, val, NULL);
            fprintf(f, ")\n\n");
        }

        if (doc_obj != NULL && doc_obj != NIL && LISP_TYPE(doc_obj) == LISP_STRING &&
            (val == NULL || val == NIL ||
             (LISP_TYPE(val) != LISP_LAMBDA && LISP_TYPE(val) != LISP_MACRO))) {
            fprintf(f, "(set-documentation! '%s ", name);
            write_escaped_string(f, LISP_STR_VAL(doc_obj));
            fprintf(f, ")\n\n");
        }

        cur = lisp_cdr(cur);
    }

    fclose(f);

    /* Optionally format the output using lisp-fmt's format-file. */
    if (format_mode) {
        LispObject *fmt_sym = lisp_intern(L, "format-file");
        LispObject *fmt_func = lisp_resolve_value(L, env, LISP_SYM_VAL(fmt_sym));
        if (fmt_func == NULL) {
            /* Convenience for the old workflow: lisp-fmt.lisp loaded but not
             * use-package'd, call its exported format-file directly. */
            Package *lf = lisp_package_find(L, "lisp-fmt");
            Binding *fb = lf ? lisp_package_lookup(lf, LISP_SYM_VAL(fmt_sym)) : NULL;
            if (fb != NULL && lisp_package_is_exported(L, lf, LISP_SYM_VAL(fmt_sym)))
                fmt_func = fb->value;
        }
        if (fmt_func == NULL) {
            return lisp_raise_error(L, "fs:save-package: :format requires (require 'lisp-fmt) first");
        }
        LispObject *result = lisp_apply(L, fmt_func, lisp_make_cons(filename_obj, NIL), env);
        if (result != NULL && LISP_TYPE(result) == LISP_STRING) {
            FILE *f2 = file_open(LISP_STR_VAL(filename_obj), "w");
            if (f2 != NULL) {
                fputs(LISP_STR_VAL(result), f2);
                fclose(f2);
            }
        }
    }

    return LISP_TRUE;
}

static const LispExport fs_exports[] = {
    { "open", builtin_fs_open, "Open a file; returns a file stream." },
    { "delete", builtin_fs_delete, "Delete a file (not a directory)." },
    { "load", builtin_fs_load, "Load and evaluate a Lisp file; returns the last result." },
    { "read-file", builtin_fs_read_file, "Read a whole file as a bytevector (exact bytes)." },
    { "write-file", builtin_fs_write_file, "Write a string or bytevector to a file, replacing it." },
    { "exists?", builtin_fs_exists_question, "Return #t when the path exists." },
    { "directory?", builtin_fs_directory_question, "Return #t when the path is a directory." },
    { "mkdir", builtin_fs_mkdir, "Create a directory and all parents." },
    { "delete-directory", builtin_fs_delete_directory,
      "Delete a directory; :recursive deletes its contents too." },
    { "expand", builtin_fs_expand, "Expand a leading ~/ to the home directory." },
    { "current-directory", builtin_fs_current_directory, "Return the working directory." },
    { "home-directory", builtin_fs_home_directory, "Return the user's home directory, or nil." },
    { "data-directory", builtin_fs_data_directory, "Return the per-user data directory for an app." },
    { "config-directory", builtin_fs_config_directory, "Return the per-user config directory for an app." },
    { "temp-directory", builtin_fs_temp_directory, "Return the system temporary directory." },
    { "make-temp-file", builtin_fs_make_temp_file,
      "Create a unique temporary file (or directory with :directory)." },
    { "save-package", builtin_fs_save_package, "Save a package's bindings to a loadable Lisp file." },
    { "add-load-path", builtin_fs_add_load_path,
      "Prepend a directory to the host-owned library load path." },
    { NULL, NULL, NULL },
};

void lisp_register_fs(Lisp *L)
{
    if (!L)
        return;
    lisp_define_module(L, "fs", fs_exports);
}
