#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libcuda_test.sh, part 14 of 14: guards of the nvrm provider (negative tests)
# Sourced by libcuda_test.sh; not a program of its own.
#

# ---- guards of the nvrm provider (negative tests) -------------------------
# The library sources are compiled into the program: the enumeration over the
# limit is refused and keeps no count, and a process with another's privilege
# (issetugid) never loads the library the environment names.
cc $CFLAGS -DCUDA_NATIVE_TESTING -pthread -I"$W" -I"$O/lib" -I"$L" -I"$SDK" \
    -I"$T" "$T/nvrm_guard_test.c" $LIBCUDA_SRCS \
    -lthr -o "$W/bin/nvrm_guard_test" >"$W/build-guard.log" 2>&1
rc=$?
expect_rc "nvrm_guard_test compiles with the library sources" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-guard.log"
if [ "$rc" -eq 0 ]; then
	run_case "the enumeration over the device limit is refused and keeps no count" \
	    env CUDA_NATIVE_BACKEND=nvrm "$W/bin/nvrm_guard_test" enumerate
	GM=$W/guard-marker
	mkdir -p "$GM"
	cat >"$GM/ctor.c" <<'EOF2'
#include <stdio.h>
#include <stdlib.h>
__attribute__((constructor)) static void
marked(void)
{
	const char *path = getenv("GUARD_MARKER");
	FILE *f = path != NULL ? fopen(path, "w") : NULL;

	if (f != NULL)
		fclose(f);
}
EOF2
	cc -shared -fPIC -o "$GM/libguard.so" "$GM/ctor.c" >"$GM/ctor.log" 2>&1
	rc=$?
	expect_rc "the guard test library builds" "$rc" 0
	if [ "$rc" -eq 0 ]; then
		env GUARD_MARKER="$GM/plain.marker" \
		    CUDA_NATIVE_NVRM_LIBRARY="$GM/libguard.so" \
		    "$W/bin/nvrm_guard_test" env >"$GM/plain.out" 2>&1
		[ -f "$GM/plain.marker" ]
		expect_rc "an ordinary process loads the library the environment names" $? 0
		env GUARD_MARKER="$GM/priv.marker" \
		    CUDA_NATIVE_NVRM_LIBRARY="$GM/libguard.so" \
		    "$W/bin/nvrm_guard_test" env privileged >"$GM/priv.out" 2>&1
		[ ! -f "$GM/priv.marker" ]
		expect_rc "a setuid-style process does not load the library the environment names" $? 0
	fi
fi

printf 'SUMMARY: %d checks passed, %d failed' "$PASS" "$FAIL"
if [ "$SKIP" -gt 0 ]; then
	printf ', %d skipped' "$SKIP"
fi
printf '\n'
[ "$FAIL" -eq 0 ]
