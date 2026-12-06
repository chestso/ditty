#!/bin/sh
# test_win_conpty.sh - Windows-only wrapper for the ConPTY integration test.
#
# Resolves MSYS paths into Windows paths for the native harness and runs it.
# The harness binary is built by `make check` next to this script's build
# directory; DITTY_BIN (set by the parallel test harness) names the built
# ditty, and DITTY_TOP_SRC the source tree. Skips (77) when the pieces are
# missing or cygpath is unavailable, so a non-MSYS2 Windows build can run the
# rest of the suite.

HARNESS=./test_win_conpty.exe
[ -x "$HARNESS" ] || HARNESS=./test_win_conpty
[ -x "$HARNESS" ] || { echo "test_win_conpty: harness not built" >&2; exit 77; }

case "$DITTY_BIN" in
    "") echo "test_win_conpty: DITTY_BIN not set" >&2; exit 77 ;;
    *.exe) DITTY_EXE=$DITTY_BIN ;;
    *) DITTY_EXE=$DITTY_BIN.exe ;;
esac
[ -f "$DITTY_EXE" ] || { echo "test_win_conpty: no ditty at $DITTY_EXE" >&2; exit 77; }

TOP=${DITTY_TOP_SRC:-$(cd "$(dirname "$0")" && pwd)/..}
[ -d "$TOP/lisp" ] || { echo "test_win_conpty: no lisp dir in $TOP" >&2; exit 77; }

command -v cygpath >/dev/null 2>&1 || { echo "test_win_conpty: cygpath not found" >&2; exit 77; }

exec "$HARNESS" "$(cygpath -w "$DITTY_EXE")" "$(cygpath -w "$TOP/lisp")" \
    "$(cygpath -w "$TOP/tests/fixtures/win_conpty_app.lisp")"
