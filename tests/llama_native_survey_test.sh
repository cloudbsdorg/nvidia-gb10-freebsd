#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# llama_native_survey_test.sh - scripts/llama-native-survey.sh against a stub
# compiler.  The stub answers like a real preprocessor
# would: two rounds report a header the SDK does not have, and the third
# preprocesses cleanly.  The test checks that the survey keeps stubbing until
# no new header is reported, that it reads the CUDA names only out of
# ggml-cuda's own files, that it classifies each name against the exported
# names of our two libraries and the headers of the SDK, that it never writes
# outside its own WORK directory, and that a run which did not converge says
# so instead of reporting a result.
#
# Run: sh tests/llama_native_survey_test.sh
# Env: TMPDIR (scratch; default <repo>/tmp).

# No -e: a check that fails has to be counted and reported, not abort the run.
set -u

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REAL_REPO=$(CDPATH= cd -- "$HERE/.." && pwd)
SURVEY=$REAL_REPO/scripts/llama-native-survey.sh
SCRATCH=${TMPDIR:-$REAL_REPO/tmp}
mkdir -p "$SCRATCH"
W=$(mktemp -d "$SCRATCH/llama-native-survey-test.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

PASS=0
FAIL=0
ok() { PASS=$((PASS + 1)); printf 'ok   %s\n' "$1"; }
bad() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }
expect_rc() {
	if [ "$2" -eq "$3" ]; then ok "$1"; else bad "$1 (rc=$2, want $3)"; fi
}
finish() {
	printf '%d passed, %d failed\n' "$PASS" "$FAIL"
	[ "$FAIL" -le 76 ] || FAIL=76
	exit "$FAIL"
}

if [ ! -f "$SURVEY" ]; then
	echo "the survey $SURVEY does not exist" >&2
	bad "scripts/llama-native-survey.sh exists"
	finish
fi

# ---- the synthetic trees --------------------------------------------------
SRC=$W/src
mkdir -p "$SRC/ggml/src/ggml-cuda/vendors"
: > "$SRC/ggml/src/ggml-cuda/common.cuh"
: > "$SRC/ggml/src/ggml-cuda/ggml-cuda.cu"
: > "$SRC/ggml/src/ggml-cuda/vendors/cuda.h"
: > "$SRC/ggml/src/ggml-cuda/vendors/hip.h"
: > "$SRC/ggml/src/ggml-cuda/vendors/musa.h"

SDK=$W/sdk
mkdir -p "$SDK/include"
printf '#define CUDA_VERSION 13000\n' > "$SDK/include/cuda.h"
printf 'typedef struct cudaGraphExec_st *cudaGraphExec_t;\n' > "$SDK/include/driver_types.h"

FAKE_REPO=$W/repo
mkdir -p "$FAKE_REPO/lib/libcuda" "$FAKE_REPO/lib/libcudart"
cat > "$FAKE_REPO/lib/libcuda/Version.map" <<'MAP'
CUDA_1.0 {
global:
	cudaMalloc;
	cudaStreamCreate;
local:
	*;
};
MAP
cat > "$FAKE_REPO/lib/libcudart/Version.map" <<'MAP'
CUDART_1.0 {
global:
	cudaMemcpyAsync;
local:
	*;
};
MAP

BIN=$W/bin
mkdir -p "$BIN"
cat > "$BIN/stub-clang" <<'CLANG'
#!/bin/sh
# Test stand-in for the SDK-capable clang++ the survey runs.  The first two
# invocations (round one, host and device) report one missing header, the next
# two (round two) another, and every later invocation preprocesses cleanly.
# The include chain is the shape clang prints: "In file included from" notes
# that name the files which pulled the failing file in, then the error line,
# which names the file whose own #include could not be found.
state=${STUB_STATE:?}
case ${1:-} in
--version)
	echo "stub clang version 99.0"
	exit 0
	;;
esac
out=
device=0
while [ $# -gt 0 ]; do
	case $1 in
	-o)
		out=$2
		shift 2
		continue
		;;
	--cuda-device-only) device=1 ;;
	esac
	shift
done
n=$(cat "$state" 2>/dev/null || echo 0)
n=$((n + 1))
echo "$n" > "$state"
if [ "$n" -le 2 ]; then
	echo "In file included from /fake/work/all.cu:1:" >&2
	echo "In file included from /fake/ggml/src/ggml-cuda/common.cuh:38:" >&2
	echo "/fake/ggml/src/ggml-cuda/vendors/cuda.h:5:10: fatal error: 'cublas_v2.h' file not found" >&2
	exit 1
fi
if [ "$n" -le 4 ]; then
	echo "In file included from /fake/work/all.cu:70:" >&2
	echo "In file included from /fake/ggml/src/ggml-cuda/ggml-cuda.cu:12:" >&2
	echo "/fake/ggml/src/ggml-cuda/ggml-cuda.cuh:9:10: fatal error: 'nvml.h' file not found" >&2
	exit 1
fi
{
	echo '# 1 "/fake/ggml/src/ggml-cuda/common.cuh"'
	echo 'cudaError_t cudaMalloc(void **p, size_t n);'
	echo 'cudaStream_t stream; cudaStreamCreate(&stream);'
	echo 'cudaGraphExec_t graph_exec;'
	echo 'using cuda_t = typename traits::cuda_type;'
	echo 'mycudaFoo(bar);'
	echo '# 1 "/fake/ggml/src/ggml-cuda/ggml-cuda.cu"'
	echo 'cudaMemcpyAsync(dst, src, n, cudaMemcpyDefault, stream);'
	echo 'cublasSetStream(handle, stream);'
	echo 'nvmlDeviceGetCount(&count);'
	if [ "$device" -eq 1 ]; then
		echo 'cudaGridDependencySynchronize();'
	fi
	echo '# 1 "/fake/ggml/src/ggml-cpu/ggml-cpu.c"'
	echo 'cudaHostRegister(ptr, n, 0);'
} > "$out"
exit 0
CLANG
chmod 755 "$BIN/stub-clang"

cat > "$BIN/stub-clang-endless" <<'CLANG'
#!/bin/sh
# Test stand-in that never converges: every preprocessing invocation reports a
# header the SDK does not have, and no two invocations report the same one, so
# the survey runs into its round cap.
state=${STUB_STATE:?}
case ${1:-} in
--version)
	echo "stub clang version 99.0"
	exit 0
	;;
esac
out=
while [ $# -gt 0 ]; do
	case $1 in
	-o)
		out=$2
		shift 2
		continue
		;;
	esac
	shift
done
n=$(cat "$state" 2>/dev/null || echo 0)
n=$((n + 1))
echo "$n" > "$state"
echo "In file included from /fake/work/all.cu:1:" >&2
echo "/fake/ggml/src/ggml-cuda/endless.cu:1:10: fatal error: 'missing-$n.h' file not found" >&2
exit 1
CLANG
chmod 755 "$BIN/stub-clang-endless"

cat > "$BIN/stub-clang-badpass" <<'CLANG'
#!/bin/sh
# Test stand-in for a compiler that fails for a reason that is not a missing
# header (what the base clang does against our SDK).  Nothing is written, so
# the survey has no preprocessed pass to read names out of.
state=${STUB_STATE:?}
case ${1:-} in
--version)
	echo "stub clang version 99.0"
	exit 0
	;;
esac
n=$(cat "$state" 2>/dev/null || echo 0)
n=$((n + 1))
echo "$n" > "$state"
echo "/usr/lib/clang/21/include/__clang_cuda_math.h:284:13: error: use of undeclared identifier 'INT_MAX'" >&2
exit 1
CLANG
chmod 755 "$BIN/stub-clang-badpass"

cat > "$BIN/stub-clang-orphan" <<'CLANG'
#!/bin/sh
# Test stand-in whose error line carries no location of its own, so the survey
# has to fall back to the last "In file included from" note, and whose header
# name carries a glob character, so a word-split loop would expand it against
# the current directory.  The first two invocations report it; later ones
# preprocess cleanly.
state=${STUB_STATE:?}
case ${1:-} in
--version)
	echo "stub clang version 99.0"
	exit 0
	;;
esac
out=
while [ $# -gt 0 ]; do
	case $1 in
	-o)
		out=$2
		shift 2
		continue
		;;
	esac
	shift
done
n=$(cat "$state" 2>/dev/null || echo 0)
n=$((n + 1))
echo "$n" > "$state"
if [ "$n" -le 2 ]; then
	echo "In file included from /fake/work/all.cu:1:" >&2
	echo "In file included from /fake/ggml/src/ggml-cuda/common.cuh:38:" >&2
	echo "fatal error: 'star*.h' file not found" >&2
	exit 1
fi
printf '# 1 "/fake/ggml/src/ggml-cuda/common.cuh"\n' > "$out"
exit 0
CLANG
chmod 755 "$BIN/stub-clang-orphan"

cat > "$BIN/stub-clang-refuse" <<'CLANG'
#!/bin/sh
# Test stand-in that reports a header name the survey must refuse to stub:
# $STUB_BAD_NAME is not a plain relative path, so a stub for it could be
# written outside WORK.
state=${STUB_STATE:?}
case ${1:-} in
--version)
	echo "stub clang version 99.0"
	exit 0
	;;
esac
n=$(cat "$state" 2>/dev/null || echo 0)
n=$((n + 1))
echo "$n" > "$state"
echo "In file included from /fake/work/all.cu:1:" >&2
echo "/fake/ggml/src/ggml-cuda/vendors/cuda.h:5:10: fatal error: '${STUB_BAD_NAME:?}' file not found" >&2
exit 1
CLANG
chmod 755 "$BIN/stub-clang-refuse"

# survey_run NAME WORK [EXTRA...] - run the survey; $rc is its exit status.
survey_run() {
	_name=$1
	_work=$2
	shift 2
	rc=0
	SURVEY_CLANG=$BIN/stub-clang REPO=$FAKE_REPO STUB_STATE=$W/$_name.state \
	    sh "$SURVEY" "$SRC" "$SDK" "$_work" "$@" > "$W/$_name.log" 2>&1 || rc=$?
}

# ---- the survey itself ----------------------------------------------------
survey_run main "$W/work"
expect_rc "the survey runs" $rc 0
WORK=$W/work
grep -q 'files in the union: 3' "$WORK/survey.md"
expect_rc "the union leaves vendors/hip.h and vendors/musa.h out" $? 0
grep -q 'converged: 1' "$WORK/survey.md"
expect_rc "the survey stops when no new header is reported" $? 0
grep -q 'rounds: 3' "$WORK/survey.md"
expect_rc "the survey counts the round it converged in" $? 0
[ "$(wc -l < "$WORK/missing.tsv" | tr -d ' ')" = 2 ]
expect_rc "two missing headers were recorded" $? 0
sort -u "$WORK/missing.tsv" | cut -f1 | tr '\n' ' ' | grep -q '^cublas_v2\.h nvml\.h $'
expect_rc "the missing headers are cublas_v2.h and nvml.h" $? 0
grep -q 'vendors/cuda\.h:5' "$WORK/missing.tsv" &&
    grep -q 'ggml-cuda\.cuh:9' "$WORK/missing.tsv"
expect_rc "each missing header is recorded with the file whose include failed" $? 0
! grep -q 'common\.cuh:38' "$WORK/missing.tsv" &&
    ! grep -q 'ggml-cuda\.cu:12' "$WORK/missing.tsv"
expect_rc "a file that only pulled the includer in is not recorded as the includer" $? 0
awk -F '\t' '$1 == "cublas_v2.h" && $3 == "stubbed"' "$WORK/missing.tsv" | grep -q .
expect_rc "the record says what the survey did with each header" $? 0
[ "$(ls "$WORK"/round-*-*.err 2>/dev/null | wc -l | tr -d ' ')" = 6 ] &&
    [ -f "$WORK/round-3-device.err" ]
expect_rc "the errors of every round and pass are kept" $? 0
grep -q 'cublas_v2\.h' "$WORK/round-1-host.err" &&
    grep -q 'nvml\.h' "$WORK/round-2-device.err"
expect_rc "each kept log carries the header its round reported" $? 0
[ -f "$WORK/stubs/cublas_v2.h" ] && [ -f "$WORK/stubs/nvml.h" ]
expect_rc "a stub was written for each missing header" $? 0
[ "$(cat "$W/main.state")" = 6 ]
expect_rc "the stub compiler ran three rounds of two passes" $? 0

# ---- the names ------------------------------------------------------------
grep -q '^exported  *host  *call  *cudaMalloc$' "$WORK/symbols.txt"
expect_rc "cudaMalloc is exported" $? 0
grep -q '^exported  *host  *call  *cudaStreamCreate$' "$WORK/symbols.txt"
expect_rc "cudaStreamCreate is exported" $? 0
grep -q '^exported  *host  *call  *cudaMemcpyAsync$' "$WORK/symbols.txt"
expect_rc "cudaMemcpyAsync is exported by the runtime's map" $? 0
grep -q '^declared  *host  *type  *cudaGraphExec_t$' "$WORK/symbols.txt"
expect_rc "a type used only in a declaration is still counted" $? 0
grep -q '^absent  *host  *type  *cudaStream_t$' "$WORK/symbols.txt"
expect_rc "a type the SDK does not declare is absent" $? 0
grep -q '^own  *host  *type  *cuda_t$' "$WORK/symbols.txt"
expect_rc "a type ggml-cuda declares itself is not a gap" $? 0
! grep -q '^absent.*cuda_t$' "$WORK/symbols.txt"
expect_rc "a type ggml-cuda declares itself is not counted as absent" $? 0
grep -q 'declared by ggml-cuda itself 1' "$WORK/survey.md"
expect_rc "the record counts the names ggml-cuda declares itself" $? 0
grep -q '^absent  *host  *call  *cublasSetStream$' "$WORK/symbols.txt"
expect_rc "cublasSetStream is absent" $? 0
grep -q '^absent  *host  *call  *nvmlDeviceGetCount$' "$WORK/symbols.txt"
expect_rc "nvmlDeviceGetCount is absent" $? 0
grep -q '^absent  *device-only  *call  *cudaGridDependencySynchronize$' "$WORK/symbols.txt"
expect_rc "a name that exists only in the device pass is marked device-only" $? 0
! grep -q 'cudaHostRegister' "$WORK/symbols.txt"
expect_rc "a name from another backend's file is not counted" $? 0
! grep -q 'cudaMemcpyDefault' "$WORK/symbols.txt"
expect_rc "a name that is not called is not counted" $? 0
! grep -qw 'cudaFoo' "$WORK/symbols.txt"
expect_rc "a name that only ends in a CUDA name is not counted" $? 0
grep -q 'of the absent names: 3 calls and 2 types' "$WORK/survey.md"
expect_rc "the record splits the absent names into calls and types" $? 0

# ---- the second run carries the caller's extra flags ----------------------
survey_run extra "$W/work-extra" -DCUDART_VERSION=13000
expect_rc "the survey runs with extra flags" $rc 0
grep -q 'CUDART_VERSION=13000' "$W/work-extra/survey.md"
expect_rc "the record names the extra flag" $? 0

# ---- a pass that fails for another reason is not a result -----------------
rc=0
SURVEY_CLANG=$BIN/stub-clang-badpass REPO=$FAKE_REPO STUB_STATE=$W/badpass.state \
    sh "$SURVEY" "$SRC" "$SDK" "$W/work-badpass" > "$W/badpass.log" 2>&1 || rc=$?
expect_rc "a survey whose pass failed for another reason is not a result" $rc 1
! grep -q 'converged: 1' "$W/work-badpass/survey.md" &&
    grep -q 'converged: 0' "$W/work-badpass/survey.md" &&
    grep -q 'INCOMPLETE' "$W/work-badpass/survey.md"
expect_rc "the record of that survey says it did not converge" $? 0
[ -f "$W/work-badpass/incomplete" ] && grep -q 'pass failed' "$W/work-badpass/incomplete"
expect_rc "the marker says which pass failed" $? 0
grep -q 'INCOMPLETE' "$W/badpass.log"
expect_rc "a survey that did not converge says so on stderr too" $? 0
[ "$(cat "$W/badpass.state")" = 2 ]
expect_rc "a pass that reports no header ends the round at once" $? 0

# ---- a survey that never converges says so --------------------------------
rc=0
SURVEY_CLANG=$BIN/stub-clang-endless REPO=$FAKE_REPO STUB_STATE=$W/endless.state \
    sh "$SURVEY" "$SRC" "$SDK" "$W/work-endless" > "$W/endless.log" 2>&1 || rc=$?
expect_rc "a survey that hits its round cap is not a result" $rc 1
[ -f "$W/work-endless/incomplete" ] && grep -q 'round cap' "$W/work-endless/incomplete"
expect_rc "an incomplete survey leaves a marker that names the cap" $? 0
grep -q 'converged: 0' "$W/work-endless/survey.md" &&
    grep -q 'INCOMPLETE' "$W/work-endless/survey.md"
expect_rc "the record of an incomplete survey says it is incomplete" $? 0
grep -q 'INCOMPLETE' "$W/endless.log"
expect_rc "an incomplete survey says so on stderr too" $? 0
[ "$(cat "$W/endless.state")" = 80 ]
expect_rc "the cap is forty rounds of two passes" $? 0

# ---- a header name with no location, and one with a glob character --------
GLOBCWD=$W/globcwd
mkdir -p "$GLOBCWD"
: > "$GLOBCWD/star-decoy.h"
rc=0
(cd "$GLOBCWD" && SURVEY_CLANG=$BIN/stub-clang-orphan REPO=$FAKE_REPO \
    STUB_STATE=$W/orphan.state sh "$SURVEY" "$SRC" "$SDK" "$W/work-orphan") \
    > "$W/orphan.log" 2>&1 || rc=$?
expect_rc "a survey with an unlocated error still runs" $rc 0
awk -F '\t' '$1 == "star*.h" && $2 == "/fake/ggml/src/ggml-cuda/common.cuh:38" &&
    $3 == "stubbed"' "$W/work-orphan/missing.tsv" | grep -q .
expect_rc "an error line with no location falls back to the last include note" $? 0
[ -f "$W/work-orphan/stubs/star*.h" ]
expect_rc "a header name with a glob character is stubbed literally" $? 0
[ "$(ls -A "$W/work-orphan/stubs" | wc -l | tr -d ' ')" = 1 ]
expect_rc "the glob was not expanded against the current directory" $? 0

# ---- a header name that is not a plain relative path ----------------------
for bad in "../../escape.h" "$W/abs-evil.h"; do
	tag=$(printf '%s' "$bad" | tr -c 'A-Za-z0-9' '-')
	rc=0
	SURVEY_CLANG=$BIN/stub-clang-refuse REPO=$FAKE_REPO STUB_STATE=$W/refuse-$tag.state \
	    STUB_BAD_NAME=$bad sh "$SURVEY" "$SRC" "$SDK" "$W/work-refuse-$tag" \
	    > "$W/refuse-$tag.log" 2>&1 || rc=$?
	expect_rc "a header name that could escape WORK is not a result ($bad)" $rc 1
	[ ! -e "$W/escape.h" ] && [ ! -e "$W/abs-evil.h" ]
	expect_rc "nothing was written outside WORK ($bad)" $? 0
	awk -F '\t' -v h="$bad" '$1 == h && $3 == "refused"' "$W/work-refuse-$tag/missing.tsv" |
	    grep -q .
	expect_rc "the refused name is recorded as refused ($bad)" $? 0
	[ -f "$W/work-refuse-$tag/incomplete" ] &&
	    grep -q 'refused' "$W/work-refuse-$tag/incomplete"
	expect_rc "the marker says the survey refused a name ($bad)" $? 0
	[ "$(cat "$W/refuse-$tag.state")" = 2 ]
	expect_rc "the survey stops instead of spinning on a name it cannot stub ($bad)" $? 0
done

# ---- the document a reader follows ----------------------------------------
DOC=$REAL_REPO/docs/llama-native-build.md
[ -f "$DOC" ]
expect_rc "docs/llama-native-build.md exists" $? 0
grep -q 'SURVEY_CLANG=/usr/local/llvm23/bin/clang++' "$DOC"
expect_rc "the document gives the survey a compiler it can use" $? 0
grep -q '^## 3\. The ladder behind the gate' "$DOC" && grep -q 'section 3' "$DOC"
expect_rc "the document's reference to the ladder resolves to a heading" $? 0
# The needles of the personal paths are the ones the list of the repository
# holds, and the list is read here: a file of the tests that carries the
# needle itself is a hit of the scan of the tests.  The list must hold a
# needle: an empty one would make this check pass without checking anything.
LIST=$REAL_REPO/tests/lib/personal-paths.txt
[ -r "$LIST" ]
expect_rc "the list of the personal-path needles is readable" $? 0
# pp_load writes the needles as they are meant ({home} and {work} are the
# names of a directory in test data), so a real path is a hit.
. "$REAL_REPO/tests/lib/personal-paths.sh"
pp_load "$LIST" "$W/needles" "$W/allows"
expect_rc "the list of the personal-path needles holds a needle" $? 0
pp_hits "$W/needles" "$W/allows" "$DOC" > "$W/doc.hits"
[ ! -s "$W/doc.hits" ]
expect_rc "the document carries no personal path" $? 0
# the control: the same scan sees a home directory and a work directory
printf 'cd /%s/anyone/x\nsee ~/%s/run\nclean line\n' home work > "$W/personal.md"
pp_hits "$W/needles" "$W/allows" "$W/personal.md" > "$W/control.hits"
[ "$(wc -l < "$W/control.hits" | tr -d ' ')" -eq 2 ]
expect_rc "the scan of the document sees a real home path and a real work path" $? 0
# ---- refusals -------------------------------------------------------------
rc=0
sh "$SURVEY" "$SRC" "$SDK" "$W/work" > "$W/refuse-work.log" 2>&1 || rc=$?
expect_rc "a WORK directory that exists is refused" $rc 2
rc=0
sh "$SURVEY" "$W" "$SDK" "$W/work-notllama" > "$W/refuse-src.log" 2>&1 || rc=$?
expect_rc "a source tree that is not llama.cpp is refused" $rc 2
rc=0
REPO=$FAKE_REPO STUB_STATE=$W/noclang.state sh "$SURVEY" "$SRC" "$SDK" "$W/work-noclang" \
    > "$W/refuse-clang.log" 2>&1 || rc=$?
expect_rc "a survey without SURVEY_CLANG is refused" $rc 2
grep -q 'SURVEY_CLANG=/usr/local/llvm23/bin/clang++' "$W/refuse-clang.log"
expect_rc "the refusal names a compiler that can read the SDK" $? 0
rc=0
REPO=$W/empty-repo STUB_STATE=$W/nomap.state SURVEY_CLANG=$BIN/stub-clang \
    sh "$SURVEY" "$SRC" "$SDK" "$W/work-nomap" > "$W/refuse-map.log" 2>&1 || rc=$?
expect_rc "a repository without the version maps is refused" $rc 2
[ ! -e "$W/work-noclang" ] && [ ! -e "$W/work-nomap" ]
expect_rc "a refused survey leaves no WORK directory behind" $? 0

# ---- a source directory that cannot be read ------------------------------
# find reports it and goes on with the rest: the survey must not take the list it got for the list
mkdir -p "$SRC/ggml/src/ggml-cuda/hidden"
printf '__global__ void h(void) {}\n' > "$SRC/ggml/src/ggml-cuda/hidden/hidden.cu"
chmod 000 "$SRC/ggml/src/ggml-cuda/hidden"
survey_run unreadable "$W/work-unreadable"
chmod 755 "$SRC/ggml/src/ggml-cuda/hidden"
expect_rc "a source directory that cannot be read refuses the survey" $rc 2
grep -q 'hidden' "$W/unreadable.log"
expect_rc "the refusal names the directory" $? 0
[ ! -e "$W/work-unreadable/survey.md" ]
expect_rc "no survey is written from a partial list" $? 0
rm -rf "$SRC/ggml/src/ggml-cuda/hidden"

finish
