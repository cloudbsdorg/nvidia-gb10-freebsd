#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libcuda_test.sh, part 11 of 14: the count of the profiles of the fake provider
# Sourced by libcuda_test.sh; not a program of its own.
#

# ---- the count of the profiles of the fake provider -----------------------
# The array of the selected profiles holds a bounded number of them, so a
# selection that names more must not write past the array.  The count of the
# selection saturates at the limit plus one, so a counter that has overflowed
# cannot name a count below the limit, and the write of a selected profile
# stops at the bound, so the count cannot make the write step past the
# array.  The address sanitizer proves both: the production sources write no
# profile past the array, and a source whose bound is moved by one is caught
# by it.
cat >"$W/asan-driver.c" <<'EOF'
/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The driver of the address sanitizer build: it initializes the library with
 * a selection of more profiles than the registry holds and reports what
 * happened.  Every outcome it does not expect has a status of its own, so
 * the shell can tell them apart.
 */
#include <stdio.h>

#include <cuda.h>

int
main(void)
{
	CUresult result;
	cudaNativeInitReason reason;

	result = cuInit(0);
	reason = cudaNativeInitFailureReason();
	printf("init %d reason %d\n", (int)result, (int)reason);
	if (result != CUDA_ERROR_INVALID_VALUE)
		return (2);
	if (reason != CUDA_NATIVE_INIT_PROVIDER_DEVICE_LIMIT)
		return (3);
	return (0);
}
EOF
# The production sources.
AS=$W/asan-production
mkdir -p "$AS"
libcuda_copy "$AS/" && cp "$L"/*.h "$AS/"
# The counter that has overflowed: the count of the selection saturates at
# the limit plus one, so the registry refuses it and no profile is written
# past the array.  The mutant is derived from the source of the fake
# provider: the helper replaces the initializer of the counter, so the test
# holds no copy of the production text.
AO=$W/asan-overflow
mkdir -p "$AO"
libcuda_copy "$AO/" && cp "$L"/*.h "$AO/"
python3 -I "$T/mutants.py" initializer "$AO/cuda_fake.c" fake_select count \
    UINT_MAX
rc=$?
expect_rc "the overflowing counter mutant changed the fake provider" "$rc" 0
grep -q '#include <limits.h>' "$AO/cuda_fake.c" ||
    python3 -I "$T/mutants.py" include "$AO/cuda_fake.c" limits.h
rc=$?
expect_rc "the overflowing counter mutant has the limits of the counter" \
    "$rc" 0
# The write without its bound: the check that stops the write of a selected
# profile at the bound of the array is removed, so the write steps past the
# array of the selected profiles.  The mutant removes the one check that
# holds the bound, so a source whose bound is gone is caught by the
# sanitizer.
AB=$W/asan-unbounded
mkdir -p "$AB"
libcuda_copy "$AB/" && cp "$L"/*.h "$AB/"
python3 -I - "$AB/cuda_fake.c" <<'PYEOF'
import re, sys
path = sys.argv[1]
text = open(path).read()
patched, changed = re.subn(
    r"\n([ \t]*)if \(selected_count < FAKE_MAX_PROFILES\)\n"
    r"[ \t]*(selected\[selected_count\+\+\] = profile;)",
    r"\n\1\2", text)
assert changed == 1, ("the bound on the write of a selected profile is not "
    "in the source", changed)
open(path, "w").write(patched)
PYEOF
rc=$?
expect_rc "the unbounded write mutant changed the fake provider" "$rc" 0
asan_build() {	# asan_build NAME TREE; the address sanitizer driver of a tree
	cc $CFLAGS -fsanitize=address -pthread -I"$W" -I"$O/lib" -I"$2" -I"$SDK" \
	    "$W/asan-driver.c" $(libcuda_sources_in "$2") -lthr -o "$W/bin/asan-driver-$1" \
	    >"$W/build-asan-$1.log" 2>&1
}
asan_run() {	# asan_run NAME TREE; the driver of the tree, with a selection
	# of more profiles than the registry of that tree holds
	_limit=$(limit_of "$1" "$2") || return 1
	_over=$(python3 -I -c 'import sys
print(",".join([sys.argv[1]] * (int(sys.argv[2]) + 1)))' \
	    "$first_profile" "$_limit")
	env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$_over" \
	    "$W/bin/asan-driver-$1" >"$W/asan-$1.out" 2>&1
}
asan_build production "$AS"
rc=$?
expect_rc "the address sanitizer build of the production sources compiles" \
    "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-asan-production.log"
if [ -x "$W/bin/asan-driver-production" ]; then
	asan_run production "$AS"
	rc=$?
	cat "$W/asan-production.out"
	if grep -q 'AddressSanitizer' "$W/asan-production.out"; then
		bad "the address sanitizer reports no write past the array of the profiles"
	else
		ok "the address sanitizer reports no write past the array of the profiles"
	fi
	expect_rc "the selection over the limit is refused over the limit" "$rc" 0
fi
asan_build overflow "$AO"
rc=$?
expect_rc "the address sanitizer build of the overflowing counter compiles" \
    "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-asan-overflow.log"
if [ -x "$W/bin/asan-driver-overflow" ]; then
	asan_run overflow "$AO"
	rc=$?
	cat "$W/asan-overflow.out"
	if grep -q 'AddressSanitizer' "$W/asan-overflow.out"; then
		bad "the address sanitizer reports no write past the array of the profiles"
	else
		ok "the address sanitizer reports no write past the array of the profiles"
	fi
	expect_rc "the overflowing counter is refused over the limit" "$rc" 0
fi
asan_build unbounded "$AB"
rc=$?
expect_rc "the address sanitizer build of the unbounded write compiles" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-asan-unbounded.log"
if [ -x "$W/bin/asan-driver-unbounded" ]; then
	asan_run unbounded "$AB"
	rc=$?
	cat "$W/asan-unbounded.out"
	if grep -q 'global-buffer-overflow' "$W/asan-unbounded.out"; then
		ok "the address sanitizer catches the write past the array of the profiles"
	else
		bad "the address sanitizer catches the write past the array of the profiles"
	fi
	if [ "$rc" -eq 0 ]; then
		bad "the unbounded write is not accepted"
	else
		ok "the unbounded write is not accepted"
	fi
fi

