#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# build-native-llama.sh - try to build llama.cpp's CUDA backend against the
# cuda-native SDK, and record what stops it.
#
#   sh scripts/build-native-llama.sh SRC OUTDIR
#
# SRC    a llama.cpp tree (ggml/src/ggml-cuda must exist)
# OUTDIR a directory that does not exist yet, or an empty one; it is not
#        inside SRC
#
# The attempt is the one the brief asks for: the base clang for C, C++ and
# CUDA, and our SDK tree as the CUDA toolkit.  Whatever stops it is written to
# OUTDIR/record.md, together with three diagnostics that are labelled as such
# and change nothing about the attempt:
#
#   5. the configure step behind CMake's nvcc gate (a scratch copy of the SDK
#      that carries a stand-in nvcc answering only CMake's two probes);
#   6. the header survey of ggml-cuda against the SDK;
#   7. the symbol survey of the same sources.
#
# The two surveys are handed the architecture and the flash-attention type
# pairs this run builds with, so what they describe is the build that was
# attempted and not some other configuration.
#
# Environment (all optional):
#   LLAMA_NATIVE_SDK            SDK tree (default OUTDIR/sdk); built with
#                               lib/cuda-native/mksdk.sh when it is not there
#   LLAMA_NATIVE_LIBCUDA_OBJ    libcuda objects (default OUTDIR/obj-libcuda)
#   LLAMA_NATIVE_LIBCUDART_OBJ  libcudart objects (default OUTDIR/obj-libcudart)
#   LLAMA_NATIVE_CC             C compiler (default /usr/bin/clang)
#   LLAMA_NATIVE_CXX            C++ compiler (default /usr/bin/clang++)
#   LLAMA_NATIVE_CUDA_COMPILER  CUDA compiler (default the C++ compiler)
#   LLAMA_NATIVE_ARCH           the --cuda-gpu-arch value (default sm_120)
#   LLAMA_NATIVE_FA_QUANTS      the flash-attention K-V type pairs, in CMake's
#                               own semicolon list (default the list ggml ships)
#   LLAMA_NATIVE_SURVEY_CLANG   a clang++ that can read the SDK.  Unset: use
#                               /usr/local/llvm23/bin/clang++ when it exists.
#                               Set but empty: there is none, and the two
#                               surveys are recorded as not run.
#   LLAMA_NATIVE_SURVEYS        0 leaves the two surveys out
#   LLAMA_NATIVE_JOBS           build jobs (default half of hw.ncpu, and never
#                               more than that)
#   LLAMA_NATIVE_CMAKE          the cmake to run (default cmake)
#   LLAMA_NATIVE_MAKE           the make that builds our two libraries
#                               (default make)
#   REPO                        this repository (default: the parent of this
#                               script's directory)
#
# Exit: 0 the build completed and OUTDIR/build/bin/llama-bench exists,
#       1 the attempt was recorded and nothing was built,
#       2 usage or refusal.

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd) || exit 1
REPO=${REPO:-$(CDPATH= cd -- "$HERE/.." && pwd)} || exit 1
SURVEY=$HERE/llama-native-survey.sh
DEFAULT_FA_QUANTS='q4_0-q4_0;q8_0-q8_0;f16-f16;bf16-bf16;f8_e4m3-f8_e4m3'

# Time: O(1).  Space: O(1).
usage() {
	echo "usage: sh $0 SRC OUTDIR"
	echo "  SRC     a llama.cpp tree (ggml/src/ggml-cuda)"
	echo "  OUTDIR  a new or empty directory, not inside SRC"
	echo "env: LLAMA_NATIVE_SDK, LLAMA_NATIVE_LIBCUDA_OBJ,"
	echo "     LLAMA_NATIVE_LIBCUDART_OBJ, LLAMA_NATIVE_CC, LLAMA_NATIVE_CXX,"
	echo "     LLAMA_NATIVE_CUDA_COMPILER, LLAMA_NATIVE_ARCH,"
	echo "     LLAMA_NATIVE_FA_QUANTS, LLAMA_NATIVE_SURVEY_CLANG,"
	echo "     LLAMA_NATIVE_SURVEYS, LLAMA_NATIVE_JOBS, LLAMA_NATIVE_CMAKE,"
	echo "     LLAMA_NATIVE_MAKE, REPO"
}

die2() {
	echo "build-native-llama: $*" >&2
	exit 2
}

[ $# -eq 2 ] || {
	usage >&2
	exit 2
}
case $1 in
-*)
	usage >&2
	exit 2
	;;
esac
case $2 in
'' | /)
	die2 "OUTDIR must be a directory that is not the root"
	;;
esac
[ -d "$1" ] || die2 "$1 is not a directory"
SRC=$(CDPATH= cd -- "$1" && pwd) || die2 "cannot read $1"
[ -f "$SRC/ggml/src/ggml-cuda/CMakeLists.txt" ] ||
    die2 "$SRC is not a llama.cpp tree (no ggml/src/ggml-cuda/CMakeLists.txt)"
case $2 in
/*) OUT=$2 ;;
*) OUT=$PWD/$2 ;;
esac
while :; do
	case $OUT in
	?*/) OUT=${OUT%/} ;;
	*) break ;;
	esac
done
case $OUT in
"$SRC" | "$SRC"/*) die2 "OUTDIR must not be inside the source tree" ;;
esac
[ -L "$OUT" ] && die2 "$OUT is a symbolic link; give a real directory"
if [ -e "$OUT" ]; then
	[ -d "$OUT" ] || die2 "$OUT exists and is not a directory"
	[ -z "$(ls -A -- "$OUT")" ] ||
	    die2 "$OUT is not empty; give a new or empty directory instead"
fi
mkdir -p -- "$OUT" || die2 "cannot create $OUT"

CC=${LLAMA_NATIVE_CC:-/usr/bin/clang}
CXX=${LLAMA_NATIVE_CXX:-/usr/bin/clang++}
if [ -n "${LLAMA_NATIVE_CUDA_COMPILER:-}" ]; then
	CUDACXX=$LLAMA_NATIVE_CUDA_COMPILER
	CUDA_VAR=LLAMA_NATIVE_CUDA_COMPILER
else
	CUDACXX=$CXX
	CUDA_VAR=LLAMA_NATIVE_CXX
fi
ARCH=${LLAMA_NATIVE_ARCH:-sm_120}
FA_QUANTS=${LLAMA_NATIVE_FA_QUANTS:-$DEFAULT_FA_QUANTS}
# What the build compiles: ggml/cmake/common.cmake lowercases the pair list,
# turns its semicolons into commas and adds the quotes, because the macro is
# used as a C string.  The survey is given exactly that string.
SURVEY_FA=$(printf '%s' "$FA_QUANTS" | tr 'A-Z' 'a-z' | tr ';' ',')
SURVEY_DEFS="-DGGML_CUDA_USE_GRAPHS -DGGML_CUDA_FA_QUANTS=\"$SURVEY_FA\""
if [ "${LLAMA_NATIVE_SURVEY_CLANG+set}" = set ]; then
	SURVEY_CLANG=$LLAMA_NATIVE_SURVEY_CLANG
elif [ -x /usr/local/llvm23/bin/clang++ ]; then
	SURVEY_CLANG=/usr/local/llvm23/bin/clang++
else
	SURVEY_CLANG=
fi
SDK=${LLAMA_NATIVE_SDK:-$OUT/sdk}
LIBCUDA_OBJ=${LLAMA_NATIVE_LIBCUDA_OBJ:-$OUT/obj-libcuda}
LIBCUDART_OBJ=${LLAMA_NATIVE_LIBCUDART_OBJ:-$OUT/obj-libcudart}
CMAKE=${LLAMA_NATIVE_CMAKE:-cmake}
MAKE=${LLAMA_NATIVE_MAKE:-make}

ncpu=$(/sbin/sysctl -n hw.ncpu 2>/dev/null) || ncpu=1
case $ncpu in
'' | *[!0-9]*) ncpu=1 ;;
esac
[ "$ncpu" -ge 1 ] || ncpu=1
half=$((ncpu / 2))
[ "$half" -ge 1 ] || half=1
JOBS=${LLAMA_NATIVE_JOBS:-$half}
case $JOBS in
'' | *[!0-9]*) die2 "LLAMA_NATIVE_JOBS must be whole jobs, got: $JOBS" ;;
esac
[ "$JOBS" -ge 1 ] || JOBS=1
[ "$JOBS" -le "$half" ] || JOBS=$half

REC=$OUT/record.md

# rec LINE - one line of the record.
rec() {
	printf '%s\n' "$*" >> "$REC"
}

# rec_errors FILE - the lines of a log that say something went wrong, each
# with the two lines that follow it (the reason is usually on the next line),
# at most 40 lines in all, and where the whole log is.  A log with more
# matching lines than that says so, so an excerpt is never read as the whole.
rec_errors() {
	_out=$(grep -E -i -A2 'error|not found|refus|cannot|unable|no such' "$1" 2>/dev/null |
	    awk '!seen[$0]++')
	_total=0
	if [ -n "$_out" ]; then
		_total=$(printf '%s\n' "$_out" | wc -l | tr -d ' ')
	fi
	rec '```'
	if [ -n "$_out" ]; then
		printf '%s\n' "$_out" | sed -n 1,40p >> "$REC"
	else
		echo "no line of this log says what went wrong" >> "$REC"
	fi
	rec '```'
	if [ "$_total" -gt 40 ]; then
		rec "truncated: $_total lines of this log matched; the first 40 are above."
	fi
	rec "full log: $1"
}

# stage_library NAME OBJ MARKER DIR - build one of our two libraries into OBJ
# unless its library is already there.
stage_library() {
	_name=$1
	_obj=$2
	_marker=$3
	_dir=$4
	if [ -f "$_obj/$_marker" ]; then
		rec "- $_name: reused $_obj"
		return 0
	fi
	mkdir -p -- "$_obj" || return 1
	if (cd "$_dir" && MAKEOBJDIR="$_obj" LIBCUDA_OBJ="$LIBCUDA_OBJ" "$MAKE") \
	    > "$OUT/build-$_name.log" 2>&1; then
		rec "- $_name: built into $_obj"
		return 0
	fi
	rec "- $_name: FAILED, see $OUT/build-$_name.log"
	rec_errors "$OUT/build-$_name.log"
	return 1
}

{
	echo "# llama.cpp against the cuda-native SDK"
	echo
	echo "- when: $(date -u '+%Y-%m-%dT%H:%M:%SZ')"
	echo "- host: $(uname -srm); hw.ncpu $ncpu; load $(/sbin/sysctl -n vm.loadavg 2>/dev/null)"
	echo "- source tree: $SRC"
	echo "- output: $OUT"
	echo "- C compiler: $CC ($("$CC" --version 2>/dev/null | sed -n 1p))"
	echo "- C++ compiler: $CXX ($("$CXX" --version 2>/dev/null | sed -n 1p))"
	echo "- CUDA compiler: $CUDACXX (from $CUDA_VAR)"
	echo "- architecture: $ARCH"
	echo "- flash-attention type pairs: $FA_QUANTS"
	echo "- build jobs: $JOBS (at most half of hw.ncpu)"
	echo
	echo "## 1. Staging"
	echo
} > "$REC"

staging=0
if [ -f "$SDK/version.json" ] && [ -f "$SDK/include/cuda.h" ]; then
	rec "- sdk: reused $SDK"
else
	if sh "$REPO/lib/cuda-native/mksdk.sh" "$SDK" > "$OUT/mksdk.log" 2>&1; then
		rec "- sdk: built $SDK"
	else
		rec "- sdk: FAILED, see $OUT/mksdk.log"
		rec_errors "$OUT/mksdk.log"
		staging=1
	fi
fi
stage_library libcuda "$LIBCUDA_OBJ" libcuda.so.1 "$REPO/lib/libcuda" || staging=1
stage_library libcudart "$LIBCUDART_OBJ" libcudart-native.so.13 "$REPO/lib/libcudart" ||
    staging=1
api=$(sed -n 's/^#define CUDA_VERSION \([0-9][0-9]*\)$/\1/p' "$SDK/include/cuda.h" 2>/dev/null)
rec "- CUDA_VERSION in the SDK: ${api:-unknown}"

# A kernel and nothing else: the errors the base clang makes come from its own
# CUDA wrapper, which it includes before anything this file says.
cat > "$OUT/probe.cu" <<'PROBE'
__global__ void probe_kernel(float *out)
{
	out[threadIdx.x] = 1.0f;
}
PROBE

rec ""
rec "## 2. The base clang against the SDK: $CUDACXX"
rec ""
rec "\`$CUDACXX -x cuda --cuda-path=$SDK --cuda-gpu-arch=$ARCH -c probe.cu\`"
if "$CUDACXX" -x cuda --cuda-path="$SDK" --cuda-gpu-arch="$ARCH" \
    -c "$OUT/probe.cu" -o "$OUT/probe.o" > "$OUT/probe.log" 2>&1; then
	rec ""
	rec "exit 0: this compiler can compile a .cu against the SDK."
	probe_ok=1
else
	rec ""
	rec "exit non-zero: this compiler cannot compile a .cu against the SDK."
	rec_errors "$OUT/probe.log"
	probe_ok=0
fi

rec ""
rec "## 3. cmake configure"
rec ""
rec "\`$CMAKE -S $SRC -B $OUT/build -G Ninja -DCMAKE_C_COMPILER=$CC -DCMAKE_CXX_COMPILER=$CXX -DCMAKE_CUDA_COMPILER=$CUDACXX -DCUDAToolkit_ROOT=$SDK -DGGML_CUDA=ON\`"
configure_rc=0
if [ "$staging" -ne 0 ]; then
	rec ""
	rec "not run: staging failed."
	configure_rc=1
elif "$CMAKE" -S "$SRC" -B "$OUT/build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_COMPILER="$CC" -DCMAKE_CXX_COMPILER="$CXX" \
    -DCMAKE_CUDA_COMPILER="$CUDACXX" -DCUDAToolkit_ROOT="$SDK" \
    -DGGML_CUDA=ON "-DGGML_CUDA_FA_QUANTS=$FA_QUANTS" \
    > "$OUT/configure.log" 2>&1; then
	rec ""
	rec "exit 0: the configure step passed."
else
	configure_rc=$?
	rec ""
	rec "exit $configure_rc: the configure step failed."
	rec_errors "$OUT/configure.log"
fi

rec ""
rec "## 4. Build"
rec ""
build_rc=1
if [ "$configure_rc" -ne 0 ]; then
	rec "not run: the configure step did not pass, so there is nothing to build."
else
	rec "\`$CMAKE --build $OUT/build -j $JOBS\`"
	if "$CMAKE" --build "$OUT/build" -j "$JOBS" > "$OUT/build.log" 2>&1; then
		if [ -x "$OUT/build/bin/llama-bench" ]; then
			rec ""
			rec "exit 0 and $OUT/build/bin/llama-bench exists: the build completed."
			build_rc=0
		else
			rec ""
			rec "exit 0 but $OUT/build/bin/llama-bench does not exist: the build is not complete."
		fi
	else
		rec ""
		rec "exit non-zero: the build failed."
		rec_errors "$OUT/build.log"
	fi
fi

# Diagnostic 5: behind CMake's nvcc gate.  CMake stops at "Could not find nvcc
# executable in path specified by CUDAToolkit_ROOT" before it ever runs the
# CUDA compiler, so the scratch copy of the SDK carries a stand-in nvcc that
# answers the two probes CMake makes (-v on its probe file, and --version) and
# refuses everything else.  It never compiles anything and it is never part of
# the SDK the attempt uses.  The stand-in reads the SDK it sits in from its own
# path, so no path from the caller is written into it.
rec ""
rec "## 5. Diagnostic: behind CMake's nvcc gate"
rec ""
PROBE_SDK=$OUT/sdk-nvcc-probe

# gate_run LABEL COMPILER VARIABLE - one configure step behind the gate.  A
# compiler that is empty or not executable is recorded with the variable that
# gave it, so the reader knows what to change.
gate_run() {
	_label=$1
	_compiler=$2
	_var=$3
	if [ -z "$_compiler" ]; then
		rec "### $_label"
		rec ""
		rec "not run: $_var is empty."
		return 0
	fi
	rec "### $_label ($_compiler)"
	rec ""
	if [ ! -x "$_compiler" ]; then
		rec "not run: $_compiler is not executable (from $_var)."
		return 0
	fi
	if "$CMAKE" -S "$SRC" -B "$OUT/build-gate-$_label" -G Ninja \
	    -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER="$CC" \
	    -DCMAKE_CXX_COMPILER="$CXX" -DCMAKE_CUDA_COMPILER="$_compiler" \
	    -DCUDAToolkit_ROOT="$PROBE_SDK" -DGGML_CUDA=ON \
	    "-DGGML_CUDA_FA_QUANTS=$FA_QUANTS" \
	    > "$OUT/configure-gate-$_label.log" 2>&1; then
		rec "exit 0: the configure step passed behind the gate."
	else
		rec "exit non-zero.  What the log says went wrong:"
		rec_errors "$OUT/configure-gate-$_label.log"
		rec "the last lines of the log:"
		rec '```'
		tail -n 12 "$OUT/configure-gate-$_label.log" >> "$REC"
		rec '```'
		rec "the compiler identification attempt, in full, is in"
		rec "$OUT/build-gate-$_label/CMakeFiles/CMakeConfigureLog.yaml"
	fi
	return 0
}

if [ -e "$PROBE_SDK" ]; then
	rec "not run: $PROBE_SDK already exists."
elif [ "$staging" -ne 0 ]; then
	rec "not run: staging failed."
elif [ -z "$api" ]; then
	rec "not run: the SDK's cuda.h has no CUDA_VERSION, so the stand-in nvcc would have no version to answer with."
else
	cp -R "$SDK" "$PROBE_SDK" || die2 "cannot copy the SDK to $PROBE_SDK"
	# The copy keeps the links of the SDK.  The stand-in must be a file of its own in a directory of
	# its own: written through a link it would replace the compiler the link names.
	if [ -L "$PROBE_SDK/bin" ]; then
		mv "$PROBE_SDK/bin" "$PROBE_SDK/bin.link" || die2 "cannot move the link $PROBE_SDK/bin away"
		mkdir "$PROBE_SDK/bin" || die2 "cannot create $PROBE_SDK/bin"
		cp -RL "$PROBE_SDK/bin.link/." "$PROBE_SDK/bin/" || die2 "cannot copy the tools of $PROBE_SDK/bin"
		rm "$PROBE_SDK/bin.link" || die2 "cannot remove the link $PROBE_SDK/bin.link"
	fi
	mkdir -p "$PROBE_SDK/bin" || die2 "cannot create $PROBE_SDK/bin"
	rm -f "$PROBE_SDK/bin/nvcc" || die2 "cannot remove $PROBE_SDK/bin/nvcc"
	api_major=$((api / 1000))
	api_minor=$((api % 1000 / 10))
	{
		printf '#!/bin/sh\n'
		printf '# Stand-in for nvcc in a scratch copy of the SDK.\n'
		printf '# It answers the two probes CMake makes and refuses everything else, so\n'
		printf '# nothing is ever compiled by it.  It reads the SDK it sits in from its own\n'
		printf '# path, so no path from the caller is written into this file.\n'
		printf 'api_major=%s\napi_minor=%s\n' "$api_major" "$api_minor"
		cat <<'STANDIN'
self=$0
case $self in
/*) ;;
*/*) self=$PWD/$self ;;
*) self=$(command -v "$self" 2>/dev/null) || self=$PWD/$0 ;;
esac
top=${self%/bin/nvcc}
[ "$top" != "$self" ] || top=$(dirname -- "$self")
case ${1:-} in
-v)
	[ "${2:-}" = __cmake_determine_cuda ] || {
		echo "nvcc stand-in: refusing: $*" >&2
		exit 1
	}
	echo "#\$ TOP=$top"
	echo "#\$ NVVMIR_LIBRARY_DIR=$top/nvvm/libdevice"
	;;
--version)
	echo "Cuda compilation tools, release $api_major.$api_minor, V$api_major.$api_minor.0"
	;;
*)
	echo "nvcc stand-in: refusing: $*" >&2
	exit 1
	;;
esac
STANDIN
	} > "$PROBE_SDK/bin/nvcc" || die2 "cannot write the nvcc stand-in"
	chmod 755 "$PROBE_SDK/bin/nvcc" || die2 "cannot install the nvcc stand-in"
	rec "stand-in nvcc: $PROBE_SDK/bin/nvcc (answers -v on CMake's probe file"
	rec "and --version; refuses everything else)."
	gate_run base "$CUDACXX" "$CUDA_VAR"
	gate_run survey-clang "$SURVEY_CLANG" LLAMA_NATIVE_SURVEY_CLANG
fi

# Diagnostics 6 and 7: the two surveys, once with the SDK as it is and once
# with CUDART_VERSION defined as our CUDA_VERSION (no header of the SDK
# defines it, so every "#if CUDART_VERSION >= ..." in ggml-cuda is false
# without it).  The surveys run first; then each section carries its own half
# of every survey's result, so the header list is under 6 and the name list
# under 7.
SURVEY_LABELS=
survey_do() {
	_label=$1
	_work=$2
	shift 2
	SURVEY_LABELS="$SURVEY_LABELS $_label"
	if [ -z "$SURVEY_CLANG" ]; then
		echo nocl > "$OUT/survey-$_label.state"
		return 0
	fi
	if SURVEY_CLANG="$SURVEY_CLANG" SURVEY_ARCH="$ARCH" SURVEY_DEFS="$SURVEY_DEFS" \
	    REPO="$REPO" sh "$SURVEY" "$SRC" "$SDK" "$_work" "$@" \
	    > "$OUT/survey-$_label.log" 2>&1; then
		echo ok > "$OUT/survey-$_label.state"
	else
		echo failed > "$OUT/survey-$_label.state"
	fi
	return 0
}

# survey_what LABEL - the one line under a survey's heading that says which
# sources and defines that survey ran with.
survey_what() {
	case $1 in
	sdk-as-is)
		echo "the SDK as it is: every header and define the SDK ships, nothing added."
		;;
	cudart-version)
		echo "CUDART_VERSION defined as the SDK's own CUDA_VERSION: the same sources"
		echo "with -DCUDART_VERSION=$api, because no header of the SDK defines it."
		;;
	*)
		echo "$1"
		;;
	esac
}

# rec_survey_section HEADING WHAT - one section, every survey's share of it.
# WHAT is "missing" (the headers) or "absent" (the names we do not export).
# A survey that did not converge is recorded as such in both sections and its
# lists are left out: a partial list would read as a whole one.
rec_survey_section() {
	_heading=$1
	_what=$2
	rec ""
	rec "$_heading"
	rec ""
	for _label in $SURVEY_LABELS; do
		rec "### $_label"
		rec ""
		rec "$(survey_what "$_label")"
		rec ""
		_state=$(cat "$OUT/survey-$_label.state" 2>/dev/null) || _state=notrun
		case $_state in
		ok)
			if [ "$_what" = missing ]; then
				rec "survey: $OUT/survey/$_label/survey.md"
				rec ""
				rec "missing headers:"
				rec '```'
				sort -u "$OUT/survey/$_label/missing.tsv" >> "$REC" 2>/dev/null || true
				rec '```'
			else
				rec "absent names:"
				rec '```'
				grep '^absent' "$OUT/survey/$_label/symbols.txt" >> "$REC" \
				    2>/dev/null || true
				rec '```'
			fi
			;;
		failed)
			if [ -f "$OUT/survey/$_label/incomplete" ]; then
				if [ "$_what" = missing ]; then
					rec "not run: this survey did not converge, so its header list would not be a whole one."
					rec "why: $(cat "$OUT/survey/$_label/incomplete")"
					rec "see $OUT/survey-$_label.log"
				else
					rec "not run: this survey did not converge, so its name list would not be a whole one; see section 6."
				fi
			elif [ "$_what" = missing ]; then
				rec "the survey failed, see $OUT/survey-$_label.log"
				rec_errors "$OUT/survey-$_label.log"
			else
				rec "the survey failed; see section 6."
			fi
			;;
		nocl)
			rec "not run: no SDK-capable clang (LLAMA_NATIVE_SURVEY_CLANG)."
			;;
		noapi)
			rec "not run: the SDK's cuda.h has no CUDA_VERSION."
			;;
		*)
			rec "not run."
			;;
		esac
	done
	return 0
}

SIX='## 6. Diagnostic: the headers ggml-cuda needs and the SDK does not have'
SEVEN='## 7. Diagnostic: the CUDA names ggml-cuda calls and we do not export'

if [ "${LLAMA_NATIVE_SURVEYS:-1}" = 0 ]; then
	rec ""
	rec "$SIX"
	rec ""
	rec "not run: LLAMA_NATIVE_SURVEYS=0."
	rec ""
	rec "$SEVEN"
	rec ""
	rec "not run: LLAMA_NATIVE_SURVEYS=0."
elif [ "$staging" -ne 0 ]; then
	rec ""
	rec "$SIX"
	rec ""
	rec "not run: staging failed."
	rec ""
	rec "$SEVEN"
	rec ""
	rec "not run: staging failed."
else
	survey_do sdk-as-is "$OUT/survey/sdk-as-is"
	if [ -n "$api" ]; then
		survey_do cudart-version "$OUT/survey/cudart-version" -DCUDART_VERSION="$api"
	else
		SURVEY_LABELS="$SURVEY_LABELS cudart-version"
		echo noapi > "$OUT/survey-cudart-version.state"
	fi
	rec_survey_section "$SIX" missing
	rec_survey_section "$SEVEN" absent
fi

rec ""
rec "## Verdict"
rec ""
if [ "$build_rc" -eq 0 ]; then
	rec "- exit 0: llama.cpp built against the cuda-native SDK."
else
	rec "- exit 1: nothing was built."
	if [ "$staging" -ne 0 ]; then
		rec "- staging failed (section 1)."
	elif [ "$configure_rc" -ne 0 ]; then
		rec "- the configure step failed (section 3)."
	else
		rec "- the build did not complete (section 4)."
	fi
	if [ "$probe_ok" -eq 0 ]; then
		rec "- the CUDA compiler cannot compile a .cu against the SDK (section 2)."
	fi
fi
rec "- record: $REC"

echo "build-native-llama: $REC"
exit "$build_rc"
