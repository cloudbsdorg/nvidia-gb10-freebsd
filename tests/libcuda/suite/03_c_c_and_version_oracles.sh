#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libcuda_test.sh, part 3 of 14: C, C++ and version oracles
# Sourced by libcuda_test.sh; not a program of its own.
#

# ---- C, C++ and version oracles ------------------------------------------
CFLAGS="-std=gnu11 -Wall -Wextra -Werror -I$NVRM_INC"
cc $CFLAGS -pthread -I"$W" -I"$SDK" -I"$T" "$T"/api_test*.c "$T/t_counters.c" -L"$O/lib" -lcuda -lthr \
    -o "$W/bin/api_test" >"$W/build-api.log" 2>&1
rc=$?
expect_rc "api_test compiles against the shared library" "$rc" 0
# The thread sanitizer of the base compiler: the stress case runs under it,
# so the publication order of the registry is checked with a race detector
# too.  The library sources are compiled into the test binary, so the
# detector sees the registry itself and not only the test.
#
# The support of the compiler for the flag is probed on its own.  A compiler
# without the flag is a skip, said with the reason; a build of the project
# sources that fails is a failure.  A compiler that takes the flag and
# cannot link the runtime has failed for a reason of its own: that is a
# failure of the toolchain and not a compiler without the feature.  The three
# are never the same answer.
tsan_build() {	# tsan_build CC LOG ARGS...
	# 0 built, 1 no flag, 2 build failed, 3 the link probe failed,
	# 4 the compile probe failed for another reason
	_cc=$1
	_log=$2
	shift 2
	printf 'int main(void) { return 0; }\n' >"$W/tsan-probe.c"
	# The probe is compiled without the flag first.  A compiler that
	# cannot compile the probe at all has failed for a reason of its
	# own, and that is never a compiler without the feature.
	if ! "$_cc" -c "$W/tsan-probe.c" -o "$W/tsan-probe.o" \
	    >"$_log.probe" 2>&1; then
		return 4
	fi
	# The flag is probed by compiling alone.  Only a compiler that says
	# it does not know the flag is a compiler without the feature: any
	# other failure is a failure of the toolchain, and it is reported
	# with the output of the compiler.
	if ! "$_cc" -fsanitize=thread -c "$W/tsan-probe.c" \
	    -o "$W/tsan-probe.o" >"$_log.flag" 2>&1; then
		cat "$_log.flag" >>"$_log.probe"
		if grep -qiE 'unrecogni[sz]ed|not recogni[sz]ed|unknown|unsupported|invalid|not supported' \
		    "$_log.flag" &&
		    grep -qiE 'fsanitize|option|argument|flag|command-line' \
		    "$_log.flag"; then
			return 1
		fi
		return 4
	fi
	# The runtime is probed by linking: a compiler that takes the flag
	# and cannot link the runtime has failed for a reason of its own.
	if ! "$_cc" -fsanitize=thread "$W/tsan-probe.c" -o "$W/tsan-probe" \
	    >>"$_log.probe" 2>&1; then
		return 3
	fi
	if "$_cc" -fsanitize=thread "$@" >"$_log" 2>&1; then
		return 0
	fi
	return 2
}
tsan_build cc "$W/build-tsan.log" -pthread -I"$W" -I"$O/lib" -I"$L" \
    -I"$SDK" -I"$T" -I"$NVRM_INC" "$T"/api_test*.c "$T/t_counters.c" $LIBCUDA_SRCS -lthr \
    -o "$W/bin/api_test_tsan"
case $? in
0)
	env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
	    "$W/bin/api_test_tsan" init-stress >"$W/tsan-stress.out" 2>&1
	rc=$?
	cat "$W/tsan-stress.out"
	expect_rc "the thread sanitizer build of the stress case is clean" "$rc" 0
	if grep -q 'WARNING: ThreadSanitizer' "$W/tsan-stress.out"; then
		bad "the thread sanitizer reports no data race in the registry"
	else
		ok "the thread sanitizer reports no data race in the registry"
	fi
	# The provider that is in use is read while the first initialization
	# runs: the getter and the selection of the provider must not race.
	# The enumeration of the fake provider waits, so the two threads are
	# in flight together.
	env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_ENUM_DELAY_MS=50 \
	    "$W/bin/api_test_tsan" provider-race >"$W/tsan-provider.out" 2>&1
	rc=$?
	cat "$W/tsan-provider.out"
	expect_rc "the thread sanitizer build of the provider race case is clean" \
	    "$rc" 0
	if grep -q 'WARNING: ThreadSanitizer' "$W/tsan-provider.out"; then
		bad "the thread sanitizer reports no data race in the provider in use"
		sed -n '1,40p' "$W/tsan-provider.out"
	else
		ok "the thread sanitizer reports no data race in the provider in use"
	fi
	;;
1)
	skip "the base compiler has no thread sanitizer: the race check is skipped"
	sed -n '1,5p' "$W/build-tsan.log.probe"
	;;
4)
	bad "the thread sanitizer probe failed: the compiler cannot compile the probe"
	sed -n '1,20p' "$W/build-tsan.log.probe"
	;;
2)
	bad "the thread sanitizer build of the project sources fails"
	sed -n '1,20p' "$W/build-tsan.log"
	;;
3)
	bad "the thread sanitizer probe failed: the toolchain cannot link the runtime"
	sed -n '1,20p' "$W/build-tsan.log.probe"
	;;
esac
# The classification of a sanitizer build is checked on its own: a compiler
# that takes the flag but fails on the project sources is a failure and not a
# skip.  The wrapper below takes the flag and compiles the probe alone.
cat >"$W/tsan-broken-cc" <<'EOF'
#!/bin/sh
# A compiler that accepts the sanitizer flag and fails on every source of
# the project: the probe compiles alone, the build of the test does not.
for arg in "$@"; do
	case $arg in
	*tsan-probe.c) ;;
	*.c) exit 1 ;;
	esac
done
exec cc "$@"
EOF
chmod +x "$W/tsan-broken-cc"
tsan_build "$W/tsan-broken-cc" "$W/build-tsan-broken.log" \
    -pthread -I"$W" "$T"/api_test*.c "$T/t_counters.c" -o "$W/bin/api_test_broken"
rc=$?
[ "$rc" -eq 2 ]
rc=$?
expect_rc "a sanitizer build that fails on the project sources is a failure, not a skip" "$rc" 0
# The probe is classified on its own: a compiler that does not take the
# flag is a skip, with the reason, and a compiler that takes the flag and
# cannot link the runtime is a failure of the toolchain, never a skip.
cat >"$W/tsan-no-flag-cc" <<'EOF'
#!/bin/sh
# A compiler that does not know the sanitizer flag.
for arg in "$@"; do
	case $arg in
	-fsanitize=*)
		echo "error: unsupported option '$arg'" >&2
		exit 1
		;;
	esac
done
exec cc "$@"
EOF
chmod +x "$W/tsan-no-flag-cc"
tsan_build "$W/tsan-no-flag-cc" "$W/build-tsan-noflag.log" \
    -pthread -I"$W" "$T"/api_test*.c "$T/t_counters.c" -o "$W/bin/api_test_noflag"
rc=$?
[ "$rc" -eq 1 ]
rc=$?
expect_rc "a compiler without the sanitizer flag is a skip" "$rc" 0
cat >"$W/tsan-no-link-cc" <<'EOF'
#!/bin/sh
# A compiler that takes the sanitizer flag and compiles, but cannot link the
# sanitizer runtime: the link of the probe fails.  The compile branch drops
# the sanitizer flag and keeps the compile-only flag, so the case does not
# depend on the host compiler supporting the sanitizer at all, and the
# compile branch compiles and does not link.
mode=link
count=$#
index=0
while [ "$index" -lt "$count" ]; do
	arg="$1"
	shift
	case $arg in
	-c) mode=compile; set -- "$@" "-c" ;;
	-fsanitize=*) ;;
	*) set -- "$@" "$arg" ;;
	esac
	index=$((index + 1))
done
if [ "$mode" = compile ]; then
	exec cc "$@"
fi
echo "ld: error: cannot find the sanitizer runtime" >&2
exit 1
EOF
chmod +x "$W/tsan-no-link-cc"
tsan_build "$W/tsan-no-link-cc" "$W/build-tsan-nolink.log" \
    -pthread -I"$W" "$T"/api_test*.c "$T/t_counters.c" -o "$W/bin/api_test_nolink"
rc=$?
[ "$rc" -eq 3 ]
rc=$?
expect_rc "a compiler that cannot link the sanitizer runtime is a failure, not a skip" "$rc" 0
# The case above has teeth: the compile branch of the fake compiler has to
# keep the compile-only flag.  A host compiler that compiles and does not
# link refuses a link, so a fake compiler that drops the flag fails the
# probe of the compile and the case reports the wrong answer.
real_cc=$(command -v cc)
mkdir -p "$W/compile-only"
cat >"$W/compile-only/cc" <<EOF
#!/bin/sh
# A host compiler that compiles and does not link: it succeeds only when
# the compile-only flag is there.
for arg in "\$@"; do
	case \$arg in
	-c) exec "$real_cc" "\$@" ;;
	esac
done
echo "cc: error: this compiler compiles and does not link" >&2
exit 1
EOF
chmod +x "$W/compile-only/cc"
PATH="$W/compile-only:$PATH" tsan_build "$W/tsan-no-link-cc" \
    "$W/build-tsan-nolink-compile.log" \
    -pthread -I"$W" "$T"/api_test*.c "$T/t_counters.c" -o "$W/bin/api_test_nolink"
rc=$?
[ "$rc" -eq 3 ]
rc=$?
expect_rc "the fake compiler keeps the compile-only flag" "$rc" 0
# A compiler that does not know the flag says it in the spelling of the
# compiler of the host: the probe has to recognize both spellings, or it
# reports a build failure where the answer is a skip.
cat >"$W/tsan-unknown-flag-cc" <<'EOF'
#!/bin/sh
# A compiler that does not know the sanitizer flag, in the spelling of the
# compiler of the host.
for arg in "$@"; do
	case $arg in
	-fsanitize=*)
		echo "cc: error: option '$arg' is not recognized" >&2
		exit 1
		;;
	esac
done
exec cc "$@"
EOF
chmod +x "$W/tsan-unknown-flag-cc"
tsan_build "$W/tsan-unknown-flag-cc" "$W/build-tsan-unknown.log" \
    -pthread -I"$W" "$T"/api_test*.c "$T/t_counters.c" -o "$W/bin/api_test_unknown"
rc=$?
[ "$rc" -eq 1 ]
rc=$?
expect_rc "a compiler that does not recognize the sanitizer flag is a skip" "$rc" 0
cat >"$W/tsan-dead-cc" <<'EOF'
#!/bin/sh
# A compiler that cannot compile anything: the probe of the sanitizer flag
# fails for a reason that has nothing to do with the flag.
echo "cc: error: the compiler cannot compile" >&2
exit 1
EOF
chmod +x "$W/tsan-dead-cc"
tsan_build "$W/tsan-dead-cc" "$W/build-tsan-dead.log" \
    -pthread -I"$W" "$T"/api_test*.c "$T/t_counters.c" -o "$W/bin/api_test_dead"
rc=$?
[ "$rc" -eq 4 ]
rc=$?
expect_rc "a compiler that cannot compile the probe is a failure, not a skip" "$rc" 0
cc $CFLAGS -I"$L" -I"$SDK" -I"$T" "$T/version_test.c" "$L/cuda_version.c" \
    -o "$W/bin/version_test" >"$W/build-version.log" 2>&1
rc=$?
expect_rc "version_test compiles against the one shared parser" "$rc" 0
c++ -std=c++11 -Wall -Wextra -Werror -I"$SDK" "$T/header_test.cpp" \
    -L"$O/lib" -lcuda -o "$W/bin/header_test" >"$W/build-header.log" 2>&1
rc=$?
expect_rc "cuda.h compiles as C++ and links with C linkage" "$rc" 0
API=$W/bin/api_test
# The provider and the profile lists come from the library, not from a
# literal of the test: the names are the library's to choose.
"$API" providers >"$W/providers.out" 2>&1
rc=$?
expect_rc "the library reports its provider and profile names" "$rc" 0
library_providers=$(awk '/^provider /{ if (n++) printf ", "; printf "%s", $2 }' \
    "$W/providers.out")
library_synthetic=$(sed -n 's/^synthetic //p' "$W/providers.out")
library_native=$(sed -n 's/^native //p' "$W/providers.out")
library_profiles=$(awk '/^profile /{ if (n++) printf ","; printf "%s", $2 }' \
    "$W/providers.out")
library_default_profile=$(sed -n 's/^default-profile //p' "$W/providers.out")
library_hint=$(sed -n 's/^hint //p' "$W/providers.out")
library_default_backend=$(sed -n 's/^default-backend //p' "$W/providers.out")
[ -n "$library_providers" ] && [ -n "$library_synthetic" ] &&
    [ -n "$library_profiles" ] && [ -n "$library_hint" ] &&
    [ -n "$library_default_backend" ]
rc=$?
expect_rc "the library names its providers, its profiles and its advice" "$rc" 0
# The number of devices the registry holds is a macro of the header of the
# library: the program below prints it, so the test names no number of its
# own and a change of the limit is followed by the test.
cat >"$W/limit.c" <<'EOF'
/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The number of devices the registry holds: the macro of the header of the
 * library, so the test names no number of its own.
 */
#include <stdio.h>

#include "cuda_internal.h"

int
main(void)
{
	printf("%d\n", CUDA_NATIVE_MAX_PHYSICAL_DEVICES);
	return (0);
}
EOF
limit_of() {	# limit_of NAME TREE; the number of devices the tree holds
	cc $CFLAGS -I"$2" -I"$SDK" "$W/limit.c" -o "$W/bin/limit-$1" \
	    >"$W/build-limit-$1.log" 2>&1 || return 1
	"$W/bin/limit-$1"
}
registry_limit=$(limit_of production "$L")
rc=$?
expect_rc "the limit of the registry comes from the header of the library" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,20p' "$W/build-limit-production.log"
# The selection that is over the limit: the limit of the registry plus one
# profile.  The profile is one the library names.
first_profile=${library_profiles%%,*}
over_limit_profiles=$(python3 -I -c 'import sys
print(",".join([sys.argv[1]] * (int(sys.argv[2]) + 1)))' \
    "$first_profile" "$registry_limit")
run_case "the version parser and formatter assertions" "$W/bin/version_test"
run_case "C++ header and pre-initialization context check" "$W/bin/header_test"
# The probe of the next test boot: it runs the memory API on every GPU the
# library enumerates.  Here it runs on the synthetic devices, so the probe
# is proved without hardware and without a driver.
cc $CFLAGS -pthread -I"$SDK" -o "$W/bin/cuda_mem_probe" \
    "$T/cuda_mem_probe.c" -L"$O/lib" -lcuda -lthr \
    >"$W/build-probe.log" 2>&1
rc=$?
expect_rc "the memory probe of the test boot builds" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-probe.log"
if [ "$rc" -eq 0 ]; then
	env CUDA_NATIVE_BACKEND=fake "$W/bin/cuda_mem_probe" \
	    >"$W/probe.out" 2>&1
	rc=$?
	cat "$W/probe.out"
	expect_rc "the memory probe of the test boot passes on the synthetic devices" \
	    "$rc" 0
	grep -q '^PASS .* mem_alloc' "$W/probe.out" &&
	    grep -q '^PASS .* memcpy_dtoh' "$W/probe.out" &&
	    grep -q '^PASS .* mem_free' "$W/probe.out"
	rc=$?
	expect_rc "the probe allocated, copied and freed on the synthetic devices" \
	    "$rc" 0
	if grep -q '^FAIL' "$W/probe.out"; then
		bad "the memory probe of the test boot reports no failed step"
	else
		ok "the memory probe of the test boot reports no failed step"
	fi
fi
# The launch probe of the next test boot (row cuda-native-launch): it compiles two PTX kernels with the PTX
# compiler, loads and launches them through libcuda and checks every element.  The libcuda fake backend runs no
# kernel, so here the probe runs with --launch-only: every step up to the launch is proved, the check of the data is
# not run and says so (NOTRUN), and the run with the check on is proved to FAIL on the fake backend, so a launch that
# wrote nothing can never pass.  The probe is built here, and the suite does not claim more than that.
LP=$T/cuda_launch_probe
cc $CFLAGS -pthread -I"$SDK" -o "$W/bin/cuda_launch_probe" \
    "$T"/cuda_launch_probe*.c -L"$O/lib" -lcuda -lthr -lm \
    >"$W/build-launch-probe.log" 2>&1
rc=$?
expect_rc "the launch probe of the test boot builds" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-launch-probe.log"
if [ "$rc" -eq 0 ]; then
	LPB="env CUDA_NATIVE_BACKEND=fake LD_LIBRARY_PATH=$O/lib $W/bin/cuda_launch_probe"
	lp_run() {	# lp_run NAME WANT_RC ARGS...: run the probe, keep its output in $W/lp-NAME.out
		_lp_name=$1; _lp_want=$2; shift 2
		$LPB "$@" >"$W/lp-$_lp_name.out" 2>&1
		_lp_rc=$?
		expect_rc "launch probe: $_lp_name exits $_lp_want" "$_lp_rc" "$_lp_want"
	}
	lp_has() {	# lp_has NAME PATTERN WHAT
		if grep -q -- "$2" "$W/lp-$1.out"; then ok "launch probe: $3"; else
			bad "launch probe: $3"; sed -n '1,12p' "$W/lp-$1.out"; fi
	}
	# a stand-in compiler: it answers NVPTXIMG 1 and nothing more (the fake backend does not run an image)
	cat >"$W/stub-compiler.sh" <<'EOF'
#!/bin/sh
cat > /dev/null
printf 'NVPTXIMG 1\nentry stub 0 0 0 0\n'
EOF
	chmod 755 "$W/stub-compiler.sh"
	lp_run stub 0 --compiler "$W/stub-compiler.sh" --launch-only
	lp_has stub '^PASS saxpy compile: ' "the compiler step passes with a compiler that answers NVPTXIMG 1"
	lp_has stub '^PASS saxpy launch: cuLaunchKernel accepted 4096 blocks of 256 threads' "saxpy launches 4096 blocks of 256 threads (1M floats)"
	lp_has stub '^PASS revblock synchronize: ' "revblock reaches cuCtxSynchronize"
	lp_has stub '^NOTRUN saxpy verify: .*(--launch-only)' "the check of the data is NOTRUN with its reason, never PASS"
	if grep -q '^PASS .* verify' "$W/lp-stub.out"; then
		bad "launch probe: a backend that runs no kernel never passes the check of the data"
	else
		ok "launch probe: a backend that runs no kernel never passes the check of the data"
	fi
	lp_has stub '^SUMMARY: 15 passed, 0 failed, 2 not run' "the summary counts the two unchecked kernels as not run"
	# the check of the data is real: without --launch-only the fake backend (it writes nothing) FAILs every element
	lp_run nocheck 1 --compiler "$W/stub-compiler.sh"
	lp_has nocheck '^FAIL saxpy verify: 1048576 of 1048576 elements wrong' "without --launch-only a launch that wrote nothing fails the check of every element"
	lp_has nocheck '^FAIL revblock verify: 1048576 of 1048576 elements wrong, the first at 0: got 0xa5a5a5a5' "the second kernel fails the same way and the output shows the pattern it started with"
	# every error path of the probe, each driven
	$LPB --launch-only >"$W/lp-nocompiler.out" 2>&1
	expect_rc "launch probe: no compiler named exits 1" "$?" 1
	lp_has nocompiler '^FAIL saxpy compile: no PTX compiler: give --compiler PATH or set CUDA_NATIVE_PTX_COMPILER' "no compiler named is a FAIL that says how to name one"
	lp_run missing 1 --compiler "$W/no-such-compiler" --launch-only
	lp_has missing '^FAIL saxpy compile: the PTX compiler .*no-such-compiler is not executable: ' "a compiler that is not there is a FAIL that names it"
	lp_has missing '^FAIL revblock compile: ' "the second kernel is reported too, not skipped"
	printf '#!/bin/sh\ncat > /dev/null\necho "7:3: the instruction fma is not supported yet" >&2\nexit 1\n' >"$W/refuse-compiler.sh"
	chmod 755 "$W/refuse-compiler.sh"
	lp_run refuse 1 --compiler "$W/refuse-compiler.sh" --launch-only
	lp_has refuse '^FAIL saxpy compile: .* refused the kernel: 7:3: the instruction fma is not supported yet' "a compiler that refuses the kernel is a FAIL with its own message"
	printf '#!/bin/sh\ncat > /dev/null\necho garbage\n' >"$W/garbage-compiler.sh"
	chmod 755 "$W/garbage-compiler.sh"
	lp_run garbage 1 --compiler "$W/garbage-compiler.sh" --launch-only
	lp_has garbage '^FAIL saxpy compile: .* answered something that is not NVPTXIMG 1' "a compiler that answers something else is a FAIL"
	printf '#!/bin/sh\nexec 0<&-\nsleep 1\nexit 3\n' >"$W/early-compiler.sh"
	chmod 755 "$W/early-compiler.sh"
	printf '#!/bin/sh\nsleep 30\n' >"$W/hang-compiler.sh"
	chmod 755 "$W/hang-compiler.sh"
	lp_run hang 1 --compiler "$W/hang-compiler.sh" --launch-only --timeout 500
	lp_has hang '^FAIL saxpy compile: .* was killed at the deadline' "a compiler that never answers is killed at the deadline and the step fails"
	lp_has hang '^FAIL revblock compile: .* was killed at the deadline' "the deadline is per compile, so the second kernel is reported too"
	printf '#!/bin/sh\nexec >&- 2>&- 0<&-\nsleep 30\n' >"$W/close-compiler.sh"
	chmod 755 "$W/close-compiler.sh"
	lp_run close 1 --compiler "$W/close-compiler.sh" --launch-only --timeout 500
	lp_has close '^FAIL saxpy compile: .* was killed at the deadline' "a compiler that closes its pipes and stays alive is killed at the deadline too"
	lp_run badtimeout 2 --timeout 0
	# --sm is the target of the PTX that is compiled: a compiler that wants sm_80 gets it only with --sm 80
	printf '#!/bin/sh\ngrep -q "[.]target sm_80" || { echo "the PTX does not say .target sm_80" >&2; exit 1; }\nprintf "NVPTXIMG 1\\n"\n' >"$W/sm80-compiler.sh"
	chmod 755 "$W/sm80-compiler.sh"
	lp_run sm80 0 --compiler "$W/sm80-compiler.sh" --sm 80 --launch-only
	lp_run sm120 1 --compiler "$W/sm80-compiler.sh" --launch-only
	lp_has sm120 'the PTX does not say .target sm_80' "without --sm 80 the same compiler is refused the sm_120 PTX: the target is not fixed in the text"
	lp_run early 1 --compiler "$W/early-compiler.sh" --launch-only
	lp_has early '^FAIL saxpy compile: .* refused the kernel' "a compiler that closes its input and exits is a FAIL (the write to it is not a signal that ends the probe)"
	lp_run device 1 --compiler "$W/stub-compiler.sh" --launch-only --device 5
	lp_has device '^FAIL driver cuDeviceGet: cuDeviceGet returned CUDA_ERROR_INVALID_DEVICE' "a device ordinal that does not exist is a FAIL naming the driver call"
	# the runtime run: libcudart is built here and the probe registers saxpy, allocates, copies, launches and synchronizes
	# through it, on the fake devices
	mkdir -p "$O/rt"
	(cd "$SRC/lib/libcudart" && MAKEOBJDIR="$O/rt" LIBCUDA_OBJ="$O/lib" make) >"$W/build-rt.log" 2>&1
	expect_rc "libcudart builds for the launch probe" "$?" 0
	if [ -f "$O/rt/libcudart-native.so.13" ]; then
		RTLIB=$O/rt/libcudart-native.so.13
		env CUDA_NATIVE_BACKEND=fake LD_LIBRARY_PATH="$O/lib:$O/rt" "$W/bin/cuda_launch_probe" --compiler "$W/stub-compiler.sh" --launch-only --cudart "$RTLIB" >"$W/lp-rt.out" 2>&1
		expect_rc "launch probe: the runtime run exits 0 on the fake devices" "$?" 0
		lp_has rt '^PASS saxpy-rt register: ' "the fat binary and the host stub of saxpy register with the runtime"
		lp_has rt '^PASS saxpy-rt launch: cudaLaunchKernel accepted 4096 blocks of 256 threads' "cudaLaunchKernel accepts the launch through the runtime"
		lp_has rt '^PASS saxpy-rt synchronize: cudaDeviceSynchronize returned' "cudaDeviceSynchronize returns"
		lp_has rt '^NOTRUN saxpy-rt verify: ' "the runtime run does not pass a check of data the fake devices never wrote"
		env CUDA_NATIVE_BACKEND=fake LD_LIBRARY_PATH="$O/lib:$O/rt" "$W/bin/cuda_launch_probe" --compiler "$W/stub-compiler.sh" --cudart "$RTLIB" >"$W/lp-rt2.out" 2>&1
		expect_rc "launch probe: the runtime run with the check on fails on the fake devices" "$?" 1
		lp_has rt2 '^FAIL saxpy-rt verify: 1048576 of 1048576 elements wrong' "the check of the runtime run sees that nothing was written"
	fi
	lp_run norunt 1 --compiler "$W/stub-compiler.sh" --launch-only --cudart "$W/no-such-libcudart.so"
	lp_has norunt '^FAIL saxpy-rt dlopen: the runtime .*no-such-libcudart.so did not load' "a runtime library that does not load is a FAIL that names it"
	lp_run bogus 2 --bogus
	lp_has bogus "bad argument '--bogus'" "an unknown option is named"
	lp_run oddcount 2 --count 100
	lp_run zerocount 2 --count 0
	lp_run badsm 2 --sm abc
	lp_run bothjson 2 --json --jsonl
	lp_has bothjson 'exclude each other' "--json and --jsonl are refused together"
	lp_run help 0 --help
	lp_has help '^usage: cuda_launch_probe ' "--help prints the usage and exits 0"
	# the JSON forms follow the schema
	lp_run json 0 --json --compiler "$W/stub-compiler.sh" --launch-only
	lp_run jsonl 0 --jsonl --compiler "$W/stub-compiler.sh" --launch-only
	for _lp_f in json jsonl; do
		python3 -I "$SRC/tests/libnvrm/schema_validate.py" "$T/schema/cuda-launch-probe-1.schema.json" "$W/lp-$_lp_f.out" >"$W/lp-$_lp_f.val" 2>&1
		expect_rc "launch probe: the --$_lp_f output follows the schema" "$?" 0
	done
	python3 -I -c 'import json,sys
last = json.loads(open(sys.argv[2]).read().splitlines()[-1])
d = json.load(open(sys.argv[1]))
assert last["version"] == d["version"] and last["tool"] == d["tool"]
v = d["version"]
ok = (d["passed"], d["failed"], d["not_run"]) == (15, 0, 2) and len(d["records"]) == 17 and v["string"] == "%d.%d.%d" % (v["major"], v["minor"], v["patch"])
sys.exit(0 if ok else 1)' "$W/lp-json.out" "$W/lp-jsonl.out"
	expect_rc "launch probe: --json counts 15 passed, 0 failed, 2 not run in 17 records; the version is a string and three integers and the --jsonl summary says the same" "$?" 0
	printf '{"schema_version":1,"kernel":"k","step":"s","status":"maybe","detail":"d"}\n' >"$W/lp-badrecord.json"
	python3 -I "$SRC/tests/libnvrm/schema_validate.py" "$T/schema/cuda-launch-probe-1.schema.json" "$W/lp-badrecord.json" >/dev/null 2>&1
	rc=$?
	if [ "$rc" -ne 0 ]; then ok "launch probe: the schema refuses a status it does not define"; else bad "launch probe: the schema refuses a status it does not define"; fi
	# with the real compiler, when the run names one: the PTX of both kernels goes through nvptx-compile itself
	if [ -n "${LIBCUDA_TEST_PTX_COMPILER:-}" ] && [ -x "$LIBCUDA_TEST_PTX_COMPILER" ]; then
		lp_run real 0 --compiler "$LIBCUDA_TEST_PTX_COMPILER" --launch-only
		lp_has real '^PASS saxpy compile: .* bytes of NVPTXIMG 1' "the real nvptx-compile compiles saxpy (mad.rn.f32 included)"
		lp_has real '^PASS revblock compile: .* bytes of NVPTXIMG 1' "the real nvptx-compile compiles revblock (bar.sync and shared memory)"
	else
		skip "launch probe with the real nvptx-compile: LIBCUDA_TEST_PTX_COMPILER is not set to an executable; the probe's compile step is proved with stand-in compilers only"
	fi
fi
# build-cuda-stage.sh: the four native CUDA files of a test-boot stage and their hashes
BCS="$T/build-cuda-stage.sh"
mkdir -p "$W/bcs/stage"
printf 'SHA256 (nvrm-info) = 0000000000000000000000000000000000000000000000000000000000000000\n' >"$W/bcs/stage/SHA256.txt"
cp /bin/sh "$W/bcs/compiler"
$BCS >"$W/bcs/usage.out" 2>&1
expect_rc "build-cuda-stage.sh with no argument is a usage error" "$?" 2
$BCS "$W/bcs/no-such-dir" "$W/bcs/compiler" >"$W/bcs/nodir.out" 2>&1
expect_rc "build-cuda-stage.sh with a stage that is not a directory is a usage error" "$?" 2
mkdir -p "$W/bcs/empty"
$BCS "$W/bcs/empty" "$W/bcs/compiler" >"$W/bcs/nolist.out" 2>&1
expect_rc "build-cuda-stage.sh refuses a stage without a hash list" "$?" 1
grep -q 'has no SHA256.txt' "$W/bcs/nolist.out" && ok "build-cuda-stage.sh: the refusal of a stage without a list says so" || bad "build-cuda-stage.sh: $(cat "$W/bcs/nolist.out")"
$BCS "$W/bcs/stage" "$W/bcs/no-such-compiler" >"$W/bcs/nocomp.out" 2>&1
expect_rc "build-cuda-stage.sh refuses a compiler that is not there" "$?" 1
grep -q 'no-such-compiler is not an executable file' "$W/bcs/nocomp.out" && ok "build-cuda-stage.sh: the refusal names the compiler" || bad "build-cuda-stage.sh: $(cat "$W/bcs/nocomp.out")"
printf '#!/bin/sh\nexit 0\n' >"$W/bcs/script-compiler"; chmod 755 "$W/bcs/script-compiler"
$BCS "$W/bcs/stage" "$W/bcs/script-compiler" >"$W/bcs/script.out" 2>&1
expect_rc "build-cuda-stage.sh refuses a compiler that is a script" "$?" 1
grep -q 'is not an ELF program' "$W/bcs/script.out" && ok "build-cuda-stage.sh: the refusal of a script says it is not an ELF program" || bad "build-cuda-stage.sh: $(cat "$W/bcs/script.out")"
# a file that has the ELF magic and nothing else passes the first check and fails the strip: the stage is not touched
printf '\177ELFnotreallyanelf' >"$W/bcs/bad-elf"; chmod 755 "$W/bcs/bad-elf"
cp "$W/bcs/stage/SHA256.txt" "$W/bcs/list.before"
$BCS "$W/bcs/stage" "$W/bcs/bad-elf" "$W/bcs/obj-bad" >"$W/bcs/badelf.out" 2>&1
expect_rc "build-cuda-stage.sh refuses a compiler that strip cannot read" "$?" 1
if cmp -s "$W/bcs/list.before" "$W/bcs/stage/SHA256.txt" && [ ! -e "$W/bcs/stage/libcuda.so.1" ] && [ ! -e "$W/bcs/stage/nvptx-compile" ]; then
	ok "build-cuda-stage.sh: a failure leaves the stage and its list as they were"
else
	bad "build-cuda-stage.sh: a failed run changed the stage"
fi
$BCS "$W/bcs/stage" "$W/bcs/compiler" "$W/bcs/obj" >"$W/bcs/ok.out" 2>&1
expect_rc "build-cuda-stage.sh builds libcuda and the probes and stages the four files" "$?" 0
for _f in libcuda.so.1 cuda_mem_probe cuda_launch_probe nvptx-compile; do
	if [ -f "$W/bcs/stage/$_f" ] && grep -q "^SHA256 ($_f) = $(sha256 -q "$W/bcs/stage/$_f")\$" "$W/bcs/stage/SHA256.txt"; then
		ok "build-cuda-stage.sh: $_f is staged and its hash is in the list"
	else
		bad "build-cuda-stage.sh: $_f is not staged with its hash"; cat "$W/bcs/ok.out"
	fi
done
[ "$(grep -c '^SHA256 (' "$W/bcs/stage/SHA256.txt")" = 5 ] && ok "build-cuda-stage.sh: the list holds the line it had and one line per CUDA file" || bad "build-cuda-stage.sh: the list holds $(grep -c '^SHA256 (' "$W/bcs/stage/SHA256.txt") lines, not 5"
[ "$(stat -f %Lp "$W/bcs/stage/nvptx-compile")" = 555 ] && [ "$(stat -f %Lp "$W/bcs/stage/cuda_launch_probe")" = 555 ] && [ "$(stat -f %Lp "$W/bcs/stage/libcuda.so.1")" = 444 ] && ok "build-cuda-stage.sh: the modes are 0555, 0555 and 0444" || bad "build-cuda-stage.sh: the modes of the staged files are wrong"
$BCS "$W/bcs/stage" "$W/bcs/compiler" "$W/bcs/obj" >"$W/bcs/again.out" 2>&1
expect_rc "build-cuda-stage.sh run again succeeds" "$?" 0
[ "$(grep -c '^SHA256 (' "$W/bcs/stage/SHA256.txt")" = 5 ] && ok "build-cuda-stage.sh: a second run leaves one line per file, not two" || bad "build-cuda-stage.sh: the second run left $(grep -c '^SHA256 (' "$W/bcs/stage/SHA256.txt") lines"
# the staged probe is the probe of the suite: it runs from the stage on the fake devices, with the staged library
(cd "$W/bcs/stage" && env CUDA_NATIVE_BACKEND=fake LD_LIBRARY_PATH="$W/bcs/stage" ./cuda_launch_probe --compiler "$W/bcs/stub-sh-compiler" --launch-only) >"$W/bcs/run.out" 2>&1
grep -q '^FAIL saxpy compile: ' "$W/bcs/run.out" && ok "build-cuda-stage.sh: the staged probe runs from the stage and reports a compiler that is not there" || bad "build-cuda-stage.sh: the staged probe run: $(head -3 "$W/bcs/run.out")"
man=$T/cuda_launch_probe.1
mandoc -T lint -W warning "$man" >"$W/mandoc.log" 2>&1
rc=$?
if [ "$rc" -eq 0 ] && [ ! -s "$W/mandoc.log" ]; then
	ok "mandoc -T lint -W warning is silent: $(basename "$man")"
else
	bad "mandoc is not silent: $(basename "$man")"
	cat "$W/mandoc.log"
fi
run_case "API core, errors and every proc export" env CUDA_NATIVE_BACKEND=fake "$API" core
run_case "the native queries do not initialize the provider" env \
    CUDA_NATIVE_BACKEND=fake "$API" native-queries
env CUDA_NATIVE_BACKEND=fake "$API" proc-from-stdin <"$W/exports.actual" >"$W/proc-abi.out" 2>&1
rc=$?
cat "$W/proc-abi.out"
expect_rc "every dynamic export resolves to its proc-table address" "$rc" 0
run_case "proc lookup works before cuInit" env CUDA_NATIVE_BACKEND=fake \
    "$API" proc-preinit
run_case "fake GB206 and GB10 profiles" env CUDA_NATIVE_BACKEND=fake \
    CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 "$API" profiles
run_case "primary and current contexts across two threads" env \
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 "$API" threads
run_case "context state follows reordered physical devices" env \
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 CUDA_VISIBLE_DEVICES=1,0 \
    "$API" threads
run_case "pthread_once concurrent cuInit" env CUDA_NATIVE_BACKEND=fake \
    CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 "$API" init-race
run_case "32 threads call cuInit and cuDeviceGetCount at once, 200 rounds" env \
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 "$API" init-stress
run_case "the proc-address version boundary returns the two forms" env \
    CUDA_NATIVE_BACKEND=fake "$API" proc-version
run_case "a concurrent observer never sees partial initialization" env \
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    CUDA_NATIVE_FAKE_ENUM_DELAY_MS=100 "$API" init-observer
# The provider that is in use is read while the first initialization runs:
# the getter and the selection of the provider must not race, and the answer
# is always a provider the library knows.  The thread sanitizer build of the
# same case is the one that sees the race.
run_case "the provider in use is safe under a concurrent initialization" env \
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_ENUM_DELAY_MS=50 "$API" \
    provider-race
run_case "an NVRM observer never sees false success during initialization" env \
    CUDA_NATIVE_BACKEND=nvrm "$API" init-observer
# The native provider without the native library: the library says that the
# library it needs is not there, and it does not report a device it did not
# see.  The name of the library is given, so the case is the same on a
# machine where the library is installed.
run_case "the native provider without the native library" env \
    CUDA_NATIVE_BACKEND=nvrm CUDA_NATIVE_NVRM_LIBRARY=libnvrm-not-installed.so.1 \
    "$API" nvrm-absent
# The memory API against the synthetic provider: the contract is the same
# for every provider, and the memory is the provider's.
run_case "the memory API against the synthetic provider" env \
    CUDA_NATIVE_BACKEND=fake "$API" memory
