#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libcuda_test.sh, part 13 of 14: a provider that cannot select
# Sourced by libcuda_test.sh; not a program of its own.
#

# ---- a provider that cannot select ----------------------------------------
# A provider of the synthetic kind that cannot apply a selection must not
# keep the capability it cannot apply: the library reports that it takes no
# profiles and refuses to initialize it.
NS=$W/no-select-mutant
mkdir -p "$NS"
libcuda_copy "$NS/" && cp "$L"/*.h "$NS/"
sed -i '' 's/\.select = fake_select,/.select = NULL,/' "$NS/cuda_fake.c"
grep -q '\.select = NULL' "$NS/cuda_fake.c"
rc=$?
expect_rc "the provider without a selection callback mutant changed the library" \
    "$rc" 0
# The mutant leaves the selection function of the provider unused: the
# warning about that is not what this case is about.
(
    cc $CFLAGS -Wno-unused-function -pthread -I"$W" -I"$O/lib" -I"$NS" \
        -I"$SDK" -I"$T" "$T"/api_test*.c "$T/t_counters.c" "$NS"/*.c -lthr -o "$NS/api_test"
) >"$NS/build.log" 2>&1
rc=$?
expect_rc "the provider without a selection callback library builds" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,40p' "$NS/build.log"
if [ "$rc" -eq 0 ]; then
    env CUDA_NATIVE_BACKEND=fake "$NS/api_test" providers \
        >"$NS/providers.out" 2>&1
    rc=$?
    expect_rc "the mutant library reports its providers" "$rc" 0
    if grep -q '^synthetic fake$' "$NS/providers.out"; then
        bad "a provider that cannot select takes no profile"
    else
        ok "a provider that cannot select takes no profile"
    fi
    env CUDA_NATIVE_BACKEND=fake "$NS/api_test" init-reason \
        >"$NS/reason.out" 2>&1
    rc=$?
    expect_rc "the reason query runs for the provider that cannot select" "$rc" 0
    grep -q '^reason provider-error$' "$NS/reason.out"
    rc=$?
    expect_rc "the library refuses a provider that cannot select" "$rc" 0
fi

MANWIDTH=80 man -l "$L/cuda-native-info/cuda-native-info.1" \
    >"$W/info-man.raw" 2>"$W/info-man.err" &&
    col -b <"$W/info-man.raw" >"$W/info-man.txt"
rc=$?
expect_rc "cuda-native-info manual renders as printable 80-column text" "$rc" 0
grep -q -F -- '-h, --help' "$W/info-man.txt"
rc=$?
expect_rc "cuda-native-info manual documents -h beside --help" "$rc" 0
grep -q 'env CUDA_NATIVE_BACKEND=fake \\$' "$W/info-man.txt" &&
    grep -q 'python3 tests/libnvrm/schema_validate.py \\$' "$W/info-man.txt"
rc=$?
expect_rc "rendered manual examples retain their shell continuations" "$rc" 0
awk 'length($0) > 80 {
	print "manual line exceeds 80 columns: " $0
	failed = 1
}
END { exit failed }' "$W/info-man.txt"
rc=$?
expect_rc "rendered cuda-native-info manual fits 80 columns" "$rc" 0
# The sentence about the count of the provider belongs to the device-limit
# reason and to no other: the manual names the reason it belongs to, and it
# does not state it as a rule of its own.
grep -q 'For that reason the count of the provider is refused' \
    "$L/man/libcuda.3"
rc=$?
expect_rc "the manual scopes the count of the provider to the device-limit reason" \
    "$rc" 0
grep -q '^The count of the provider is refused' "$L/man/libcuda.3"
rc=$?
if [ "$rc" -eq 0 ]; then
	bad "the manual states the count of the provider as a rule of its own"
else
	ok "the manual states the count of the provider as a rule of its own"
fi
for man in "$L/man/libcuda.3" "$L/cuda-native-info/cuda-native-info.1"; do
	mandoc -T lint -W warning "$man" >"$W/mandoc.log" 2>&1
	rc=$?
	if [ "$rc" -eq 0 ] && [ ! -s "$W/mandoc.log" ]; then
		ok "mandoc -T lint -W warning is silent: $(basename "$man")"
	else
		bad "mandoc is not silent: $(basename "$man")"
		cat "$W/mandoc.log"
	fi
done
# Modules and launches: the module API on the fake launch backend, the PTX
# scan, the compiler seam against helper scripts and the nvrm launch backend
# against a scripted compute interface.  The library sources are compiled
# into the program, so the tests reach the seams that are not exported.
cc $CFLAGS -DCUDA_NATIVE_TESTING -pthread -I"$W" -I"$O/lib" -I"$L" -I"$SDK" \
    -I"$T" "$T"/launch_test*.c "$T/t_counters.c" $LIBCUDA_SRCS -lthr -o "$W/bin/launch_test" \
    >"$W/build-launch.log" 2>&1
rc=$?
expect_rc "launch_test compiles with the library sources" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-launch.log"
if [ "$rc" -eq 0 ]; then
	run_case "module and launch API before cuInit" env \
	    CUDA_NATIVE_BACKEND=fake "$W/bin/launch_test" preinit
	run_case "modules, launches, scan, compiler seam and nvrm launch (positive and negative)" \
	    env CUDA_NATIVE_BACKEND=fake "$W/bin/launch_test" main
fi
# Misuse, concurrency and leaks (testing-standard rules 17 to 20): bad and
# stale handles, double frees, use after the context is destroyed, launches
# from several threads, and what is left after N and after 10N repetitions.
# The program is built plain, under the thread sanitizer (races) and under the
# address sanitizer (leaks), and two mutants that leak must be caught.
robust_build() {	# robust_build OUT [FLAG ...]
	_out=$1
	shift
	cc $CFLAGS -DCUDA_NATIVE_TESTING -pthread -I"$W" -I"$O/lib" -I"$L" \
	    -I"$SDK" -I"$T" "$@" "$T"/robust_test*.c "$T/t_counters.c" $LIBCUDA_SRCS -lthr \
	    -o "$_out" >"$_out.log" 2>&1
}
robust_build "$W/bin/robust_test"
rc=$?
expect_rc "robust_test compiles with the library sources" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/bin/robust_test.log"
if [ "$rc" -eq 0 ]; then
	run_case "bad handles, double free, use after destroy, threads and leaks (fake and nvrm launch)" \
	    env CUDA_NATIVE_BACKEND=fake "$W/bin/robust_test" all
fi
for _san in thread address; do
	robust_build "$W/bin/robust_test_$_san" -fsanitize=$_san
	rc=$?
	if [ "$rc" -ne 0 ]; then
		skip "robust_test under the $_san sanitizer: this toolchain cannot build it"
		continue
	fi
	env CUDA_NATIVE_BACKEND=fake "$W/bin/robust_test_$_san" all \
	    >"$W/robust-$_san.out" 2>&1
	rc=$?
	cat "$W/robust-$_san.out"
	expect_rc "robust_test passes under the $_san sanitizer" "$rc" 0
	if grep -qE 'WARNING: ThreadSanitizer|ERROR: (Address|Leak)Sanitizer' \
	    "$W/robust-$_san.out"; then
		bad "the $_san sanitizer reports nothing in robust_test"
		sed -n '1,40p' "$W/robust-$_san.out"
	else
		ok "the $_san sanitizer reports nothing in robust_test"
	fi
done
# The leak checks can fail: a cycle that leaves a block, and a cycle that
# never closes its context, are both reported.
for _mut in LEAK NOCLOSE; do
	robust_build "$W/bin/robust_test_$_mut" -DROBUST_MUTANT_$_mut
	rc=$?
	expect_rc "the robust_test mutant $_mut builds" "$rc" 0
	[ "$rc" -eq 0 ] || continue
	if env CUDA_NATIVE_BACKEND=fake "$W/bin/robust_test_$_mut" all \
	    >"$W/robust-$_mut.out" 2>&1; then
		bad "mutant caught: robust_test with $_mut passes"
	else
		ok "mutant caught: robust_test with $_mut fails"
	fi
done
# The image bounds check can fail: a library that reads four bytes of the
# image before it looks for the NUL reads past a one-byte image, and the test
# whose image ends at a guard page catches it.  The file that holds the check
# is found by the definition of the check, and it must be exactly one file:
# with two of them the mutation would reach neither, and with none of them
# the check has moved and the mutation is not applied.
rm -rf "$W/mut-image"
mkdir -p "$W/mut-image"
libcuda_copy "$W/mut-image/" && cp "$L"/*.h "$W/mut-image/"
_mut_image=$(grep -l '^cuda_module_image_check(' $LIBCUDA_SRCS)
_mut_count=$(printf '%s\n' "$_mut_image" | grep -c .)
rc=2
if [ "$_mut_count" -eq 1 ]; then
	sed 's/^\tconst unsigned char \*b = image;$/&\
\tvolatile unsigned char w = b[0] | b[1] | b[2] | b[3];\
\t(void)w;/' "$_mut_image" >"$W/mut-image/$(basename "$_mut_image")"
	cmp -s "$_mut_image" "$W/mut-image/$(basename "$_mut_image")"
	rc=$?
fi
# Only "the two differ" proves that the mutation was applied: "the two are
# the same" means the sed did not match and "cmp failed" means there was
# nothing to compare.
[ "$rc" -eq 1 ]
rc=$?
expect_rc "the image bounds mutant differs from the source" "$rc" 0
cc $CFLAGS -DCUDA_NATIVE_TESTING -pthread -I"$W" -I"$O/lib" -I"$W/mut-image" \
    -I"$SDK" -I"$T" "$T"/robust_test*.c "$T/t_counters.c" $(libcuda_sources_in "$W/mut-image") -lthr \
    -o "$W/bin/robust_test_imagemut" >"$W/build-imagemut.log" 2>&1
rc=$?
expect_rc "the image bounds mutant builds" "$rc" 0
if [ "$rc" -eq 0 ]; then
	if env CUDA_NATIVE_BACKEND=fake "$W/bin/robust_test_imagemut" \
	    review-image >"$W/robust-imagemut.out" 2>&1; then
		bad "mutant NOT caught: robust_test review-image passed with the read-ahead mutant"; sed -n "1,20p" "$W/robust-imagemut.out"
	else
		ok "mutant caught: the image read ahead of its NUL fails"
	fi
fi
# The cancel guard of the retain can fail: without it a retain cancelled while
# it waits for a teardown leaves the registry lock held, and the test turns
# that hang into a failure with an alarm.
rm -rf "$W/mut-retain"
mkdir -p "$W/mut-retain"
libcuda_copy "$W/mut-retain/" && cp "$L"/*.h "$W/mut-retain/"
awk '/^\t\(void\)pthread_setcancelstate\(PTHREAD_CANCEL_DISABLE, &old\);$/ { \
    getline nxt; \
    if (nxt ~ /primary_retain_body\(context, device\);/) \
        print "\told = PTHREAD_CANCEL_ENABLE;"; \
    else \
        print; \
    print nxt; next } { print }' "$L/cuda_registry_context.c" \
    >"$W/mut-retain/cuda_registry_context.c"
grep -q 'result = primary_retain_body(context, device);' \
    "$W/mut-retain/cuda_registry_context.c"
rc=$?
expect_rc "the retain guard mutant still calls the retain" "$rc" 0
cmp -s "$L/cuda_registry_context.c" "$W/mut-retain/cuda_registry_context.c"
rc=$?
[ "$rc" -ne 0 ]
rc=$?
expect_rc "the retain guard mutant differs from the source" "$rc" 0
cc $CFLAGS -DCUDA_NATIVE_TESTING -pthread -I"$W" -I"$O/lib" -I"$W/mut-retain" \
    -I"$SDK" -I"$T" "$T"/robust_test*.c "$T/t_counters.c" $(libcuda_sources_in "$W/mut-retain") -lthr \
    -o "$W/bin/robust_test_retainmut" >"$W/build-retainmut.log" 2>&1
rc=$?
expect_rc "the retain guard mutant builds" "$rc" 0
if [ "$rc" -eq 0 ]; then
	env CUDA_NATIVE_BACKEND=fake "$W/bin/robust_test_retainmut" \
	    review-retain >"$W/robust-retainmut.out" 2>&1
	rc=$?
	# 142: the alarm of the test fired, the registry lock was left held.
	# Only the retain cancel test runs, and its own name is in the output:
	# the hang of another test does not count as the catch.
	if [ "$rc" -eq 142 ] &&
	    grep -q 'fake_cancel_retain_waiting' "$W/robust-retainmut.out"; then
		ok "mutant caught: a retain cancelled in its wait strands the lock without the guard"
	else
		bad "mutant NOT caught: robust_test review-retain ended with $rc, not the alarm (142) of fake_cancel_retain_waiting, without the retain cancel guard"
		sed -n '1,20p' "$W/robust-retainmut.out"
	fi
fi
cc $CFLAGS -pthread -I"$SDK" -o "$W/bin/launch_abi" -x c - -L"$O/lib" -lcuda \
    -lthr >"$W/build-launch-abi.log" 2>&1 <<'EOC'
#include <cuda.h>
#include <stdio.h>
#include <string.h>
/* The module calls resolve through the shared library and the proc table. */
int
main(void)
{
	static const char *names[] = { "cuModuleLoadData", "cuModuleLoadDataEx",
	    "cuModuleUnload", "cuModuleGetFunction", "cuModuleGetGlobal",
	    "cuLaunchKernel" };
	void *p;
	CUdriverProcAddressQueryResult st;
	unsigned i;

	for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		p = NULL;
		if (cuGetProcAddress_v2(names[i], &p, 13000, 0, &st) != CUDA_SUCCESS ||
		    p == NULL || st != CU_GET_PROC_ADDRESS_SUCCESS) {
			printf("FAIL %s\n", names[i]);
			return (1);
		}
	}
	return (0);
}
EOC
rc=$?
expect_rc "the module-call program builds against the shared library" "$rc" 0
[ "$rc" -eq 0 ] && run_case "the module and launch calls are in the proc table" \
    env CUDA_NATIVE_BACKEND=fake "$W/bin/launch_abi"
_rc=0
for _f in $(suite_files "$SRC"); do
	sh -n "$_f" || { _rc=1; break; }
done
rc=$_rc
expect_rc "the test runner passes sh -n" "$rc" 0
python3 -I - "$L" "$T" "$SDK/cuda.h" $(suite_files "$SRC") <<'PY'
import os, sys
roots = sys.argv[1:3]
files = []
for root in roots:
    for base, dirs, names in os.walk(root):
        for name in names:
            if not name.endswith(".json"):
                files.append(os.path.join(base, name))
files.extend(sys.argv[3:])
bad = []
for path in files:
    with open(path, errors="replace") as f:
        head = "".join(f.readline() for _ in range(12))
    if "SPDX-License-Identifier: BSD-2-Clause" not in head:
        bad.append(path)
assert not bad, bad
PY
rc=$?
expect_rc "every new source, script, Makefile and man page has BSD-2-Clause provenance" "$rc" 0

