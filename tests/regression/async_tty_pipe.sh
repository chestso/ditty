#!/bin/bash
# Test: async-io:tty-read-byte over piped stdin exercises the scheduler's
# real tty:wait input path, the :input wait record branch and EOF handling end
# to end (expected bytes 65 66 nil). The deterministic poll-fn coverage lives
# in tests/basic/async_io.lisp and tests/test_async_io.c.

set -e

PROJECT_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"

DITTY_BIN="${DITTY_BIN:-}"
if [ -z "$DITTY_BIN" ]; then
    for candidate in "$PROJECT_ROOT/build/cli/ditty" "$PROJECT_ROOT/cli/ditty"; do
        if [ -x "$candidate" ]; then
            DITTY_BIN="$candidate"
            break
        fi
    done
fi
if [ ! -x "$DITTY_BIN" ]; then
    echo "FAIL: ditty not found" >&2
    exit 1
fi

export DITTY_LISP_PATH="$PROJECT_ROOT/lisp${DITTY_LISP_PATH:+:$DITTY_LISP_PATH}"

SCRIPT="$PROJECT_ROOT/tests/fixtures/async_tty.lisp"
EXPECTED="65 66 nil"

check() {
    if [ "$2" != "$EXPECTED" ]; then
        echo "FAIL: $1 - expected '$EXPECTED', got '$2'"
        exit 1
    fi
}

output=$(printf 'AB' | "$DITTY_BIN" "$SCRIPT")
check "buffered input" "$output"

# Delay the second byte so the second tty-read-byte suspends on the
# scheduler's :input wait and the default provider blocks in tty:wait.
output=$({
    printf 'A'
    sleep 0.2
    printf 'B'
} | "$DITTY_BIN" "$SCRIPT")
check "delayed input" "$output"

echo "PASS: async_tty_pipe"
