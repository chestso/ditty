#include "builtins_internal.h"
#include "handle_wait.h"
#include "ditty/net.h"
#include "ditty_clock.h"

#include <signal.h>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#endif

/* ========================================================================== */
/* Sleep                                                                      */
/* ========================================================================== */

static LispObject *builtin_sleep(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;

    if (args == NIL)
        return lisp_raise_typed(L, sym_program_error, "sleep requires 1 argument");

    LispObject *arg = LISP_CAR(args);
    if (LISP_TYPE(arg) != LISP_INTEGER)
        return lisp_raise_typed(L, sym_type_error, "sleep: argument must be an integer");

    long long ms = LISP_INT_VAL(arg);
    if (ms < 0)
        return lisp_raise_typed(L, sym_type_error, "sleep: duration cannot be negative");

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

/* ========================================================================== */
/* Terminal state                                                             */
/* ========================================================================== */

static volatile sig_atomic_t winch_flag = 1;

#ifdef _WIN32
/* Console attachments and stdin classification, resolved once on first use.
 *
 * A Windows process reaches the console through its std handles when a
 * console host launched it (classic conhost, Windows Terminal). But when a
 * ConPTY embedder spawns it via PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, the
 * std handles are conhost's echo pipes: stdin never delivers a byte and
 * stdout is decoded using the console code page. Those cases are
 * indistinguishable from a deliberate pipe (an MSYS2 pty feeds a working
 * stdin pipe), so when a std handle is a pipe and the process has a
 * console, the console (CONIN$/CONOUT$) is kept alongside the pipe: the
 * ConPTY host delivers keys through the console while the pipe stays
 * silent, and the MSYS2 pty delivers through the pipe while its hidden
 * console stays silent. Waiting on both covers both, with no heuristics.
 *
 * Only pipes take the console fallback. A file, a character device (NUL,
 * CON) or a missing handle is a deliberate redirect: the console must not
 * steal typed keys from it, and stdout must not turn a log file into a
 * terminal. */
static HANDLE conin = INVALID_HANDLE_VALUE;      /* console input, or INVALID */
static HANDLE conout = INVALID_HANDLE_VALUE;     /* console output, or INVALID */
static HANDLE stdin_pipe = INVALID_HANDLE_VALUE; /* stdin when it is a pipe */
static int stdin_is_file = 0;                    /* stdin is a deliberate redirect (read it) */
static int stdin_eof = 0;                        /* the pipe source hit EOF (sticky) */
static int streams_resolved = 0;

static DWORD saved_in_mode = 0;
static DWORD saved_out_mode = 0;
static UINT saved_in_cp = 0;
static UINT saved_out_cp = 0;
static int raw_mode_saved = 0;

static void win_resolve_streams(void)
{
    if (streams_resolved)
        return;
    streams_resolved = 1;

    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode;
    if (in != INVALID_HANDLE_VALUE && GetConsoleMode(in, &mode)) {
        conin = in;
    } else if (in != INVALID_HANDLE_VALUE && GetFileType(in) == FILE_TYPE_PIPE) {
        stdin_pipe = in;
        HANDLE h = CreateFileA("CONIN$", GENERIC_READ | GENERIC_WRITE, 0, NULL,
                               OPEN_EXISTING, 0, NULL);
        if (h != INVALID_HANDLE_VALUE && GetConsoleMode(h, &mode))
            conin = h;
        else if (h != INVALID_HANDLE_VALUE)
            CloseHandle(h);
    } else {
        stdin_is_file = 1;
    }

    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out != INVALID_HANDLE_VALUE && GetConsoleMode(out, &mode)) {
        conout = out;
    } else if (out != INVALID_HANDLE_VALUE && GetFileType(out) == FILE_TYPE_PIPE) {
        HANDLE h = CreateFileA("CONOUT$", GENERIC_READ | GENERIC_WRITE, 0, NULL,
                               OPEN_EXISTING, 0, NULL);
        if (h != INVALID_HANDLE_VALUE)
            conout = h;
    }
}

static int is_tty_input(void)
{
    win_resolve_streams();
    return conin != INVALID_HANDLE_VALUE;
}
#else
static struct termios saved_termios;
static int raw_mode_saved = 0;

static int is_tty_input(void)
{
    return isatty(STDIN_FILENO);
}
#endif

#ifdef _WIN32
/* terminal-tty-p needs both streams to be terminals. */
static int is_tty_output(void)
{
    win_resolve_streams();
    return conout != INVALID_HANDLE_VALUE;
}
#else
static int is_tty_output(void)
{
    return isatty(STDOUT_FILENO);
}
#endif

/* ========================================================================== */
/* Console event plumbing                                                     */
/* ========================================================================== */

#ifdef _WIN32
/* UTF-8 byte queue fed from console key records.
 *
 * ReadConsoleInputW reports UTF-16 code units in UnicodeChar, independent of
 * the console input code page. The queue holds their UTF-8 encoding, so
 * read-byte is byte-exact for any character, and terminal-input-available-p
 * and terminal-wait agree with what read-byte will return. These are plain C
 * statics holding no Lisp objects, so the GC never needs to scan them. */
#define WIN_INPUT_QUEUE_CAP 256

static unsigned char win_input_queue[WIN_INPUT_QUEUE_CAP];
static size_t win_input_head = 0;
static size_t win_input_tail = 0;
static uint16_t win_pending_high = 0;

/* Sentinel results for win_next_byte (bytes are 0..255). */
#define WIN_NEXT_TIMEOUT (-1)
#define WIN_NEXT_EOF     (-2)

static size_t win_queue_count(void)
{
    return win_input_tail - win_input_head;
}

static int win_queue_push(const char *bytes, int count)
{
    if (count <= 0)
        return 1;
    if ((size_t)count > WIN_INPUT_QUEUE_CAP - win_queue_count())
        return 0;

    if (win_input_tail + (size_t)count > WIN_INPUT_QUEUE_CAP) {
        memmove(win_input_queue, win_input_queue + win_input_head, win_queue_count());
        win_input_tail -= win_input_head;
        win_input_head = 0;
    }
    memcpy(win_input_queue + win_input_tail, bytes, (size_t)count);
    win_input_tail += (size_t)count;
    return 1;
}

static int win_queue_pop(unsigned char *out)
{
    if (win_input_head == win_input_tail)
        return 0;
    *out = win_input_queue[win_input_head++];
    if (win_input_head == win_input_tail)
        win_input_head = win_input_tail = 0;
    return 1;
}

/* Read every console input record that is available now, queueing the UTF-8
 * bytes of each character key-down record and setting winch_flag on a
 * WINDOW_BUFFER_SIZE_EVENT. Stops as soon as the queue holds a byte, so a
 * burst larger than the queue is picked up on the next call. */
static void win_console_pump(void)
{
    if (conin == INVALID_HANDLE_VALUE)
        return;

    for (;;) {
        if (win_queue_count() > 0)
            return;

        DWORD available = 0;
        if (!GetNumberOfConsoleInputEvents(conin, &available) || available == 0)
            return;

        INPUT_RECORD record;
        DWORD consumed = 0;
        if (!ReadConsoleInputW(conin, &record, 1, &consumed) || consumed == 0)
            return;

        if (record.EventType == WINDOW_BUFFER_SIZE_EVENT) {
            winch_flag = 1;
            continue;
        }
        if (record.EventType != KEY_EVENT || !record.Event.KeyEvent.bKeyDown)
            continue;

        uint16_t unit = record.Event.KeyEvent.uChar.UnicodeChar;
        if (unit == 0)
            continue;

        DWORD repeat = record.Event.KeyEvent.wRepeatCount;
        if (repeat == 0)
            repeat = 1;
        for (DWORD i = 0; i < repeat; i++) {
            char bytes[8];
            int n = utf8_encode_utf16_unit(unit, &win_pending_high, bytes);
            if (n == 0)
                continue; /* a high surrogate, held for the next record */
            if (!win_queue_push(bytes, n))
                break; /* repeat overflow: clamp to the queue capacity */
        }
    }
}

/* Queue what the stdin pipe holds, at most what fits. A broken pipe or a
 * read of zero bytes is EOF (sticky): Unix semantics for a closed stdin. */
static void win_pipe_feed(void)
{
    if (stdin_pipe == INVALID_HANDLE_VALUE || stdin_eof)
        return;

    DWORD available = 0;
    if (!PeekNamedPipe(stdin_pipe, NULL, 0, NULL, &available, NULL)) {
        stdin_eof = 1;
        return;
    }
    if (available == 0)
        return;

    size_t space = WIN_INPUT_QUEUE_CAP - win_queue_count();
    if (space == 0)
        return;

    char bytes[WIN_INPUT_QUEUE_CAP];
    DWORD want = available > space ? (DWORD)space : available;
    DWORD got = 0;
    if (!ReadFile(stdin_pipe, bytes, want, &got, NULL) || got == 0)
        stdin_eof = 1;
    else
        win_queue_push(bytes, (int)got);
}

/* Pump every source once: bytes sit in the queue, and a source at EOF still
 * counts as readable so the caller can observe the EOF with a read. */
static int win_input_pending(void)
{
    win_resolve_streams();
    if (stdin_is_file)
        return 0;
    win_console_pump();
    win_pipe_feed();
    return win_queue_count() > 0 || stdin_eof;
}

/* Wait for any input source to be ready, up to TIMEOUT_MS (-1 = forever).
 * Returns 1 when a source woke, 0 on timeout, -1 on failure. */
static int win_wait_sources(long long timeout_ms)
{
    HANDLE sources[2];
    DWORD n = 0;
    if (conin != INVALID_HANDLE_VALUE)
        sources[n++] = conin;
    if (stdin_pipe != INVALID_HANDLE_VALUE)
        sources[n++] = stdin_pipe;
    if (n == 0)
        return -1;

    DWORD wait_ms = INFINITE;
    if (timeout_ms >= 0)
        wait_ms = timeout_ms > 0xFFFFFFFFULL ? 0xFFFFFFFF : (DWORD)timeout_ms;

    DWORD waited = WaitForMultipleObjects(n, sources, FALSE, wait_ms);
    if (waited == WAIT_TIMEOUT)
        return 0;
    if (waited == WAIT_FAILED)
        return -1;
    return 1;
}

/* Return the next byte, WIN_NEXT_TIMEOUT, or WIN_NEXT_EOF. A timeout below 0
 * waits forever. A redirected stdin (file, character device, no handle at
 * all) is read directly and blocking: those handles never stall, and the
 * console must not steal typed keys from a deliberate redirect. */
static int win_next_byte(long long timeout_ms)
{
    unsigned char byte;
    win_resolve_streams();

    if (stdin_is_file) {
        HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
        DWORD read = 0;
        if (in == INVALID_HANDLE_VALUE || stdin_eof ||
            !ReadFile(in, &byte, 1, &read, NULL) || read == 0) {
            stdin_eof = 1;
            return WIN_NEXT_EOF;
        }
        return (int)byte;
    }

    ULONGLONG start = GetTickCount64();
    for (;;) {
        win_console_pump();
        win_pipe_feed();
        if (win_queue_pop(&byte))
            return (int)byte;
        if (stdin_eof)
            return WIN_NEXT_EOF;

        DWORD wait_ms = INFINITE;
        if (timeout_ms >= 0) {
            ULONGLONG elapsed = GetTickCount64() - start;
            if (elapsed >= (ULONGLONG)timeout_ms)
                return WIN_NEXT_TIMEOUT;
            wait_ms = (DWORD)((ULONGLONG)timeout_ms - elapsed);
        }

        if (win_wait_sources((long long)wait_ms) <= 0)
            return WIN_NEXT_TIMEOUT;
    }
}
#else
static int winch_pipe[2] = { -1, -1 };

static void sigwinch_handler(int sig)
{
    (void)sig;
    winch_flag = 1;
    if (winch_pipe[1] >= 0) {
        unsigned char byte = 1;
        ssize_t written = write(winch_pipe[1], &byte, 1);
        (void)written; /* EAGAIN just means a byte is already pending */
    }
}

/* Install the SIGWINCH handler (and its self-pipe) exactly once. */
static void ensure_winch_handler(void)
{
    static int installed = 0;
    if (installed)
        return;

    if (winch_pipe[0] < 0 && winch_pipe[1] < 0) {
        if (pipe(winch_pipe) == 0) {
            for (int i = 0; i < 2; i++) {
                int flags = fcntl(winch_pipe[i], F_GETFL, 0);
                if (flags >= 0)
                    fcntl(winch_pipe[i], F_SETFL, flags | O_NONBLOCK);
                fcntl(winch_pipe[i], F_SETFD, FD_CLOEXEC);
            }
        } else {
            winch_pipe[0] = -1;
            winch_pipe[1] = -1;
        }
    }

    struct sigaction action;
    memset(&action, 0, sizeof(action));
    action.sa_handler = sigwinch_handler;
    sigemptyset(&action.sa_mask);
    action.sa_flags = 0; /* no SA_RESTART: select() must see EINTR */
    sigaction(SIGWINCH, &action, NULL);

    installed = 1;
}

/* Drop any pending self-pipe bytes. */
static void drain_winch_pipe(void)
{
    if (winch_pipe[0] < 0)
        return;
    unsigned char buffer[64];
    while (read(winch_pipe[0], buffer, sizeof(buffer)) > 0) {
    }
}
#endif

#ifdef _WIN32
/* Resize watchdog: WINDOW_BUFFER_SIZE_EVENT covers conhost and ConPTY, but
 * some hosts do not deliver it, so the wait slices re-check the console
 * size. The first poll only records the baseline. */
static int size_rows = 0;
static int size_cols = 0;

#define WIN_POLL_SLICE_MS 250

static void win_poll_size(void)
{
    if (conout == INVALID_HANDLE_VALUE)
        return;
    CONSOLE_SCREEN_BUFFER_INFO csbi;
    if (!GetConsoleScreenBufferInfo(conout, &csbi))
        return;
    int rows = csbi.srWindow.Bottom - csbi.srWindow.Top + 1;
    int cols = csbi.srWindow.Right - csbi.srWindow.Left + 1;
    if (size_rows != 0 && (rows != size_rows || cols != size_cols))
        winch_flag = 1;
    size_rows = rows;
    size_cols = cols;
}

/* Console ctrl handling for raw sessions.
 *
 * Clearing ENABLE_PROCESSED_INPUT makes Ctrl+C arrive as byte 0x03 (key
 * "C-c") instead of a console event, like ISIG being off under Unix raw
 * mode; the handler still swallows C/BREAK defensively while a raw session
 * is active. Close, logoff and shutdown restore the console before the
 * default termination, because the Lisp unwind never runs for them. */
static BOOL WINAPI win_ctrl_handler(DWORD type)
{
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT)
        return raw_mode_saved ? TRUE : FALSE;

    if (raw_mode_saved) {
        if (conin != INVALID_HANDLE_VALUE)
            SetConsoleMode(conin, saved_in_mode);
        if (conout != INVALID_HANDLE_VALUE)
            SetConsoleMode(conout, saved_out_mode);
        if (saved_in_cp) {
            SetConsoleCP(saved_in_cp);
            SetConsoleOutputCP(saved_out_cp);
        }
    }
    return FALSE;
}

static void win_install_ctrl_handler(void)
{
    static int installed = 0;
    if (!installed) {
        SetConsoleCtrlHandler(win_ctrl_handler, TRUE);
        installed = 1;
    }
}
#endif

/* set-terminal-raw: disable line buffering and local echo on stdin. */
static LispObject *builtin_set_terminal_raw(Lisp *L, LispObject *args, Environment *env)
{
    (void)args;
    (void)env;

    if (!is_tty_input())
        return LISP_TRUE;

    if (raw_mode_saved)
        return LISP_TRUE;

#ifdef _WIN32
    win_resolve_streams();
    if (GetConsoleMode(conin, &saved_in_mode)) {
        DWORD new_in = saved_in_mode;
        new_in &= ~(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT |
                    ENABLE_QUICK_EDIT_MODE);
        new_in |= ENABLE_VIRTUAL_TERMINAL_INPUT | ENABLE_EXTENDED_FLAGS;
        if (SetConsoleMode(conin, new_in))
            raw_mode_saved = 1;
    }
    if (conout != INVALID_HANDLE_VALUE && GetConsoleMode(conout, &saved_out_mode)) {
        DWORD new_out = saved_out_mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING;
        SetConsoleMode(conout, new_out);
    }
    if (raw_mode_saved) {
        /* Console hosts decode terminal output with the console code page;
         * UTF-8 frames need 65001 whatever the user's locale is. */
        saved_in_cp = GetConsoleCP();
        saved_out_cp = GetConsoleOutputCP();
        SetConsoleCP(65001);
        SetConsoleOutputCP(65001);
        win_install_ctrl_handler();
        size_rows = size_cols = 0; /* re-arm the resize baseline */
    }
#else
    if (tcgetattr(STDIN_FILENO, &saved_termios) != 0)
        return LISP_TRUE;

    struct termios raw = saved_termios;
    raw.c_iflag &= ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL | IXON);
    raw.c_oflag &= ~(OPOST);
    raw.c_lflag &= ~(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
    raw.c_cflag &= ~(CSIZE | PARENB);
    raw.c_cflag |= CS8;
    raw.c_cc[VMIN] = 0;
    raw.c_cc[VTIME] = 0;

    if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) == 0)
        raw_mode_saved = 1;
#endif

    return LISP_TRUE;
}

/* restore-terminal: restore the terminal state saved by set-terminal-raw. */
static LispObject *builtin_restore_terminal(Lisp *L, LispObject *args, Environment *env)
{
    (void)args;
    (void)env;

    if (!raw_mode_saved)
        return LISP_TRUE;

#ifdef _WIN32
    if (conin != INVALID_HANDLE_VALUE)
        SetConsoleMode(conin, saved_in_mode);
    if (conout != INVALID_HANDLE_VALUE)
        SetConsoleMode(conout, saved_out_mode);
    if (saved_in_cp) {
        SetConsoleCP(saved_in_cp);
        SetConsoleOutputCP(saved_out_cp);
        saved_in_cp = saved_out_cp = 0;
    }
#else
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &saved_termios);
#endif

    raw_mode_saved = 0;
    return LISP_TRUE;
}

/* terminal-size: return the current terminal size as (rows . cols). */
static LispObject *builtin_terminal_size(Lisp *L, LispObject *args, Environment *env)
{
    (void)args;
    (void)env;

    int rows = 0;
    int cols = 0;

#ifdef _WIN32
    win_resolve_streams();
    CONSOLE_SCREEN_BUFFER_INFO csbi;
    if (conout != INVALID_HANDLE_VALUE && GetConsoleScreenBufferInfo(conout, &csbi)) {
        rows = csbi.srWindow.Bottom - csbi.srWindow.Top + 1;
        cols = csbi.srWindow.Right - csbi.srWindow.Left + 1;
    }
#else
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 ||
        ioctl(STDIN_FILENO, TIOCGWINSZ, &ws) == 0) {
        rows = ws.ws_row;
        cols = ws.ws_col;
    }
#endif

    if (rows > 0 && cols > 0)
        return lisp_make_cons(lisp_make_integer(rows), lisp_make_integer(cols));
    return NIL;
}

/* terminal-pixel-size: return the text area size in pixels as (width . height). */
static LispObject *builtin_terminal_pixel_size(Lisp *L, LispObject *args, Environment *env)
{
    (void)args;
    (void)env;

#ifdef _WIN32
    /* Windows consoles expose no portable pixel dimensions */
    return NIL;
#else
    struct winsize ws;
    int ok = ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0;
    if (!ok)
        ok = ioctl(STDIN_FILENO, TIOCGWINSZ, &ws) == 0;

    if (ok && ws.ws_xpixel > 0 && ws.ws_ypixel > 0)
        return lisp_make_cons(lisp_make_integer(ws.ws_xpixel), lisp_make_integer(ws.ws_ypixel));
    return NIL;
#endif
}

/* terminal-input-available-p: return #t if stdin has data ready to read. */
static LispObject *builtin_terminal_input_available_p(Lisp *L, LispObject *args, Environment *env)
{
    (void)args;
    (void)env;

    int available = 0;

#ifdef _WIN32
    available = win_input_pending();
#else
    fd_set fds;
    struct timeval tv;
    FD_ZERO(&fds);
    FD_SET(STDIN_FILENO, &fds);
    tv.tv_sec = 0;
    tv.tv_usec = 0;
    if (select(STDIN_FILENO + 1, &fds, NULL, NULL, &tv) > 0)
        available = 1;
#endif

    return lisp_make_boolean(available);
}

/* terminal-tty-p: return #t if stdin and stdout are both terminals. */
static LispObject *builtin_terminal_tty_p(Lisp *L, LispObject *args, Environment *env)
{
    (void)args;
    (void)env;

    return lisp_make_boolean(is_tty_input() && is_tty_output());
}

/* terminal-resized-p: return #t once after each terminal resize. */
static LispObject *builtin_terminal_resized_p(Lisp *L, LispObject *args, Environment *env)
{
    (void)args;
    (void)env;

#ifdef _WIN32
    /* Pick up WINDOW_BUFFER_SIZE_EVENT records and poll the size before
     * looking at the flag. */
    win_input_pending();
    win_poll_size();
#else
    ensure_winch_handler();
#endif

    if (winch_flag) {
        winch_flag = 0;
#ifndef _WIN32
        drain_winch_pipe();
#endif
        return LISP_TRUE;
    }
    return NIL;
}

/* terminal-wait with handles: wait on stdin, resize, the timeout and every
 * pollable handle together. Returns resize/input/timeout, or the list of
 * ready handles. */
#ifdef _WIN32
#define WIN_HANDLE_WAIT_SLICE_MS 25

static LispObject *terminal_wait_handles(Lisp *L, long long timeout,
                                         LispObject *handles)
{
    LispWaitHandle *ws = NULL;
    (void)lisp_wait_prepare(L, handles, "terminal-wait", &ws);
    if (!L->wait_handles)
        return lisp_raise_typed(L, sym_type_error,
                                "terminal-wait: no waitable handles are registered");
    win_resolve_streams();
    double deadline = 0.0;
    if (timeout >= 0)
        deadline = ditty_monotonic_seconds() + (double)timeout / 1000.0;
    int waited = 0;
    for (;;) {
        if (L->interrupted) {
            L->interrupted = 0;
            return lisp_raise_error(L, "Interrupted");
        }
        if (stdin_is_file ||
            (conin == INVALID_HANDLE_VALUE && stdin_pipe == INVALID_HANDLE_VALUE))
            return lisp_intern(L, "input");
        if (win_input_pending())
            return lisp_intern(L, "input");
        win_poll_size();
        if (winch_flag) {
            winch_flag = 0;
            return lisp_intern(L, "resize");
        }
        int slice = WIN_HANDLE_WAIT_SLICE_MS;
        if (timeout >= 0) {
            int left = ditty_until_ms(deadline);
            if (left <= 0 && waited)
                return lisp_intern(L, "timeout");
            if (left < 0)
                left = 0;
            if (left < slice)
                slice = left;
        }
        LispObject *ready =
            L->wait_handles(L, handles, slice, "terminal-wait");
        waited = 1;
        if (ready != NIL)
            return ready;
    }
}
#else
static LispObject *terminal_wait_handles(Lisp *L, long long timeout,
                                         LispObject *handles)
{
    LispWaitHandle *ws = NULL;
    int n = lisp_wait_prepare(L, handles, "terminal-wait", &ws);
    int *ready = GC_malloc_atomic(sizeof(int) * (size_t)(n > 0 ? n : 1));
    struct pollfd *fds =
        GC_malloc_atomic(sizeof(struct pollfd) * (size_t)(n + 2));
    double deadline = 0.0;
    if (timeout >= 0)
        deadline = ditty_monotonic_seconds() + (double)timeout / 1000.0;
    int waited = 0;
    for (;;) {
        if (L->interrupted) {
            L->interrupted = 0;
            return lisp_raise_error(L, "Interrupted");
        }
        ensure_winch_handler();
        if (winch_flag) {
            winch_flag = 0;
            drain_winch_pipe();
            return lisp_intern(L, "resize");
        }
        int any = 0;
        int bound_ms = -1;
        for (int i = 0; i < n; i++) {
            ready[i] = 0;
            if (lisp_wait_handle_ready(&ws[i])) {
                ready[i] = 1;
                any = 1;
                continue;
            }
            if (ws[i].poll->wait_ms) {
                int d = ws[i].poll->wait_ms(ws[i].ptr);
                if (d > 0 && (bound_ms < 0 || d < bound_ms))
                    bound_ms = d;
            }
        }
        int ms;
        if (any) {
            /* A handle is already ready: still check stdin and resize with a
             * zero timeout, so input keeps its usual priority over handles. */
            ms = 0;
        } else {
            ms = -1;
            if (timeout >= 0) {
                ms = ditty_until_ms(deadline);
                if (ms <= 0 && waited)
                    return lisp_intern(L, "timeout");
                if (ms < 0)
                    ms = 0;
            }
            if (bound_ms >= 0 && (ms < 0 || bound_ms < ms))
                ms = bound_ms;
            /* Short slices keep interrupt checks responsive. */
            if (ms < 0 || ms > 100)
                ms = 100;
        }
        int nf = 0;
        fds[nf].fd = STDIN_FILENO;
        fds[nf].events = POLLIN;
        fds[nf].revents = 0;
        nf++;
        int winch_idx = -1;
        if (winch_pipe[0] >= 0) {
            winch_idx = nf;
            fds[nf].fd = winch_pipe[0];
            fds[nf].events = POLLIN;
            fds[nf].revents = 0;
            nf++;
        }
        int hbase = nf;
        for (int i = 0; i < n; i++) {
            fds[hbase + i].fd = -1;
            fds[hbase + i].events = 0;
            fds[hbase + i].revents = 0;
            if (!ws[i].poll->source)
                continue;
            unsigned interest = 0;
            intptr_t sock = ws[i].poll->source(ws[i].ptr, &interest);
            if (sock < 0 || !interest)
                continue;
            fds[hbase + i].fd = (int)sock;
            if (interest & DITTY_IO_READ)
                fds[hbase + i].events |= POLLIN;
            if (interest & DITTY_IO_WRITE)
                fds[hbase + i].events |= POLLOUT;
        }
        int rc = poll(fds, (nfds_t)(hbase + n), ms);
        waited = 1;
        if (rc < 0) {
            if (errno == EINTR)
                continue;
            return lisp_raise_error(L, "terminal-wait: poll failed");
        }
        if (rc == 0) {
            if (any)
                return lisp_wait_ready_list(ws, ready, n);
            continue;
        }
        if (winch_idx >= 0 && fds[winch_idx].revents != 0) {
            winch_flag = 0;
            drain_winch_pipe();
            return lisp_intern(L, "resize");
        }
        if (fds[0].revents != 0)
            return lisp_intern(L, "input");
        for (int i = 0; i < n; i++) {
            if (fds[hbase + i].fd >= 0 && fds[hbase + i].revents != 0)
                ready[i] = 1;
        }
        for (int i = 0; i < n; i++) {
            if (ready[i]) {
                any = 1;
                break;
            }
        }
        if (any)
            return lisp_wait_ready_list(ws, ready, n);
    }
}
#endif

/* terminal-wait: block until input, a resize, a waitable handle, or the
 * timeout (ms). Without handles returns resize, input or timeout; with a
 * handle list returns those symbols or the list of ready handles. */
static LispObject *builtin_terminal_wait(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;

    /* -1 means "no timeout". */
    long long timeout = -1;
    LispObject *handles = NIL;

    LispObject *rest = args;
    if (rest != NIL && LISP_TYPE(rest) == LISP_CONS) {
        LispObject *arg = LISP_CAR(rest);
        if (arg != NIL) {
            if (LISP_TYPE(arg) != LISP_INTEGER)
                return lisp_raise_typed(L, sym_type_error, "terminal-wait: timeout must be a non-negative integer, or nil");
            timeout = LISP_INT_VAL(arg);
            if (timeout < 0)
                return lisp_raise_typed(L, sym_type_error, "terminal-wait: timeout cannot be negative");
        }
        rest = LISP_CDR(rest);
    }
    if (rest != NIL && LISP_TYPE(rest) == LISP_CONS) {
        handles = LISP_CAR(rest);
        rest = LISP_CDR(rest);
    }
    if (rest != NIL)
        return lisp_raise_typed(L, sym_program_error, "terminal-wait takes at most 2 arguments");

    if (handles != NIL)
        return terminal_wait_handles(L, timeout, handles);

#ifdef _WIN32
    win_resolve_streams();

    if (stdin_is_file ||
        (conin == INVALID_HANDLE_VALUE && stdin_pipe == INVALID_HANDLE_VALUE)) {
        /* Redirected stdin: the caller's read-byte observes data or EOF. */
        return lisp_intern(L, "input");
    }

    ULONGLONG start = GetTickCount64();
    for (;;) {
        if (L->interrupted) {
            L->interrupted = 0;
            return lisp_raise_error(L, "Interrupted");
        }
        if (win_input_pending())
            return lisp_intern(L, "input");
        win_poll_size();
        if (winch_flag) {
            winch_flag = 0;
            return lisp_intern(L, "resize");
        }

        DWORD wait_ms = INFINITE;
        if (timeout >= 0) {
            ULONGLONG elapsed = GetTickCount64() - start;
            if (elapsed >= (ULONGLONG)timeout)
                return lisp_intern(L, "timeout");
            wait_ms = (DWORD)((ULONGLONG)timeout - elapsed);
        }
        /* The size poll needs periodic wake-ups even without a timeout. */
        if (conout != INVALID_HANDLE_VALUE &&
            (wait_ms == INFINITE || wait_ms > WIN_POLL_SLICE_MS))
            wait_ms = WIN_POLL_SLICE_MS;

        /* A wake-up may carry only a discarded record: re-check. */
        if (win_wait_sources((long long)wait_ms) <= 0 &&
            timeout >= 0 && wait_ms < WIN_POLL_SLICE_MS)
            return lisp_intern(L, "timeout");
    }
#else
    ensure_winch_handler();

    for (;;) {
        if (L->interrupted) {
            L->interrupted = 0;
            return lisp_raise_error(L, "Interrupted");
        }
        if (winch_flag) {
            winch_flag = 0;
            drain_winch_pipe();
            return lisp_intern(L, "resize");
        }

        struct timespec start;
        clock_gettime(CLOCK_MONOTONIC, &start);

        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(STDIN_FILENO, &fds);
        int maxfd = STDIN_FILENO;
        if (winch_pipe[0] >= 0) {
            FD_SET(winch_pipe[0], &fds);
            if (winch_pipe[0] > maxfd)
                maxfd = winch_pipe[0];
        }

        struct timeval tv;
        struct timeval *tvp = NULL;
        if (timeout >= 0) {
            tv.tv_sec = timeout / 1000;
            tv.tv_usec = (timeout % 1000) * 1000;
            tvp = &tv;
        }

        int ready = select(maxfd + 1, &fds, NULL, NULL, tvp);
        if (ready == 0)
            return lisp_intern(L, "timeout");
        if (ready < 0) {
            if (errno != EINTR)
                return lisp_raise_error(L, "terminal-wait: select failed");
            /* Recompute what is left of the timeout. */
            if (timeout >= 0) {
                struct timespec now;
                clock_gettime(CLOCK_MONOTONIC, &now);
                long long elapsed = (long long)(now.tv_sec - start.tv_sec) * 1000 +
                                    (now.tv_nsec - start.tv_nsec) / 1000000;
                if (elapsed < 0)
                    elapsed = 0;
                timeout -= elapsed;
                if (timeout <= 0)
                    return lisp_intern(L, "timeout");
            }
            continue;
        }

        if (winch_pipe[0] >= 0 && FD_ISSET(winch_pipe[0], &fds)) {
            winch_flag = 0;
            drain_winch_pipe();
            return lisp_intern(L, "resize");
        }
        if (FD_ISSET(STDIN_FILENO, &fds))
            return lisp_intern(L, "input");
    }
#endif
}

/* ========================================================================== */
/* Raw input                                                                  */
/* ========================================================================== */

/* read-byte: read a single byte from stdin. Returns nil on EOF. */
static LispObject *builtin_read_byte(Lisp *L, LispObject *args, Environment *env)
{
    (void)args;
    (void)env;

#ifdef _WIN32
    int ch = win_next_byte(-1);
    if (ch < 0)
        return NIL;
    return lisp_make_integer(ch);
#else
    unsigned char c;
    ssize_t n = read(STDIN_FILENO, &c, 1);
    if (n <= 0)
        return NIL;
    return lisp_make_integer(c);
#endif
}

/* read-byte-timeout: read a single byte from stdin with a timeout in ms.
   Returns nil if no input is available before the timeout expires. */
static LispObject *builtin_read_byte_timeout(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;

    if (args == NIL)
        return lisp_raise_typed(L, sym_program_error, "read-byte-timeout requires 1 argument");

    LispObject *arg = LISP_CAR(args);
    if (LISP_TYPE(arg) != LISP_INTEGER)
        return lisp_raise_typed(L, sym_type_error, "read-byte-timeout: argument must be an integer");

    long long ms = LISP_INT_VAL(arg);
    if (ms < 0)
        return lisp_raise_typed(L, sym_type_error, "read-byte-timeout: timeout cannot be negative");

#ifdef _WIN32
    int ch = win_next_byte(ms);
    if (ch < 0)
        return NIL;
    return lisp_make_integer(ch);
#else
    fd_set fds;
    struct timeval tv;
    FD_ZERO(&fds);
    FD_SET(STDIN_FILENO, &fds);
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;

    if (select(STDIN_FILENO + 1, &fds, NULL, NULL, &tv) <= 0)
        return NIL;

    unsigned char c;
    if (read(STDIN_FILENO, &c, 1) <= 0)
        return NIL;
    return lisp_make_integer(c);
#endif
}

/* ========================================================================== */
/* Raw output                                                                 */
/* ========================================================================== */

/* Write all LEN bytes of BUF to stdout, bypassing stdio. Returns 0 on
 * success, or -1 with errno set. Retries on EINTR and short writes, and
 * waits for the descriptor when another process left the tty non-blocking. */
static int write_all_stdout(const char *buf, size_t len)
{
    int rc = 0;

#ifdef _WIN32
    /* fd 1 is in text mode, where _write turns every "\n" into "\r\n" and so
     * makes the output one byte longer per line. Write the bytes as they are
     * and put the descriptor back the way it was found, so princ and format
     * keep their text-mode translation. */
    int prev_mode = _setmode(1, _O_BINARY);
#endif

    while (len > 0) {
#ifdef _WIN32
        unsigned int chunk = len > INT_MAX ? INT_MAX : (unsigned int)len;
        int n = _write(1, buf, chunk);
        if (n < 0) {
            rc = -1;
            break;
        }
#else
        ssize_t n = write(STDOUT_FILENO, buf, len);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                struct pollfd pfd = { STDOUT_FILENO, POLLOUT, 0 };
                (void)poll(&pfd, 1, -1);
                continue;
            }
            return -1;
        }
#endif
        if (n == 0) {
            errno = EIO;
            rc = -1;
            break;
        }
        buf += n;
        len -= (size_t)n;
    }

#ifdef _WIN32
    if (prev_mode != -1)
        (void)_setmode(1, prev_mode);
#endif

    return rc;
}

/* terminal-write: write a string to stdout without stdio's line buffering, so
 * a whole frame goes out in one write(2) however long it is or whatever
 * newlines it holds. Returns the string, like princ. */
static LispObject *builtin_terminal_write(Lisp *L, LispObject *args, Environment *env)
{
    (void)env;

    if (args == NIL || LISP_CDR(args) != NIL)
        return lisp_raise_typed(L, sym_program_error, "terminal-write requires 1 argument");

    LispObject *arg = LISP_CAR(args);
    if (LISP_TYPE(arg) != LISP_STRING)
        return lisp_raise_typed(L, sym_type_error, "terminal-write: argument must be a string");

    const char *text = LISP_STR_VAL(arg);

    /* Anything princ or format left in the stdio buffer goes out first. */
    fflush(stdout);
    if (write_all_stdout(text, strlen(text)) != 0)
        return lisp_raise_error(L, "terminal-write: write failed");

    return arg;
}

void register_terminal_builtins(Lisp *L, Environment *env)
{
    REGISTER("sleep", builtin_sleep);
    REGISTER("set-terminal-raw", builtin_set_terminal_raw);
    REGISTER("restore-terminal", builtin_restore_terminal);
    REGISTER("terminal-size", builtin_terminal_size);
    REGISTER("terminal-pixel-size", builtin_terminal_pixel_size);
    REGISTER("terminal-tty-p", builtin_terminal_tty_p);
    REGISTER("terminal-wait", builtin_terminal_wait);
    REGISTER("terminal-input-available-p", builtin_terminal_input_available_p);
    REGISTER("terminal-resized-p", builtin_terminal_resized_p);
    REGISTER("read-byte", builtin_read_byte);
    REGISTER("read-byte-timeout", builtin_read_byte_timeout);
    REGISTER("terminal-write", builtin_terminal_write);
}
