#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# Build and run the user-space nvidia_console policy tests.
#
# Run: sh tests/nvidia_console_policy_test.sh

set -eu
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL
TESTSDIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$TESTSDIR/.." && pwd)
mkdir -p "${TMPDIR:-$REPO/tmp}"
T=$(mktemp -d "${TMPDIR:-$REPO/tmp}/nvidia-console-policy-test.XXXXXXXX")
trap 'rm -rf "$T"' EXIT HUP INT QUIT TERM
rc=0
ok() { echo "ok   $*"; }
bad() { echo "FAIL $*"; rc=1; }

if cc -std=c99 -pthread -Wall -Wextra -Werror -pedantic \
    -I "$REPO/src/nvidia-console" -I "$REPO/src/vt-share" \
    -o "$T/nvidia_console_policy_test" \
    -I "$REPO/tests" "$REPO"/tests/nvidia_console_policy_test*.c \
    "$REPO/tests/nvidia_console_test_util.c" \
    "$REPO/src/nvidia-console/nvidia_console_policy.c" \
    "$REPO/src/nvidia-console/nvidia_console_lost.c" \
    "$REPO"/src/vt-share/vt_share_[a-z]*.c -lsbuf \
    >"$T/cc.out" 2>&1; then
	ok "C99 build with warnings as errors"
else
	bad "C99 build"
	sed -n '1,240p' "$T/cc.out"
	exit 1
fi

if "$T/nvidia_console_policy_test"; then
	ok "policy behavior and independent head-assignment oracle"
else
	bad "policy behavior and independent head-assignment oracle"
fi

if [ "$rc" -eq 0 ]; then
	ok "nvidia_console policy test suite"
else
	echo "FAIL nvidia_console policy test suite"
fi
exit "$rc"
