#!/bin/sh
# check-core-linkage.sh - assert that core-only binaries pulled in no network
# module or TLS implementation from libditty.a. The archive contains every
# module by design; static linking must select only the objects a host uses.

set -eu

if [ "$#" -eq 0 ]; then
	echo "usage: $0 CORE-ONLY-BINARY..." >&2
	exit 2
fi

if ! command -v nm >/dev/null 2>&1; then
	echo "check-core-linkage: nm is required" >&2
	exit 2
fi

status=0
for arg in "$@"; do
	binary=$arg
	# MSYS can stat an executable without its .exe suffix, while nm cannot
	# read that spelling. Prefer the real PE image whenever it exists.
	if [ -f "$binary.exe" ]; then
		binary=$binary.exe
	fi
	if [ ! -f "$binary" ]; then
		echo "check-core-linkage: missing binary: $arg" >&2
		status=1
		continue
	fi

	symbols=$(nm "$binary" 2>/dev/null) || {
		echo "check-core-linkage: cannot read symbols from $binary" >&2
		status=1
		continue
	}
	for pattern in \
		ditty_dns_ ditty_net_ ditty_tls_ mbedtls_ \
		http_client_ http_request_ \
		lisp_register_dns lisp_register_net lisp_register_http; do
		matches=$(printf '%s\n' "$symbols" | grep -F "$pattern" || true)
		if [ -n "$matches" ]; then
			echo "check-core-linkage: $binary contains forbidden '$pattern' symbols:" >&2
			printf '%s\n' "$matches" >&2
			status=1
		fi
	done
done

if [ "$status" -eq 0 ]; then
	echo "check-core-linkage: core-only binaries have no dns/net/http/TLS symbols"
fi
exit "$status"
