#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# build_native_llama_test.sh - scripts/build-native-llama.sh on synthetic
# trees.  No llama.cpp, no SDK build, no real compiler
# and no real cmake are needed: the SDK and the two object directories are
# handed in ready-made (one case hands in empty ones and a stand-in make), and
# cmake and the compilers are stubs that answer exactly what the script asks of
# them.
#
# Cases:
#   (a) refusals: no arguments, one argument, a source tree that is not
#       llama.cpp, an OUTDIR inside the source tree, a symbolic-link OUTDIR, a
#       non-empty OUTDIR, a jobs value that is not a number;
#   (b) the configure step fails: exit 1, the record carries every section and
#       the probe's error, no build was started and no llama-bench exists;
#   (c) the configure step passes and the build completes: exit 0;
#   (d) the configure step passes and the build fails: exit 1;
#   (e) the nvcc stand-in of the gate diagnostic answers CMake's two probes,
#       refuses everything else, and carries no path from the caller;
#   (f) staging fails: exit 1, and neither the configure step nor a survey
#       runs;
#   (g) a survey that cannot run is recorded as a failed survey, never as a
#       result;
#   (h) a survey that runs: the header list is under section 6 and the name
#       list under section 7, each survey is named and explained in both, and
#       the driver hands the survey its own architecture and type pairs;
#   (i) the build jobs are capped at half of hw.ncpu;
#   (j) the two libraries are built when their object directories are empty,
#       and a library that does not build stops the run;
#   (k) an SDK whose cuda.h has no CUDA_VERSION still produces a whole record;
#   (l) no survey compiler: the record names the variable, never an empty
#       compiler;
#   (m) a survey that did not converge is recorded as such in both sections;
#   (n) a log with more errors than the record shows says it was truncated.
#
# Run: sh tests/build_native_llama_test.sh
# Env: TMPDIR (scratch; default <repo>/tmp).

# No -e: a check that fails has to be counted and reported, not abort the run.
set -u

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REAL_REPO=$(CDPATH= cd -- "$HERE/.." && pwd)
DRIVER=$REAL_REPO/scripts/build-native-llama.sh
SCRATCH=${TMPDIR:-$REAL_REPO/tmp}
mkdir -p "$SCRATCH"
W=$(mktemp -d "$SCRATCH/build-native-llama-test.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

PASS=0
FAIL=0
ok() { PASS=$((PASS + 1)); printf 'ok   %s\n' "$1"; }
bad() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }
# expect_rc NAME RC WANT: rc captured by the caller on its own line before.
expect_rc() {
	if [ "$2" -eq "$3" ]; then ok "$1"; else bad "$1 (rc=$2, want $3)"; fi
}
finish() {
	printf '%d passed, %d failed\n' "$PASS" "$FAIL"
	[ "$FAIL" -le 76 ] || FAIL=76
	exit "$FAIL"
}

if [ ! -f "$DRIVER" ]; then
	echo "the driver $DRIVER does not exist" >&2
	bad "scripts/build-native-llama.sh exists"
	finish
fi

# ---- the synthetic trees --------------------------------------------------
SRC=$W/src
mkdir -p "$SRC/ggml/src/ggml-cuda" "$SRC/ggml/include"
: > "$SRC/CMakeLists.txt"
: > "$SRC/ggml/src/ggml-cuda/CMakeLists.txt"
printf 'int ggml_dummy;\n' > "$SRC/ggml/include/ggml.h"
printf '__global__ void k(void) {}\n' > "$SRC/ggml/src/ggml-cuda/ggml-cuda.cu"

SDK=$W/sdk
mkdir -p "$SDK/include" "$SDK/bin" "$SDK/lib64" "$SDK/nvvm/libdevice"
printf '#define CUDA_VERSION 13000\n#define CUDA_NATIVE_VERSION 100\n' > "$SDK/include/cuda.h"
printf '{"cuda":{"name":"cuda-native","version":"13.0"}}\n' > "$SDK/version.json"
printf '#!/bin/sh\nexit 0\n' > "$SDK/bin/ptxas"
chmod 755 "$SDK/bin/ptxas"

OBJC=$W/obj-libcuda
OBJR=$W/obj-libcudart
mkdir -p "$OBJC" "$OBJR"
: > "$OBJC/libcuda.so.1"
: > "$OBJR/libcudart-native.so.13"

FAKE_REPO=$W/repo
mkdir -p "$FAKE_REPO/lib/cuda-native" "$FAKE_REPO/lib/libcuda" "$FAKE_REPO/lib/libcudart"
cat > "$FAKE_REPO/lib/cuda-native/mksdk.sh" <<'MKSDK'
#!/bin/sh
echo "mksdk: refusing: this is the stand-in of the test" >&2
exit 1
MKSDK
chmod 755 "$FAKE_REPO/lib/cuda-native/mksdk.sh"

BIN=$W/bin
mkdir -p "$BIN"
cat > "$BIN/cmake" <<'CMAKE'
#!/bin/sh
# Test stand-in for cmake: the configure step and the build each pass or fail
# on demand, and a build that passes makes the binary the driver looks for.
# STUB_MANY_ERRORS makes the configure step print sixty distinct error lines.
mode=configure
dir=
while [ $# -gt 0 ]; do
	case $1 in
	--build)
		mode=build
		dir=$2
		shift 2
		continue
		;;
	-B)
		dir=$2
		shift 2
		continue
		;;
	esac
	shift
done
if [ "$mode" = build ]; then
	rc=${STUB_BUILD_RC:-0}
	if [ "$rc" -ne 0 ]; then
		echo "CMake Error: the build failed" >&2
		exit "$rc"
	fi
	mkdir -p "$dir/bin"
	printf '#!/bin/sh\necho stub llama-bench\n' > "$dir/bin/llama-bench"
	chmod 755 "$dir/bin/llama-bench"
	exit 0
fi
rc=${STUB_CONFIGURE_RC:-1}
if [ -n "${STUB_MANY_ERRORS:-}" ]; then
	i=1
	while [ "$i" -le 60 ]; do
		echo "CMake Error at ggml/src/ggml-cuda/CMakeLists.txt:$i (enable_language):"
		i=$((i + 1))
	done
	exit "$rc"
fi
if [ "$rc" -ne 0 ]; then
	echo "CMake Error at ggml/src/ggml-cuda/CMakeLists.txt:73 (enable_language):"
	echo "  The CUDA compiler identification is unknown"
	exit "$rc"
fi
echo "-- The CUDA compiler identification is Clang 99"
exit 0
CMAKE
chmod 755 "$BIN/cmake"

cat > "$BIN/fake-cc" <<'CC'
#!/bin/sh
case ${1:-} in
--version)
	echo "fake cc version 1.0"
	exit 0
	;;
esac
exit 0
CC
chmod 755 "$BIN/fake-cc"

cat > "$BIN/fake-cuda-compiler" <<'CUDACC'
#!/bin/sh
# The base clang's answer to a .cu against our SDK, in two lines.  Every
# invocation appends its arguments to $STUB_ARGS when that is set.
if [ -n "${STUB_ARGS:-}" ]; then
	printf '%s\n' "$*" >> "$STUB_ARGS"
fi
case ${1:-} in
--version)
	echo "fake clang version 1.0"
	exit 0
	;;
esac
rc=${STUB_PROBE_RC:-1}
if [ "$rc" -ne 0 ]; then
	echo "In file included from <built-in>:1:"
	echo "/usr/lib/clang/21/include/__clang_cuda_math.h:284:13: error: use of undeclared identifier 'INT_MAX'"
	echo "/usr/lib/clang/21/include/__clang_cuda_runtime_wrapper.h:388:10: fatal error: 'texture_fetch_functions.h' file not found"
	exit 1
fi
exit 0
CUDACC
chmod 755 "$BIN/fake-cuda-compiler"

cat > "$BIN/stub-make" <<'MAKE'
#!/bin/sh
# Test stand-in for make: it records what it was given and creates the marker
# of the library whose directory it was run in.
{
	echo "cwd=$PWD"
	echo "makeobjdir=${MAKEOBJDIR:-}"
	echo "libcuda_obj=${LIBCUDA_OBJ:-}"
} >> "${STUB_MAKE_DUMP:-/dev/null}"
case $(basename "$PWD") in
libcuda) marker=libcuda.so.1 ;;
libcudart) marker=libcudart-native.so.13 ;;
*)
	echo "stub make: unknown directory $PWD" >&2
	exit 1
	;;
esac
if [ -n "${STUB_MAKE_FAIL:-}" ]; then
	echo "make: *** [$marker] Error 1" >&2
	exit 1
fi
mkdir -p "$MAKEOBJDIR" || exit 1
: > "$MAKEOBJDIR/$marker"
exit 0
MAKE
chmod 755 "$BIN/stub-make"

# driver_env - the environment every run shares.  The survey clang is a real
# file, so the gate diagnostic runs its second configure; the surveys
# themselves are left out unless a case turns them on.
driver_env() {
	LLAMA_NATIVE_SDK=$SDK
	LLAMA_NATIVE_LIBCUDA_OBJ=$OBJC
	LLAMA_NATIVE_LIBCUDART_OBJ=$OBJR
	LLAMA_NATIVE_CC=$BIN/fake-cc
	LLAMA_NATIVE_CXX=$BIN/fake-cc
	LLAMA_NATIVE_CUDA_COMPILER=$BIN/fake-cuda-compiler
	LLAMA_NATIVE_SURVEY_CLANG=$BIN/fake-cc
	LLAMA_NATIVE_CMAKE=$BIN/cmake
	LLAMA_NATIVE_MAKE=$BIN/fake-cc
	LLAMA_NATIVE_SURVEYS=0
	LLAMA_NATIVE_JOBS=1
	LLAMA_NATIVE_ARCH=sm_120
	LLAMA_NATIVE_FA_QUANTS='q4_0-q4_0;q8_0-q8_0;f16-f16;bf16-bf16;f8_e4m3-f8_e4m3'
	REPO=$FAKE_REPO
	STUB_CONFIGURE_RC=1
	STUB_BUILD_RC=0
	STUB_PROBE_RC=1
	STUB_MANY_ERRORS=
	STUB_ARGS=
	STUB_MAKE_DUMP=
	STUB_MAKE_FAIL=
	export LLAMA_NATIVE_SDK LLAMA_NATIVE_LIBCUDA_OBJ LLAMA_NATIVE_LIBCUDART_OBJ
	export LLAMA_NATIVE_CC LLAMA_NATIVE_CXX LLAMA_NATIVE_CUDA_COMPILER
	export LLAMA_NATIVE_SURVEY_CLANG LLAMA_NATIVE_CMAKE LLAMA_NATIVE_MAKE
	export LLAMA_NATIVE_SURVEYS LLAMA_NATIVE_JOBS LLAMA_NATIVE_ARCH
	export LLAMA_NATIVE_FA_QUANTS REPO
	export STUB_CONFIGURE_RC STUB_BUILD_RC STUB_PROBE_RC STUB_MANY_ERRORS STUB_ARGS
	export STUB_MAKE_DUMP STUB_MAKE_FAIL
}

# run NAME ARGS... - run the driver; the exit status lands in $rc and the
# output in $W/NAME.log.
run() {
	_name=$1
	shift
	rc=0
	sh "$DRIVER" "$@" > "$W/$_name.log" 2>&1 || rc=$?
}

# ---- (a) refusals ---------------------------------------------------------
driver_env
run noargs
expect_rc "no arguments is a usage error" $rc 2
run onearg "$SRC"
expect_rc "one argument is a usage error" $rc 2
run notllama "$W" "$W/out-notllama"
expect_rc "a source tree that is not llama.cpp is refused" $rc 2
run inside "$SRC" "$SRC/out-inside"
expect_rc "an OUTDIR inside the source tree is refused" $rc 2
mkdir -p "$W/out-nonempty"
: > "$W/out-nonempty/leftover"
run nonempty "$SRC" "$W/out-nonempty"
expect_rc "a non-empty OUTDIR is refused" $rc 2
grep -q 'new or empty directory' "$W/nonempty.log"
expect_rc "the refusal says what to give instead" $? 0
mkdir -p "$W/link-target"
ln -s "$W/link-target" "$W/out-link"
run link "$SRC" "$W/out-link"
expect_rc "an OUTDIR that is a symbolic link is refused" $rc 2
driver_env
LLAMA_NATIVE_JOBS=abc
export LLAMA_NATIVE_JOBS
run jobsbad "$SRC" "$W/out-jobsbad"
expect_rc "a jobs value that is not a number is refused" $rc 2
grep -q 'LLAMA_NATIVE_JOBS' "$W/jobsbad.log"
expect_rc "the refusal names the variable" $? 0

# ---- (b) the configure step fails ----------------------------------------
driver_env
OUT=$W/out-fail
run fail "$SRC" "$OUT"
expect_rc "a failed configure step is exit 1" $rc 1
REC=$OUT/record.md
[ -f "$REC" ]
expect_rc "the run wrote a record" $? 0
grep -q '^## 1\. Staging' "$REC" && grep -q '^## 2\.' "$REC" &&
    grep -q '^## 3\.' "$REC" && grep -q '^## 4\.' "$REC" &&
    grep -q '^## 5\.' "$REC" && grep -q '^## Verdict' "$REC"
expect_rc "the record carries every section" $? 0
grep -q 'sdk: reused' "$REC"
expect_rc "the record says the SDK was reused, not rebuilt" $? 0
grep -q 'INT_MAX' "$REC"
expect_rc "the record carries the probe's error" $? 0
grep -q "^## 2\..*$BIN/fake-cuda-compiler" "$REC"
expect_rc "section 2 names the compiler the attempt used" $? 0
grep -q -- '--cuda-gpu-arch=sm_120' "$REC"
expect_rc "the probe was given the default architecture" $? 0
grep -q 'exit 1: the configure step failed' "$REC"
expect_rc "the record says the configure step failed" $? 0
[ ! -e "$OUT/build.log" ]
expect_rc "no build was started" $? 0
[ ! -e "$OUT/build/bin/llama-bench" ]
expect_rc "no llama-bench was produced" $? 0
! grep -q 'the build completed' "$REC"
expect_rc "the record does not claim a completed build" $? 0
! grep -q '^truncated:' "$REC"
expect_rc "a short log is not reported as truncated" $? 0
grep -q 'not run: LLAMA_NATIVE_SURVEYS=0' "$REC"
expect_rc "the record says the surveys were left out" $? 0

# ---- (e) the nvcc stand-in ------------------------------------------------
NVCC=$OUT/sdk-nvcc-probe/bin/nvcc
[ -x "$NVCC" ]
expect_rc "the gate diagnostic installed a stand-in nvcc" $? 0
"$NVCC" --version | grep -q 'release 13\.0'
expect_rc "the stand-in answers --version with the SDK's version" $? 0
"$NVCC" -v __cmake_determine_cuda | grep -q '^#\$ TOP='
expect_rc "the stand-in answers CMake's -v probe" $? 0
"$NVCC" -v __cmake_determine_cuda | grep -q "^#\$ TOP=$OUT/sdk-nvcc-probe$"
expect_rc "the stand-in answers with the SDK it sits in" $? 0
! grep -qF "$OUT" "$NVCC"
expect_rc "the stand-in carries no path from the caller" $? 0
rc=0
"$NVCC" -c foo.cu > "$W/nvcc-refuse.log" 2>&1 || rc=$?
[ "$rc" -ne 0 ] && grep -q 'refusing' "$W/nvcc-refuse.log"
expect_rc "the stand-in refuses a real compile" $? 0
rc=0
"$NVCC" -v something-else > "$W/nvcc-refuse2.log" 2>&1 || rc=$?
[ "$rc" -ne 0 ]
expect_rc "the stand-in refuses a -v that is not CMake's probe" $? 0

# ---- (e2) an SDK that holds links ----------------------------------------
# A reused SDK whose bin/nvcc is a link to a real compiler: the stand-in is written
# into the scratch copy as a file of its own, and the compiler it pointed at is not touched.
REALNVCC=$W/real-nvcc
printf '#!/bin/sh\necho the real compiler\n' > "$REALNVCC"
chmod 750 "$REALNVCC"
cp "$REALNVCC" "$W/real-nvcc.orig"
SDKL=$W/sdk-links
rm -rf "$SDKL"
cp -R "$SDK" "$SDKL"
ln -s "$REALNVCC" "$SDKL/bin/nvcc"
driver_env
LLAMA_NATIVE_SDK=$SDKL
export LLAMA_NATIVE_SDK
OUT=$W/out-links
run links "$SRC" "$OUT"
cmp -s "$REALNVCC" "$W/real-nvcc.orig"
expect_rc "the compiler an SDK link pointed at is not overwritten" $? 0
[ "$(stat -f %Lp "$REALNVCC")" = 750 ]
expect_rc "the mode of that compiler is not changed" $? 0
[ -f "$OUT/sdk-nvcc-probe/bin/nvcc" ] && [ ! -L "$OUT/sdk-nvcc-probe/bin/nvcc" ]
expect_rc "the stand-in is a file of its own, not a link" $? 0
"$OUT/sdk-nvcc-probe/bin/nvcc" --version | grep -q 'release 13\.0'
expect_rc "that stand-in answers" $? 0
# the bin directory itself a link to the directory of the real tools
SDKD=$W/sdk-dirlink
rm -rf "$SDKD" "$W/real-bin"
cp -R "$SDK" "$SDKD"
mkdir -p "$W/real-bin"
printf '#!/bin/sh\necho the real compiler\n' > "$W/real-bin/nvcc"
chmod 750 "$W/real-bin/nvcc"
cp "$W/real-bin/nvcc" "$W/real-bin-nvcc.orig"
rm -rf "$SDKD/bin"
ln -s "$W/real-bin" "$SDKD/bin"
LLAMA_NATIVE_SDK=$SDKD
export LLAMA_NATIVE_SDK
OUT=$W/out-dirlink
run dirlink "$SRC" "$OUT"
cmp -s "$W/real-bin/nvcc" "$W/real-bin-nvcc.orig"
expect_rc "a bin directory that is a link is not written through" $? 0

# ---- (c) the build completes ---------------------------------------------
driver_env
STUB_CONFIGURE_RC=0
STUB_BUILD_RC=0
export STUB_CONFIGURE_RC STUB_BUILD_RC
OUT=$W/out-ok
run ok "$SRC" "$OUT"
expect_rc "a completed build is exit 0" $rc 0
[ -x "$OUT/build/bin/llama-bench" ]
expect_rc "the build produced llama-bench" $? 0
grep -q 'the build completed' "$OUT/record.md"
expect_rc "the record says the build completed" $? 0

# ---- (d) the build fails --------------------------------------------------
driver_env
STUB_CONFIGURE_RC=0
STUB_BUILD_RC=2
export STUB_CONFIGURE_RC STUB_BUILD_RC
OUT=$W/out-buildfail
run buildfail "$SRC" "$OUT"
expect_rc "a failed build is exit 1" $rc 1
[ ! -e "$OUT/build/bin/llama-bench" ]
expect_rc "a failed build produces no llama-bench" $? 0
grep -q 'the build failed' "$OUT/record.md"
expect_rc "the record says the build failed" $? 0
! grep -q 'the build completed' "$OUT/record.md"
expect_rc "a failed build is not recorded as completed" $? 0

# ---- (f) staging fails ----------------------------------------------------
driver_env
LLAMA_NATIVE_SDK=$W/sdk-incomplete
export LLAMA_NATIVE_SDK
mkdir -p "$LLAMA_NATIVE_SDK/include"
: > "$LLAMA_NATIVE_SDK/include/cuda.h"
OUT=$W/out-staging
run staging "$SRC" "$OUT"
expect_rc "a failed staging step is exit 1" $rc 1
grep -q 'sdk: FAILED' "$OUT/record.md"
expect_rc "the record says the SDK could not be staged" $? 0
grep -q 'not run: staging failed' "$OUT/record.md"
expect_rc "the record says the configure step was not run" $? 0
[ ! -e "$OUT/configure.log" ]
expect_rc "no configure log exists" $? 0

# ---- (g) a survey that cannot run ----------------------------------------
driver_env
LLAMA_NATIVE_SURVEYS=1
LLAMA_NATIVE_SURVEY_CLANG=$W/no-such-clang
export LLAMA_NATIVE_SURVEYS LLAMA_NATIVE_SURVEY_CLANG
OUT=$W/out-survey
run survey "$SRC" "$OUT"
expect_rc "a survey that cannot run does not change the exit status" $rc 1
grep -q 'the survey failed' "$OUT/record.md"
expect_rc "the record says the survey failed" $? 0
grep -q "is not executable (from LLAMA_NATIVE_SURVEY_CLANG)" "$OUT/record.md"
expect_rc "the gate diagnostic says which variable gave the compiler" $? 0
! grep -q 'no such compiler' "$OUT/record.md"
expect_rc "the record does not leave a bare 'no such compiler'" $? 0
! grep -q '^missing headers:' "$OUT/record.md"
expect_rc "a failed survey leaves no header list in the record" $? 0
! grep -q '^absent names:' "$OUT/record.md"
expect_rc "a failed survey leaves no name list in the record" $? 0

# ---- (h) a survey that runs: one section per diagnostic -------------------
# The driver is run from a copy beside a stand-in survey, so the record's two
# survey sections can be checked without the real survey.
SCRIPTS=$W/scripts
mkdir -p "$SCRIPTS"
cp "$DRIVER" "$SCRIPTS/build-native-llama.sh"
cat > "$SCRIPTS/llama-native-survey.sh" <<'SURVEY'
#!/bin/sh
# Test stand-in for the survey: it writes the files the driver reads, and a
# note of what the driver handed it.
work=$3
shift 3
mkdir -p "$work"
printf 'cublas_v2.h\t/fake/ggml/src/ggml-cuda/vendors/cuda.h:5\tstubbed\n' > "$work/missing.tsv"
printf 'absent    host         call  cublasSetStream\n' > "$work/symbols.txt"
printf '# stub survey\n' > "$work/survey.md"
printf 'SURVEY_CLANG=%s\nSURVEY_ARCH=%s\nSURVEY_DEFS=%s\nEXTRA=%s\n' \
    "${SURVEY_CLANG:-}" "${SURVEY_ARCH:-}" "${SURVEY_DEFS:-}" "$*" > "$work/given.txt"
if [ -n "${STUB_SURVEY_INCOMPLETE:-}" ]; then
	printf 'the round cap was reached\n' > "$work/incomplete"
	exit 1
fi
exit 0
SURVEY
chmod 755 "$SCRIPTS/llama-native-survey.sh"
driver_env
LLAMA_NATIVE_SURVEYS=1
export LLAMA_NATIVE_SURVEYS
OUT=$W/out-survey-ok
rc=0
sh "$SCRIPTS/build-native-llama.sh" "$SRC" "$OUT" > "$W/survey-ok.log" 2>&1 || rc=$?
expect_rc "a survey that runs does not change the exit status" $rc 1
REC=$OUT/record.md
if awk '
	/^## 6\./ { six = 1; seven = 0 }
	/^## 7\./ { six = 0; seven = 1 }
	/^## Verdict/ { six = 0; seven = 0 }
	six && /^missing headers:$/ { m = 1 }
	six && /^cublas_v2\.h/ { h = 1 }
	seven && /^absent names:$/ { a = 1 }
	seven && /cublasSetStream/ { n = 1 }
	END { exit !(m && h && a && n) }' "$REC"; then
	ok "the header list sits under section 6 and the name list under section 7"
else
	bad "the header list sits under section 6 and the name list under section 7"
fi
[ "$(grep -c '^### sdk-as-is$' "$REC")" = 2 ] &&
    [ "$(grep -c '^### cudart-version$' "$REC")" = 2 ]
expect_rc "each survey is named once in each of the two sections" $? 0
[ "$(grep -c 'the SDK as it is' "$REC")" = 2 ] &&
    [ "$(grep -c "CUDART_VERSION defined as the SDK's own CUDA_VERSION" "$REC")" = 2 ]
expect_rc "each survey heading is followed by a line saying what it is" $? 0
! grep -q 'did not converge' "$REC"
expect_rc "a converged survey is not reported as incomplete" $? 0
grep -q '^SURVEY_ARCH=sm_120$' "$OUT/survey/sdk-as-is/given.txt"
expect_rc "the survey was given the driver's architecture" $? 0
grep -q '^SURVEY_DEFS=.*-DGGML_CUDA_USE_GRAPHS' "$OUT/survey/sdk-as-is/given.txt"
expect_rc "the survey keeps CUDA graphs on" $? 0
grep -q '^SURVEY_DEFS=.*-DGGML_CUDA_FA_QUANTS="q4_0-q4_0,q8_0-q8_0,f16-f16,bf16-bf16,f8_e4m3-f8_e4m3"$' \
    "$OUT/survey/sdk-as-is/given.txt"
expect_rc "the survey was given the driver's flash-attention type pairs" $? 0
grep -q '^EXTRA=-DCUDART_VERSION=13000$' "$OUT/survey/cudart-version/given.txt"
expect_rc "the second survey was given the SDK's CUDA version" $? 0

# ---- (i) the build jobs are capped ---------------------------------------
driver_env
STUB_CONFIGURE_RC=0
STUB_BUILD_RC=0
LLAMA_NATIVE_JOBS=999
export STUB_CONFIGURE_RC STUB_BUILD_RC LLAMA_NATIVE_JOBS
OUT=$W/out-jobs
run jobs "$SRC" "$OUT"
half=$(( $(/sbin/sysctl -n hw.ncpu) / 2 ))
[ "$half" -ge 1 ] || half=1
expect_rc "a run with a build is exit 0" $rc 0
grep -q "^- build jobs: $half " "$OUT/record.md"
expect_rc "the record shows the jobs capped at half of hw.ncpu" $? 0
grep -q -- " -j $half" "$OUT/record.md"
expect_rc "the build itself was given the capped number of jobs" $? 0

# ---- (j) the two libraries are built when their objects are not there ----
driver_env
LLAMA_NATIVE_MAKE=$BIN/stub-make
LLAMA_NATIVE_LIBCUDA_OBJ=$W/obj-libcuda-built
LLAMA_NATIVE_LIBCUDART_OBJ=$W/obj-libcudart-built
STUB_MAKE_DUMP=$W/make-dump.txt
export LLAMA_NATIVE_MAKE LLAMA_NATIVE_LIBCUDA_OBJ LLAMA_NATIVE_LIBCUDART_OBJ STUB_MAKE_DUMP
OUT=$W/out-stage
run stage "$SRC" "$OUT"
expect_rc "a run that builds both libraries keeps the attempt's exit status" $rc 1
grep -q "^- libcuda: built into $W/obj-libcuda-built$" "$OUT/record.md"
expect_rc "the record says libcuda was built" $? 0
grep -q "^- libcudart: built into $W/obj-libcudart-built$" "$OUT/record.md"
expect_rc "the record says libcudart was built" $? 0
[ -f "$W/obj-libcuda-built/libcuda.so.1" ] &&
    [ -f "$W/obj-libcudart-built/libcudart-native.so.13" ]
expect_rc "each library's marker file exists" $? 0
grep -q "^cwd=$FAKE_REPO/lib/libcuda$" "$W/make-dump.txt" &&
    grep -q "^makeobjdir=$W/obj-libcuda-built$" "$W/make-dump.txt" &&
    grep -q "^libcuda_obj=$W/obj-libcuda-built$" "$W/make-dump.txt"
expect_rc "libcuda was built in its own directory, into its own objects" $? 0
grep -q "^cwd=$FAKE_REPO/lib/libcudart$" "$W/make-dump.txt" &&
    grep -q "^makeobjdir=$W/obj-libcudart-built$" "$W/make-dump.txt" &&
    grep -q "^libcuda_obj=$W/obj-libcuda-built$" "$W/make-dump.txt"
expect_rc "libcudart was built in its own directory, against libcuda's objects" $? 0
driver_env
LLAMA_NATIVE_MAKE=$BIN/stub-make
LLAMA_NATIVE_LIBCUDA_OBJ=$W/obj-libcuda-fail
LLAMA_NATIVE_LIBCUDART_OBJ=$W/obj-libcudart-fail
STUB_MAKE_DUMP=$W/make-dump-fail.txt
STUB_MAKE_FAIL=1
export LLAMA_NATIVE_MAKE LLAMA_NATIVE_LIBCUDA_OBJ LLAMA_NATIVE_LIBCUDART_OBJ
export STUB_MAKE_DUMP STUB_MAKE_FAIL
OUT=$W/out-stagefail
run stagefail "$SRC" "$OUT"
expect_rc "a library that does not build is exit 1" $rc 1
grep -q '^- libcuda: FAILED' "$OUT/record.md"
expect_rc "the record says libcuda failed" $? 0
grep -q 'Error 1' "$OUT/record.md"
expect_rc "the record carries the error make printed" $? 0
grep -q 'staging failed' "$OUT/record.md"
expect_rc "the verdict blames staging" $? 0
[ ! -e "$OUT/configure.log" ]
expect_rc "no configure step ran" $? 0

# ---- (k) an SDK whose cuda.h has no CUDA_VERSION -------------------------
SDK_NOV=$W/sdk-noversion
mkdir -p "$SDK_NOV/include" "$SDK_NOV/bin" "$SDK_NOV/lib64" "$SDK_NOV/nvvm/libdevice"
printf '#define CUDA_NATIVE_VERSION 100\n' > "$SDK_NOV/include/cuda.h"
printf '{"cuda":{"name":"cuda-native","version":"13.0"}}\n' > "$SDK_NOV/version.json"
printf '#!/bin/sh\nexit 0\n' > "$SDK_NOV/bin/ptxas"
chmod 755 "$SDK_NOV/bin/ptxas"
driver_env
LLAMA_NATIVE_SDK=$SDK_NOV
export LLAMA_NATIVE_SDK
OUT=$W/out-noapi
run noapi "$SRC" "$OUT"
expect_rc "an SDK without CUDA_VERSION is still a recorded attempt" $rc 1
grep -q '^## Verdict' "$OUT/record.md"
expect_rc "the record reaches its verdict" $? 0
grep -q "not run: the SDK's cuda.h has no CUDA_VERSION" "$OUT/record.md"
expect_rc "the gate diagnostic says why it did not run" $? 0
[ ! -e "$OUT/sdk-nvcc-probe" ]
expect_rc "no stand-in nvcc was written" $? 0

# ---- (l) no survey compiler ----------------------------------------------
driver_env
LLAMA_NATIVE_SURVEYS=1
LLAMA_NATIVE_SURVEY_CLANG=
export LLAMA_NATIVE_SURVEYS LLAMA_NATIVE_SURVEY_CLANG
OUT=$W/out-nocl
run nocl "$SRC" "$OUT"
expect_rc "no survey compiler does not change the exit status" $rc 1
grep -q 'LLAMA_NATIVE_SURVEY_CLANG is empty' "$OUT/record.md"
expect_rc "the gate diagnostic names the variable that is empty" $? 0
! grep -q '^### survey-clang ()$' "$OUT/record.md"
expect_rc "the heading does not render an empty compiler" $? 0
grep -q 'not run: no SDK-capable clang (LLAMA_NATIVE_SURVEY_CLANG)' "$OUT/record.md"
expect_rc "the survey sections say why they did not run" $? 0

# ---- (m) a survey that did not converge ----------------------------------
driver_env
LLAMA_NATIVE_SURVEYS=1
STUB_SURVEY_INCOMPLETE=1
export LLAMA_NATIVE_SURVEYS STUB_SURVEY_INCOMPLETE
OUT=$W/out-incomplete
rc=0
sh "$SCRIPTS/build-native-llama.sh" "$SRC" "$OUT" > "$W/incomplete.log" 2>&1 || rc=$?
expect_rc "a survey that did not converge does not change the exit status" $rc 1
[ "$(grep -c 'did not converge' "$OUT/record.md")" = 4 ]
expect_rc "both sections say so for both surveys" $? 0
! grep -q '^missing headers:' "$OUT/record.md"
expect_rc "an incomplete survey leaves no header list in the record" $? 0
! grep -q '^absent names:' "$OUT/record.md"
expect_rc "an incomplete survey leaves no name list in the record" $? 0

# ---- (n) a log with more errors than the record shows --------------------
driver_env
STUB_MANY_ERRORS=1
export STUB_MANY_ERRORS
OUT=$W/out-many
run many "$SRC" "$OUT"
expect_rc "a log with many errors is still exit 1" $rc 1
grep -q '^truncated: [4-9][0-9] lines of this log matched' "$OUT/record.md"
expect_rc "the record says the excerpt was truncated" $? 0

finish
