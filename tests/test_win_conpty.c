/* test_win_conpty.c - drive ditty's terminal library under a real Windows
 * console (ConPTY) and assert on the events it reports.
 *
 * The child gets the same std-handle shape a ConPTY embedder such as VS Code
 * produces: stdin and stdout are anonymous pipes that never carry terminal
 * input or output, while the pseudoconsole attaches it to a real console it
 * reaches through CONIN$/CONOUT$. Keys typed into the pty must therefore
 * arrive as events, a pty resize must arrive as a resize event with the new
 * dimensions, and Ctrl+C must arrive as the key "C-c" instead of killing the
 * process.
 *
 * The fixture writes its log to DITTY_WIN_CONPTY_LOG; the shell wrapper
 * (tests/test_win_conpty.sh) passes the Windows paths as arguments:
 *   <ditty.exe> <ditty's lisp/ dir> <fixture script>
 */
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

static int failures = 0;

static void fail(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "test_win_conpty: ");
    vfprintf(stderr, fmt, ap);
    fprintf(stderr, "\n");
    va_end(ap);
    failures++;
}

static char *read_file(const char *path)
{
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL,
                           OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return NULL;
    LARGE_INTEGER size;
    if (!GetFileSizeEx(h, &size) || size.QuadPart > (1 << 20)) {
        CloseHandle(h);
        return NULL;
    }
    char *buf = malloc((size_t)size.QuadPart + 1);
    DWORD got = 0;
    if (!ReadFile(h, buf, (DWORD)size.QuadPart, &got, NULL)) {
        CloseHandle(h);
        free(buf);
        return NULL;
    }
    CloseHandle(h);
    buf[got] = '\0';
    return buf;
}

static void expect(const char *log, const char *needle, const char *what)
{
    if (!log || !strstr(log, needle))
        fail("missing %s (looked for \"%s\")", what, needle);
}

int main(int argc, char **argv)
{
    if (argc != 4) {
        fprintf(stderr, "usage: %s <ditty.exe> <lisp-dir> <fixture.lisp>\n", argv[0]);
        return 2;
    }
    const char *ditty = argv[1];
    const char *lisp = argv[2];
    const char *fixture = argv[3];

    char log_path[MAX_PATH];
    char tmp[MAX_PATH];
    GetTempPathA(sizeof(tmp), tmp);
    snprintf(log_path, sizeof(log_path), "%sditty_win_conpty_%lu.log",
             tmp, (unsigned long)GetCurrentProcessId());
    DeleteFileA(log_path);
    SetEnvironmentVariableA("DITTY_LISP_PATH", lisp);
    SetEnvironmentVariableA("DITTY_WIN_CONPTY_LOG", log_path);

    /* The pty's own pipes: we write keyboard bytes to pty_in_w and could
     * read the rendered stream from pty_out_r (the fixture logs to a file
     * instead, so the transcript is ignored). */
    SECURITY_ATTRIBUTES inheritable = { sizeof(SECURITY_ATTRIBUTES), NULL, TRUE };
    HANDLE pty_in_r, pty_in_w, pty_out_r, pty_out_w;
    if (!CreatePipe(&pty_in_r, &pty_in_w, &inheritable, 0) ||
        !CreatePipe(&pty_out_r, &pty_out_w, &inheritable, 0)) {
        fprintf(stderr, "test_win_conpty: CreatePipe failed\n");
        return 1;
    }

    COORD size = { 80, 24 }; /* cols, rows */
    HPCON pty = NULL;
    HRESULT hr = CreatePseudoConsole(size, pty_in_r, pty_out_w, 0, &pty);
    if (FAILED(hr)) {
        fprintf(stderr, "test_win_conpty: CreatePseudoConsole failed: 0x%08lx\n",
                (unsigned long)hr);
        return 1;
    }

    /* The child's std handles: dead pipes, exactly like a ConPTY embedder.
     * stdin's write end stays open and unwritten for the whole run; the
     * console behind CONIN$ is the only input that ever arrives. */
    HANDLE child_in_r, child_in_w, child_out_r, child_out_w;
    if (!CreatePipe(&child_in_r, &child_in_w, &inheritable, 0) ||
        !CreatePipe(&child_out_r, &child_out_w, &inheritable, 0)) {
        fprintf(stderr, "test_win_conpty: child CreatePipe failed\n");
        return 1;
    }

    STARTUPINFOEXA si;
    ZeroMemory(&si, sizeof(si));
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = child_in_r;
    si.StartupInfo.hStdOutput = child_out_w;
    si.StartupInfo.hStdError = child_out_w;
    SIZE_T attr_size = 0;
    InitializeProcThreadAttributeList(NULL, 1, 0, &attr_size);
    si.lpAttributeList = (LPPROC_THREAD_ATTRIBUTE_LIST)HeapAlloc(GetProcessHeap(), 0, attr_size);
    if (!si.lpAttributeList || !InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &attr_size) ||
        !UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE,
                                   pty, sizeof(pty), NULL, NULL)) {
        fprintf(stderr, "test_win_conpty: attribute list setup failed\n");
        return 1;
    }

    char cmdline[3 * MAX_PATH];
    snprintf(cmdline, sizeof(cmdline), "\"%s\" \"%s\"", ditty, fixture);
    PROCESS_INFORMATION pi;
    ZeroMemory(&pi, sizeof(pi));
    if (!CreateProcessA(NULL, cmdline, NULL, NULL, TRUE,
                        EXTENDED_STARTUPINFO_PRESENT, NULL, NULL, &si.StartupInfo, &pi)) {
        fprintf(stderr, "test_win_conpty: CreateProcess failed: %lu\n",
                (unsigned long)GetLastError());
        return 1;
    }
    CloseHandle(child_in_r);
    CloseHandle(child_out_w);

    /* Feed the pty like a terminal frontend would. */
    DWORD written;
    Sleep(1200);                                      /* startup, raw mode, the caps event (probe deadline) */
    WriteFile(pty_in_w, "\x1b[A", 3, &written, NULL); /* arrow up */
    Sleep(400);
    WriteFile(pty_in_w, "ab", 2, &written, NULL);
    Sleep(400);
    WriteFile(pty_in_w, "\r", 1, &written, NULL);
    Sleep(400);
    COORD bigger = { 100, 30 }; /* cols, rows */
    ResizePseudoConsole(pty, bigger);
    Sleep(1500);                                    /* the resize must arrive within the wait slices */
    WriteFile(pty_in_w, "\x03", 1, &written, NULL); /* Ctrl+C, not a kill */
    Sleep(1200);
    WriteFile(pty_in_w, "q", 1, &written, NULL);

    if (WaitForSingleObject(pi.hProcess, 15000) != WAIT_OBJECT_0) {
        TerminateProcess(pi.hProcess, 99);
        fprintf(stderr, "test_win_conpty: child never exited after q\n");
        failures++;
    }
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    if (code != 0)
        fail("child exit code %lu, expected 0", (unsigned long)code);

    ClosePseudoConsole(pty);
    CloseHandle(pty_in_w);
    CloseHandle(pty_out_r);
    CloseHandle(child_in_w);
    CloseHandle(child_out_r);

    char *log = read_file(log_path);
    if (!log) {
        fprintf(stderr, "test_win_conpty: no log at %s\n", log_path);
        return 1;
    }

    expect(log, "TTYP #t", "an interactive terminal-tty-p");
    expect(log, "SIZE (24 . 80)", "the console size through CONOUT$");
    expect(log, "EVENT caps", "the capabilities event");
    expect(log, "EVENT key up", "an arrow-up key event");
    expect(log, "EVENT key a", "a typed key");
    expect(log, "EVENT key b", "a typed key");
    expect(log, "EVENT key return", "a carriage return");
    expect(log, "EVENT resize 30 100", "the resize event with new dimensions");
    expect(log, "EVENT key C-c", "Ctrl+C as a key event, not a kill");
    expect(log, "BYE", "a clean quit after q");

    if (log) {
        const char *caps = strstr(log, "EVENT caps");
        const char *up = strstr(log, "EVENT key up");
        const char *resize = strstr(log, "EVENT resize");
        const char *ctrlc = strstr(log, "EVENT key C-c");
        const char *bye = strstr(log, "BYE");
        if (caps && up && caps > up)
            fail("the caps event came after the first key");
        if (resize && ctrlc && resize > ctrlc)
            fail("the resize event came after Ctrl+C");
        if (ctrlc && bye && ctrlc > bye)
            fail("Ctrl+C is after BYE");
    }

    if (failures) {
        fprintf(stderr, "test_win_conpty: log was:\n%s\n", log);
        free(log);
        DeleteFileA(log_path);
        return 1;
    }
    printf("test_win_conpty: all markers present\n");
    free(log);
    DeleteFileA(log_path);
    return 0;
}
